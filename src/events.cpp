// The part of Chat that takes in what chat sends. chat.cpp does the rest.
#include "chat.h"
extern "C" {
#include <libavutil/md5.h>
}
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include "common.h"
#include "json.h"
#include "net.h"

static bool contains(const Json& list, const char* word) {
    return std::any_of(list.list.begin(), list.list.end(), [&](const Json& j) { return j.text == word; });
}

static std::string span(double seconds) {
    const long s = long(seconds);
    auto many = [](long n, const char* one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); };
    if (s < 60) return many(s, "second");
    if (s < 3600) return many((s + 30) / 60, "minute");
    if (s < 86400) return many((s + 1800) / 3600, "hour");
    return many((s + 43200) / 86400, "day");
}

/** Such as "1735400000000". */
static std::string whole(const Json& number) {
    char text[32];
    std::snprintf(text, sizeof text, "%.0f", number.num());
    return text;
}

static std::string md5(const std::string& text) {
    uint8_t sum[16];
    av_md5_sum(sum, reinterpret_cast<const uint8_t*>(text.data()), text.size());
    std::string out;
    for (uint8_t part : sum) { char two[3]; std::snprintf(two, sizeof two, "%02x", part); out += two; }
    return out;
}

static std::vector<std::string> featuresOf(const Json& user) {
    std::vector<std::string> all;
    for (const Json& f : user["features"].list) if (all.size() < 40) all.push_back(f.str());
    return all;
}

void Chat::line(const std::string& text) {
    size_t space = text.find(' ');
    std::string name = text.substr(0, space), data = space == std::string::npos ? "" : text.substr(space + 1);
    if (name == "PING") {
        if (socket) socket->send("PONG " + data);
        return;
    }
    std::lock_guard<std::mutex> hold(lock);
    event(name, data);
    version++;
}

void Chat::add(Message message) {
    message.when = clock;
    message.id = 0;
    // The same emote by several people in a row becomes one line with a count.
    if (message.kind == Message::Said && !message.action && !messages.empty()) {
        const Message& last = *messages.back();
        if (last.kind == Message::Said && !last.action && last.text == message.text && message.text.find(' ') == std::string::npos && (!isEmote || isEmote(message.text))) {
            message.combo = last.combo + 1;
            message.id = last.id;
            messages.pop_back();
        }
    }
    if (!message.id) message.id = ++lastId;
    message.change = ++lastChange;
    messages.push_back(std::make_shared<Message>(std::move(message)));
    if (messages.size() > 300) messages.pop_front();
}

void Chat::hide(const std::string& nick) {
    for (auto& old : messages) {
        // An emote with a count is by several people, so it isn't only theirs.
        if (old->kind != Message::Said || old->combo > 1 || small(old->nick) != small(nick)) continue;
        Message gone = *old;
        gone.text = "<message removed>";
        // Without its key it can't get a spotlight again either.
        gone.spotlight.clear();
        gone.key.clear();
        gone.green = gone.action = false;
        gone.combo = 1;
        gone.change = ++lastChange;
        auto fresh = std::make_shared<Message>(gone);
        for (auto& m : named) if (m->id == old->id) m = fresh;
        old = fresh;
    }
}

/** One event. Call while holding the lock. */
void Chat::event(const std::string& name, const std::string& data) {
    const Json json = Json::parse(data);
    if (name == "HISTORY") {
        past = true;
        for (const Json& old : json.list) {
            size_t space = old.text.find(' ');
            if (space != std::string::npos && old.text.compare(0, 7, "HISTORY")) event(old.text.substr(0, space), old.text.substr(space + 1));
        }
        past = false;
        return;
    }
    if (aboutUs(name, json) || aboutPeople(name, json) || aboutSpotlights(name, json)) return;
    const std::string nick = json["nick"].str(), text = json["data"].str();
    if (name == "PIN") {
        Message m;
        m.nick = nick;
        m.text = text;
        pinned = text.empty() ? nullptr : std::make_shared<Message>(m);
        return;
    }
    if (json.kind != Json::Object || aboutWhispers(name, json) || aboutPolls(name, json)) return;

    clock = json["timestamp"].num();
    if (repeated(json["uuid"].str(name + whole(json["timestamp"]) + nick + text))) return;
    if (name == "MSG") { if (!skips(nick)) spoken(json, nick, text); }
    else if (name == "DONATION" || name == "SUBSCRIPTION" || name == "GIFTSUB" || name == "MASSGIFT") supported(name, json, nick, text);
    else announced(name, json, nick, text);
}

void Chat::notice(const std::string& text, Message::Kind kind) {
    Message m;
    m.kind = kind;
    m.text = text;
    add(m);
}

/** After reconnecting, chat sends recent messages again. Whether this was one of them. */
bool Chat::repeated(const std::string& id) {
    if (!seen.insert(id).second) return true;
    seenOrder.push_back(id);
    if (seenOrder.size() > 1000) {
        seen.erase(seenOrder.front());
        seenOrder.pop_front();
    }
    return false;
}

/** Who we are, and what went wrong with something we did. Like the ones below, gives whether it was one of these. */
bool Chat::aboutUs(const std::string& name, const Json& json) {
    if (name == "ME") {
        me = json["nick"].str();
        if (!me.empty() && self != me) {
            self = me;
            named.clear();
            mentioned = 0;
            // Older messages came before we knew our name.
            for (const auto& m : messages) mention(m, false);
        }
        if (!key.empty() && state != View::Refused) state = me.empty() ? View::Refused : View::In;
        return true;
    }
    if (name != "ERR") return false;
    static const std::map<std::string, const char*> known{
        {"nopermission", "You don't have permission to do that."},
        {"needlogin", "Log in first."},
        {"msgempty", "The message is empty."},
        {"msgtoolong", "That's too long. The limit is 512 characters."},
        {"invalidmsg", "Chat couldn't accept that message."},
        {"throttled", "Slow down a little. You're sending too fast."},
        {"duplicate", "That's the same as your last message."},
        {"submode", "Chat is in subscriber only mode."},
        {"muted", "You are muted."},
        {"banned", "You are banned from chat. See your profile for details."},
        {"toomanyconnections", "Too many chats open. Close one on another device."},
        {"alreadyvoted", "You have already voted."},
        {"notfound", "There's nobody with that name."},
        {"privmsgbanned", "You can't whisper right now."},
        {"privmsgaccounttooyoung", "Your account is too new to whisper."},
        {"bannedphrase", "Blocked, because it contains a banned phrase."},
        {"nochatting", "Your account can't chat yet. Pick a username on your profile first."}};
    const std::string why = json["description"].str(json.str("unknown"));
    auto found = known.find(why);
    refuse(found != known.end() ? found->second : "Chat said no: " + why.substr(0, 60));
    return true;
}

void Chat::arrives(const Json& user) {
    Present one;
    one.nick = user["nick"].str();
    if (one.nick.empty()) return;
    one.features = featuresOf(user);
    one.group = groupOf(one.features);
    if (const Json& on = user["watching"]; on.kind == Json::Object) one.watching = on["platform"].str() + "/" + on["id"].str();
    people[small(one.nick)] = std::move(one);
}

/** Who is in chat. */
bool Chat::aboutPeople(const std::string& name, const Json& json) {
    if (name == "NAMES") {
        people.clear();
        for (const Json& user : json["users"].list) arrives(user);
        connected = true;
    } else if (name == "JOIN") arrives(json);
    else if (name == "QUIT") people.erase(small(json["nick"].str()));
    else if (name == "UPDATEUSER") { if (people.count(small(json["nick"].str()))) arrives(json); }
    else if (name == "USERSDELTA") {
        for (const char* list : {"users", "added"}) for (const Json& user : json[list].list) arrives(user);
        for (const Json& user : json["removed"].list) people.erase(small(user["nick"].str()));
    } else return false;
    return true;
}

bool Chat::aboutSpotlights(const std::string& name, const Json& json) {
    auto put = [&](const Json& one) { if (spotlights.size() < 500) spotlights[one["key"].str()] = one["spotlightedBy"].str("a moderator"); };
    if (name == "SPOTLIGHTS") {
        spotlights.clear();
        for (const Json& one : json.list) put(one);
    } else if (name == "SPOTLIGHT") { if (!json["key"].str().empty()) put(json); }
    else if (name == "UNSPOTLIGHT") spotlights.erase(json["key"].str());
    else return false;
    spotlit();
    return true;
}

bool Chat::aboutWhispers(const std::string& name, const Json& json) {
    if (name == "PRIVMSGSENT") {
        // They are answered in the order they were sent.
        Whisper* first = nullptr;
        for (Talk& t : conversations) for (Whisper& w : t.lines) if (w.state == Whisper::Sending && (!first || w.when < first->when)) first = &w;
        if (first) { first->state = Whisper::Fine; talkVersion++; }
        return true;
    }
    if (name != "PRIVMSG") return false;
    const std::string nick = json["nick"].str(), text = json["data"].str();
    if (past || nick.empty() || text.empty() || skips(nick)) return true;
    Talk& t = talk(nick);
    Whisper w;
    w.text = text;
    w.when = json["timestamp"].num();
    t.lines.push_back(w);
    t.unread++;
    return true;
}

bool Chat::aboutPolls(const std::string& name, const Json& json) {
    const bool counted = name == "VOTECOUNTED";
    if (name == "POLLSTART") { if (!past) startPoll(json); return true; }
    if (name == "POLLSTOP") { if (!past) endPoll(json); return true; }
    if (name != "VOTECAST" && !counted) return false;
    if (past || !poll || poll->ended) return true;
    Poll p = *poll;
    const int vote = int(json["vote"].num(std::atoi(json["vote"].str("0").c_str())));
    if (counted) {
        p.mine = vote;
        p.canVote = false;
        last = Nothing;
    } else {
        const int many = std::max(0, std::min(int(json["quantity"].num(1)), 1000));
        if (!p.hidden && vote >= 1 && size_t(vote) <= p.votes.size()) p.votes[size_t(vote - 1)] += many;
        p.total += many;
    }
    poll = std::make_shared<Poll>(p);
    return true;
}

/** An ordinary message. */
void Chat::spoken(const Json& json, const std::string& nick, const std::string& text) {
    Message m;
    m.nick = nick;
    m.action = text.compare(0, 4, "/me ") == 0;
    m.text = m.action ? text.substr(4) : text;
    // The site names a message by its time, who wrote it and what it says.
    m.key = md5(whole(json["timestamp"]) + whole(json["id"]) + text);
    if (auto found = spotlights.find(m.key); found != spotlights.end()) m.spotlight = found->second;
    m.features = featuresOf(json);
    const Json &features = json["features"], &roles = json["roles"];
    m.subscriber = json["subscription"]["tier"].num() > 0 || contains(features, "subscriber");
    m.moderator = contains(features, "admin") || contains(features, "moderator") || contains(roles, "ADMIN") || contains(roles, "MODERATOR");
    m.green = !m.text.empty() && m.text[0] == '>' && (m.subscriber || m.moderator);
    // Ours arrived, so nothing is waiting for an answer.
    if (!past && small(nick) == small(self) && last == Words) last = Nothing;
    add(m);
    if (!self.empty()) mention(messages.back(), !past);
}

/** Donations and subscriptions. */
void Chat::supported(const std::string& name, const Json& json, const std::string& nick, const std::string& text) {
    const std::string from = json["user"]["nick"].str(nick.empty() ? "Someone" : nick), words = text.empty() ? "" : ": " + text;
    if (skips(from)) return;
    if (name == "DONATION") {
        char amount[32];
        std::snprintf(amount, sizeof amount, "$%.2f", json["amount"].num() / 100);
        notice(from + " donated " + amount + words, Message::Special);
    } else if (name == "SUBSCRIPTION") {
        notice(from + " is now a " + json["tierLabel"].str("DGG") + " subscriber" + words, Message::Special);
    } else if (name == "MASSGIFT") {
        const int many = int(json["quantity"].num());
        notice(from + " gifted " + std::to_string(many) + (many == 1 ? " sub" : " subs") + " to the community" + words, Message::Special);
    } else if (!json["fromMassGift"].yes()) {
        notice(from + " gifted " + json["recipient"]["nick"].str("someone") + " a subscription" + words, Message::Special);
    }
}

/** What moderators and the site itself do. */
void Chat::announced(const std::string& name, const Json& json, const std::string& nick, const std::string& text) {
    const std::string by = (nick.empty() || nick == "System" ? "" : " by " + nick) + ".";
    if (name == "MUTE") {
        const double length = json["duration"].num();
        hide(text);
        notice(text + " was muted" + (length > 0 ? " for " + span(length) : "") + by);
    } else if (name == "BAN") {
        hide(text);
        notice(text + " was banned" + by);
    } else if (name == "UNMUTE") notice(text + " was unmuted" + by);
    else if (name == "UNBAN") notice(text + " was unbanned" + by);
    else if (name == "SUBONLY") notice(std::string("Subscriber only mode ") + (text == "on" ? "enabled" : "disabled") + by);
    else if (name == "BROADCAST") notice(text, Message::Special);
    else if (name == "XPOST") {
        const std::string link = json["url"].str();
        notice("@" + json["handle"].str("destiny") + " posted on X: " + json["text"].str() + (link.empty() ? "" : " " + link), Message::Special);
    }
}

/** Milliseconds, from a number or a date such as 2026-12-25T10:00:00. Only good for telling two apart. */
static double moment(const Json& json) {
    if (json.kind == Json::Number) return json.num();
    int y = 0, mo = 0, d = 0, h = 0, mi = 0;
    double s = 0;
    if (std::sscanf(json.str().c_str(), "%d-%d-%dT%d:%d:%lf", &y, &mo, &d, &h, &mi, &s) < 6) return 0;
    // Days are counted from March, so that the short month comes last.
    if (mo < 3) { mo += 12; y--; }
    const double days = 365.0 * y + y / 4 - y / 100 + y / 400 + (153 * (mo - 3) + 2) / 5 + d;
    return (((days * 24 + h) * 60 + mi) * 60 + s) * 1000;
}

void Chat::startPoll(const Json& json) {
    Poll p;
    p.question = json["question"].str();
    p.by = json["nick"].str();
    for (const Json& option : json["options"].list) if (p.options.size() < 12) p.options.push_back(option.str());
    if (p.options.empty()) return;
    for (size_t i = 0; i < p.options.size(); i++) p.votes.push_back(i < json["totals"].list.size() ? std::max(0, int(json["totals"].list[i].num())) : 0);
    p.total = std::max(0, int(json["totalvotes"].num()));
    p.mine = std::max(0, int(json["myvote"].num()));
    p.hidden = json["hidden"].yes();
    p.canVote = !json["canvote"].has() || json["canvote"].yes();
    double length = std::max(0.0, std::min(json["time"].num(), 86400000.0)), passed = std::max(0.0, std::min(moment(json["now"]) - moment(json["start"]), length));
    p.ends = clockNow() + (long long)(length - passed);
    poll = std::make_shared<Poll>(p);
    pollGone = 0;
}

void Chat::endPoll(const Json& json) {
    if (!poll || poll->ended) return;
    Poll p = *poll;
    if (!json["totals"].list.empty()) {
        for (size_t i = 0; i < p.votes.size(); i++) p.votes[i] = i < json["totals"].list.size() ? std::max(0, int(json["totals"].list[i].num())) : 0;
        p.total = int(json["totalvotes"].num(p.total));
        p.hidden = false;
    }
    p.ended = true;
    int won = p.winner();
    Message m;
    m.kind = Message::Notice;
    m.text = "Poll ended: " + p.question + (won < 0 ? "" : " \"" + p.options[size_t(won)] + "\" won with " + std::to_string(p.percent(size_t(won))) + "%.");
    add(m);
    poll = std::make_shared<Poll>(p);
    pollGone = clockNow() + 15000;
}
