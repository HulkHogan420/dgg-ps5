#include "chat.h"
extern "C" {
#include <libavutil/md5.h>
}
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <chrono>
#include <map>
#include "json.h"
#include "net.h"

static std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}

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

void Chat::start() {
    thread = std::thread([this] {
        Socket wire;
        socket = &wire;
        wire.onOpen = [this] {
            logLine("Chat connected");
            // It is sent again if it's still pinned.
            std::lock_guard<std::mutex> hold(lock);
            if (pinned) { pinned = nullptr; version++; }
        };
        wire.onText = [this](const std::string& text) { line(text); };
        wire.onClose = [this] { lost(); };
        wire.cookie = [this] {
            std::lock_guard<std::mutex> hold(lock);
            renew = false;
            return key.empty() || state == View::Refused ? std::string() : "authtoken=" + key;
        };
        wire.onRefused = [this](int answer) {
            std::lock_guard<std::mutex> hold(lock);
            // Carry on reading without the key.
            if ((answer == 401 || answer == 403) && !key.empty()) { state = View::Refused; version++; }
        };
        wire.onTurn = [this] {
            {
                std::lock_guard<std::mutex> hold(lock);
                if (renew) return false;
            }
            for (const std::string& text : take()) socket->send(text);
            return true;
        };
        wire.run("chat.destiny.gg", "/ws", stopping);
        socket = nullptr;
    });
}

void Chat::lost() {
    std::lock_guard<std::mutex> hold(lock);
    connected = false;
    me.clear();
    // A message that didn't get out in time is not sent later by surprise.
    if (!outgoing.empty()) refuse("Chat disconnected, so that wasn't sent.");
    // It went out, but chat never showed it. Older ones were most likely shown to us in another way.
    else if (last == Words && clockNow() - saidAt < 15000) refuse("Chat disconnected, so your message may not have been sent.");
    settle();
    outgoing.clear();
    // A running poll is sent again after connecting.
    if (poll && !poll->ended) poll = nullptr;
    version++;
}

bool Chat::plausible(const std::string& key) {
    return key.size() >= 16 && key.size() <= 128 && std::all_of(key.begin(), key.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    });
}

void Chat::login(const std::string& fresh) {
    std::lock_guard<std::mutex> hold(lock);
    key = plausible(fresh) ? fresh : "";
    state = key.empty() ? View::Out : View::Checking;
    me.clear();
    trouble.clear();
    outgoing.clear();
    // The next person here must not see any of this.
    self.clear();
    named.clear();
    mentioned = 0;
    conversations.clear();
    failedTo.clear();
    failedText.clear();
    last = Nothing;
    talkVersion++;
    renew = true;
    version++;
}

bool Chat::say(const std::string& text) {
    std::lock_guard<std::mutex> hold(lock);
    if (!connected || me.empty() || text.empty() || outgoing.size() > 4) return false;
    trouble.clear();
    failedTo.clear();
    said = text;
    last = Words;
    saidAt = clockNow();
    version++;
    outgoing.push_back("MSG {\"data\":" + Json::quote(text) + "}");
    return true;
}

long long Chat::clockNow() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::vector<std::string> Chat::take() {
    std::lock_guard<std::mutex> hold(lock);
    std::vector<std::string> now;
    now.swap(outgoing);
    return now;
}

std::string Chat::write(const std::string& written) {
    // With a space before it, "/w name" would otherwise go to everyone.
    const std::string text = written.substr(std::min(written.find_first_not_of(" \t\r\n"), written.size()));
    if (text.size() > 1 && text[0] == '/' && std::isalpha(static_cast<unsigned char>(text[1]))) {
        size_t space = text.find(' ');
        std::string command = lower(text.substr(0, space));
        for (const char* one : {"/w", "/whisper", "/message", "/msg", "/m", "/tell", "/t", "/dm", "/pm"}) if (command == one) {
            size_t from = text.find_first_not_of(' ', std::min(space, text.size())), to = text.find(' ', std::min(from, text.size()));
            size_t words = text.find_first_not_of(' ', std::min(to, text.size()));
            if (from == std::string::npos || words == std::string::npos) return "Write it like this: /w name message";
            std::string nick = text.substr(from, to - from);
            if (nick[0] == '@') nick.erase(0, 1);
            return whisper(nick, text.substr(words));
        }
        if (command == "/ignore" || command == "/unignore") {
            const bool on = command == "/ignore";
            size_t from = text.find_first_not_of(' ', std::min(space, text.size())), to = text.find(' ', std::min(from, text.size()));
            if (from == std::string::npos || text.find_first_not_of(' ', std::min(to, text.size())) != std::string::npos) return "Write it like this: " + command + " name";
            std::string nick = text.substr(from, to - from);
            if (nick[0] == '@') nick.erase(0, 1);
            std::string wrong = ignore(nick, on);
            if (!wrong.empty()) return wrong;
            std::lock_guard<std::mutex> hold(lock);
            Message m;
            m.kind = Message::Notice;
            m.text = on ? "You're ignoring " + nick + ". Write /unignore " + nick + " to undo it." : "You're no longer ignoring " + nick + ".";
            add(m);
            version++;
            return "";
        }
        // Chat would show it to everyone, such as a private answer that begins with "/r".
        if (command != "/me") return "DGG on the PS5 doesn't know " + command.substr(0, 20) + ", so nothing was sent.";
    }
    return say(text) ? "" : "Chat isn't connected right now. Try again in a moment.";
}

bool Chat::isName(const std::string& nick) {
    return !nick.empty() && nick.size() <= 40 && std::all_of(nick.begin(), nick.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
}

std::string Chat::ignore(const std::string& nick, bool on) {
    std::lock_guard<std::mutex> hold(lock);
    const std::string who = lower(nick);
    if (!isName(nick)) return "That isn't a name in chat.";
    if (on && who == lower(self)) return "You can't ignore yourself.";
    if (on == (ignored.count(who) > 0)) return on ? "You're already ignoring " + nick + "." : "You aren't ignoring " + nick + ".";
    if (on && ignored.size() >= 1000) return "That's too many ignored people. Stop ignoring someone first.";
    if (on) ignored[who] = nick; else ignored.erase(who);
    ignoredVersion++;
    talkVersion++;
    version++;
    return "";
}

bool Chat::ignoring(unsigned& known, std::vector<std::string>& names) {
    std::lock_guard<std::mutex> hold(lock);
    if (known == ignoredVersion) return false;
    known = ignoredVersion;
    names.clear();
    for (const auto& one : ignored) names.push_back(one.second);
    return true;
}

/** Call while holding the lock. */
bool Chat::skips(const std::string& nick) const {
    if (ignored.empty() || nick.empty()) return false;
    const std::string who = lower(nick);
    return ignored.count(who) && who != lower(self);
}

/** One line for several people stays, as it isn't only theirs. */
bool Chat::skips(const Message& message) const {
    if (message.kind != Message::Said || message.combo > 1) return false;
    if (skips(message.nick)) return true;
    return lower(message.nick) != lower(self) && ((noNsfw && marked(message.text, "nsfw")) || (noNsfl && marked(message.text, "nsfl")));
}

void Chat::filter(bool nsfw, bool nsfl) {
    std::lock_guard<std::mutex> hold(lock);
    if (noNsfw == nsfw && noNsfl == nsfl) return;
    noNsfw = nsfw;
    noNsfl = nsfl;
    version++;
}

std::string Chat::starred(const std::string& text) {
    // The same words the site hides when you ask it to.
    static const char* const words[] = {"fuck", "shit", "cunt", "whore", "bitch", "faggot", "fag", "nigger", "nigga", "gusano", "cracker", "rape"};
    const std::string small = lower(text);
    std::string stars = text;
    for (const char* word : words) {
        const size_t size = std::char_traits<char>::length(word);
        for (size_t at = small.find(word); at != std::string::npos; at = small.find(word, at + size)) stars.replace(at, size, size, '*');
    }
    return stars;
}

/** The site's groups, in its order. Someone belongs to the first one that fits, but a bot is always a bot. */
static const struct { const char* name; const char* features[2]; } GROUPS[] = {
    {"Admins", {"admin", ""}}, {"Moderators", {"moderator", ""}}, {"Broadcasters", {"flair12", ""}}, {"VIPs", {"vip", ""}}, {"Trusted", {"flair4", ""}},
    {"Contributors", {"flair5", "flair16"}}, {"Tier 5 subscribers", {"flair42", ""}}, {"Tier 4 subscribers", {"flair8", ""}}, {"Tier 3 subscribers", {"flair3", ""}},
    {"Tier 2 subscribers", {"flair1", ""}}, {"Tier 1 subscribers", {"flair13", ""}}, {"Everyone else", {"", ""}}, {"Bots", {"bot", "flair11"}}};
static const int BOTS = int(sizeof GROUPS / sizeof *GROUPS) - 1;

const char* Chat::groupName(int group) { return GROUPS[std::max(0, std::min(group, BOTS))].name; }

static int groupOf(const std::vector<std::string>& features) {
    auto fits = [&](int group) { return std::any_of(features.begin(), features.end(), [&](const std::string& f) { return !f.empty() && (f == GROUPS[group].features[0] || f == GROUPS[group].features[1]); }); };
    if (fits(BOTS)) return BOTS;
    for (int i = 0; i < BOTS - 1; i++) if (fits(i)) return i;
    return BOTS - 1;
}

std::vector<Present> Chat::everyone(const std::string& part) {
    std::lock_guard<std::mutex> hold(lock);
    const std::string wanted = lower(part);
    std::vector<Present> all;
    for (const auto& one : people) if (one.first.find(wanted) != std::string::npos) all.push_back(one.second);
    std::stable_sort(all.begin(), all.end(), [](const Present& a, const Present& b) { return a.group < b.group; });
    return all;
}

/** Shows the spotlights on the messages they belong to. Call while holding the lock. */
void Chat::spotlit() {
    for (auto& old : messages) {
        auto found = old->key.empty() ? spotlights.end() : spotlights.find(old->key);
        const std::string by = found == spotlights.end() ? "" : found->second;
        if (by == old->spotlight) continue;
        Message now = *old;
        now.spotlight = by;
        auto fresh = std::make_shared<Message>(now);
        for (auto& m : named) if (m->id == old->id) m = fresh;
        old = fresh;
    }
}

std::string Chat::whisper(const std::string& nick, const std::string& text) {
    std::lock_guard<std::mutex> hold(lock);
    if (!isName(nick)) return "That isn't a name in chat.";
    if (lower(nick) == lower(self)) return "You can't whisper to yourself.";
    if (skips(nick)) return "You're ignoring " + nick + ". Stop ignoring them first.";
    if (text.empty()) return "Write a message first.";
    if (!connected || me.empty() || outgoing.size() > 4) return "Chat isn't connected right now. Try again in a moment.";
    trouble.clear();
    said.clear();
    failedTo.clear();
    last = Whispered;
    outgoing.push_back("PRIVMSG {\"nick\":" + Json::quote(nick) + ",\"data\":" + Json::quote(text) + "}");
    Whisper line;
    line.state = Whisper::Sending;
    line.mine = true;
    line.text = text;
    line.when = double(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
    talk(nick).lines.push_back(line);
    version++;
    return "";
}

std::string Chat::vote(size_t option) {
    std::lock_guard<std::mutex> hold(lock);
    if (!poll || poll->ended || option >= poll->options.size()) return "That poll is over.";
    if (!poll->canVote || poll->mine) return "You have already voted.";
    if (!connected || me.empty() || outgoing.size() > 4) return "Chat isn't connected right now. Try again in a moment.";
    trouble.clear();
    said.clear();
    failedTo.clear();
    last = Voted;
    outgoing.push_back("CASTVOTE {\"vote\":\"" + std::to_string(option + 1) + "\"}");
    version++;
    return "";
}

/** The conversation with someone, moved to the front. Call while holding the lock. */
Talk& Chat::talk(const std::string& nick) {
    auto found = std::find_if(conversations.begin(), conversations.end(), [&](const Talk& t) { return lower(t.nick) == lower(nick); });
    if (found == conversations.end()) {
        if (conversations.size() >= 50) conversations.pop_back();
        Talk fresh;
        fresh.nick = nick;
        conversations.insert(conversations.begin(), fresh);
    } else std::rotate(conversations.begin(), found, found + 1);
    Talk& t = conversations.front();
    if (t.lines.size() >= 200) t.lines.erase(t.lines.begin());
    talkVersion++;
    return t;
}

bool Chat::talks(unsigned& known, std::vector<Talk>& all) {
    std::lock_guard<std::mutex> hold(lock);
    if (known == talkVersion) return false;
    known = talkVersion;
    all.clear();
    for (const Talk& t : conversations) if (!skips(t.nick)) all.push_back(t);
    return true;
}

void Chat::read(const std::string& nick) {
    std::lock_guard<std::mutex> hold(lock);
    for (Talk& t : conversations) if (t.unread && lower(t.nick) == lower(nick)) { t.unread = 0; talkVersion++; }
}

/** Whispers that were on their way when chat disconnected may never have arrived. Call while holding the lock. */
void Chat::settle() {
    for (Talk& t : conversations) for (Whisper& w : t.lines) if (w.state == Whisper::Sending) { w.state = Whisper::Failed; talkVersion++; }
}

/** What was sent last didn't work. Call while holding the lock. */
void Chat::refuse(const std::string& why) {
    trouble = why;
    troubles++;
    failedTo.clear();
    if (last == Whispered && !conversations.empty()) {
        // The newest one of ours that is still on its way, wherever it is.
        Talk* where = nullptr;
        Whisper* what = nullptr;
        for (Talk& t : conversations) for (Whisper& w : t.lines) if (w.state == Whisper::Sending && (!what || w.when >= what->when)) { where = &t; what = &w; }
        if (what) { failedTo = where->nick; failedText = what->text; what->state = Whisper::Failed; talkVersion++; }
    }
    last = Nothing;
}

int Poll::percent(size_t option) const {
    long all = 0;
    for (int v : votes) all += v;
    return all > 0 && option < votes.size() ? int((votes[option] * 200L + all) / (all * 2)) : 0;
}

int Poll::winner() const {
    auto most = std::max_element(votes.begin(), votes.end());
    return hidden || most == votes.end() || *most == 0 ? -1 : int(most - votes.begin());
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

/** Remembers a message with our name. Call while holding the lock. */
void Chat::mention(const std::shared_ptr<const Message>& message, bool fresh) {
    if (message->kind != Message::Said || lower(message->nick) == lower(self) || !Chat::mentions(message->text, self)) return;
    for (const auto& old : named) if (old->id == message->id) return;
    named.push_back(message);
    if (named.size() > 50) named.pop_front();
    // A hidden one has nothing to show.
    if (fresh && !skips(*message)) mentioned++;
}

std::vector<std::string> Chat::names(const std::string& start, size_t most) {
    std::lock_guard<std::mutex> hold(lock);
    std::vector<std::string> found;
    const std::string wanted = lower(start), self = lower(me);
    std::unordered_set<std::string> used;
    auto take = [&](const std::string& nick) {
        auto person = people.find(nick);
        if (found.size() >= most || person == people.end() || nick.compare(0, wanted.size(), wanted) || nick == self || ignored.count(nick) || person->second.nick == start || !used.insert(nick).second) return;
        found.push_back(person->second.nick);
    };
    for (size_t i = messages.size(); i-- > 0 && found.size() < most;) if (messages[i]->kind == Message::Said) take(lower(messages[i]->nick));
    for (auto at = people.lower_bound(wanted); at != people.end() && found.size() < most && !at->first.compare(0, wanted.size(), wanted); ++at) take(at->first);
    return found;
}

bool Chat::mentions(const std::string& text, const std::string& nick) {
    if (nick.empty()) return false;
    auto letter = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    const std::string in = lower(text), name = lower(nick);
    for (size_t at = in.find(name); at != std::string::npos; at = in.find(name, at + 1)) {
        size_t end = at + name.size();
        if ((at == 0 || !letter(in[at - 1])) && (end == in.size() || !letter(in[end]))) return true;
    }
    return false;
}

void Chat::stop() {
    stopping = true;
    if (thread.joinable()) thread.join();
}

bool Chat::changed(unsigned& known, View& view) {
    std::lock_guard<std::mutex> hold(lock);
    // The result stays for a moment.
    if (poll && pollGone && clockNow() > pollGone) { poll = nullptr; pollGone = 0; version++; }
    if (known == version) return false;
    known = version;
    view.troubles = troubles;
    view.failedTo = failedTo;
    view.failedText = failedText;
    view.poll = poll;
    view.mentions.clear();
    for (const auto& m : named) if (!skips(*m)) view.mentions.push_back(m);
    view.mentioned = mentioned;
    view.messages.clear();
    for (const auto& m : messages) if (!skips(*m)) view.messages.push_back(m);
    view.pinned = pinned;
    view.people = int(people.size());
    view.connected = connected;
    view.me = me;
    view.login = state;
    view.trouble = trouble;
    view.said = said;
    return true;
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
        if (old->kind != Message::Said || old->combo > 1 || lower(old->nick) != lower(nick)) continue;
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

void Chat::event(const std::string& name, const std::string& data) {
    Json json = Json::parse(data);
    auto notice = [&](const std::string& text, Message::Kind kind = Message::Notice) {
        Message m;
        m.kind = kind;
        m.text = text;
        add(m);
    };
    if (name == "HISTORY") {
        past = true;
        for (const Json& old : json.list) {
            size_t space = old.text.find(' ');
            if (space != std::string::npos && old.text.compare(0, 7, "HISTORY")) event(old.text.substr(0, space), old.text.substr(space + 1));
        }
        past = false;
        return;
    }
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
        return;
    }
    if (name == "ERR") {
        static const std::map<std::string, const char*> known{
            {"nopermission", "You don't have permission to do that."}, {"needlogin", "Log in first."},
            {"msgempty", "The message is empty."}, {"msgtoolong", "That's too long. The limit is 512 characters."},
            {"invalidmsg", "Chat couldn't accept that message."}, {"throttled", "Slow down a little. You're sending too fast."},
            {"duplicate", "That's the same as your last message."}, {"submode", "Chat is in subscriber only mode."},
            {"muted", "You are muted."}, {"banned", "You are banned from chat. See your profile for details."},
            {"toomanyconnections", "Too many chats open. Close one on another device."},
            {"alreadyvoted", "You have already voted."}, {"notfound", "There's nobody with that name."}, {"privmsgbanned", "You can't whisper right now."},
            {"privmsgaccounttooyoung", "Your account is too new to whisper."}, {"bannedphrase", "Blocked, because it contains a banned phrase."}, {"nochatting", "Your account can't chat yet. Pick a username on your profile first."}};
        std::string why = json["description"].str(json.str("unknown"));
        auto found = known.find(why);
        refuse(found != known.end() ? found->second : "Chat said no: " + why.substr(0, 60));
        return;
    }
    auto arrives = [&](const Json& user) {
        Present one;
        one.nick = user["nick"].str();
        if (one.nick.empty()) return;
        for (const Json& f : user["features"].list) if (one.features.size() < 40) one.features.push_back(f.str());
        one.group = groupOf(one.features);
        if (const Json& on = user["watching"]; on.kind == Json::Object) one.watching = on["platform"].str() + "/" + on["id"].str();
        people[lower(one.nick)] = std::move(one);
    };
    if (name == "NAMES") {
        people.clear();
        for (const Json& user : json["users"].list) arrives(user);
        connected = true;
        return;
    }
    if (name == "JOIN") { arrives(json); return; }
    if (name == "QUIT") { people.erase(lower(json["nick"].str())); return; }
    if (name == "UPDATEUSER") { if (people.count(lower(json["nick"].str()))) arrives(json); return; }
    if (name == "SPOTLIGHTS") {
        spotlights.clear();
        for (const Json& one : json.list) if (spotlights.size() < 500) spotlights[one["key"].str()] = one["spotlightedBy"].str("a moderator");
        spotlit();
        return;
    }
    if (name == "SPOTLIGHT" || name == "UNSPOTLIGHT") {
        const std::string key = json["key"].str();
        if (name == "UNSPOTLIGHT") spotlights.erase(key);
        else if (!key.empty() && spotlights.size() < 500) spotlights[key] = json["spotlightedBy"].str("a moderator");
        spotlit();
        return;
    }
    if (name == "USERSDELTA") {
        for (const char* list : {"users", "added"}) for (const Json& user : json[list].list) arrives(user);
        for (const Json& user : json["removed"].list) people.erase(lower(user["nick"].str()));
        return;
    }
    std::string nick = json["nick"].str(), text = json["data"].str();
    if (name == "PIN") {
        if (text.empty()) pinned = nullptr;
        else {
            Message m;
            m.nick = nick;
            m.text = text;
            pinned = std::make_shared<Message>(m);
        }
        return;
    }
    if (json.kind != Json::Object) return;
    if (name == "PRIVMSGSENT") {
        // They are answered in the order they were sent.
        Whisper* first = nullptr;
        for (Talk& t : conversations) for (Whisper& w : t.lines) if (w.state == Whisper::Sending && (!first || w.when < first->when)) first = &w;
        if (first) { first->state = Whisper::Fine; talkVersion++; }
        return;
    }
    if (name == "PRIVMSG") {
        if (past || nick.empty() || text.empty() || skips(nick)) return;
        Talk& t = talk(nick);
        Whisper w;
        w.text = text;
        w.when = json["timestamp"].num();
        t.lines.push_back(w);
        t.unread++;
        return;
    }
    if (name == "POLLSTART") { if (!past) startPoll(json); return; }
    if (name == "POLLSTOP") { if (!past) endPoll(json); return; }
    if (name == "VOTECAST" || name == "VOTECOUNTED") {
        if (past || !poll || poll->ended) return;
        Poll p = *poll;
        int vote = int(json["vote"].num(std::atoi(json["vote"].str("0").c_str())));
        if (name == "VOTECOUNTED") { p.mine = vote; p.canVote = false; last = Nothing; }
        else {
            int many = std::max(0, std::min(int(json["quantity"].num(1)), 1000));
            if (!p.hidden && vote >= 1 && size_t(vote) <= p.votes.size()) p.votes[size_t(vote - 1)] += many;
            p.total += many;
        }
        poll = std::make_shared<Poll>(p);
        return;
    }
    clock = json["timestamp"].num();

    // After reconnecting, chat sends recent messages again.
    char when[32];
    std::snprintf(when, sizeof when, "%.0f", json["timestamp"].num());
    std::string id = json["uuid"].str(name + when + nick + text);
    if (!seen.insert(id).second) return;
    seenOrder.push_back(id);
    if (seenOrder.size() > 1000) {
        seen.erase(seenOrder.front());
        seenOrder.pop_front();
    }

    std::string by = nick.empty() || nick == "System" ? "" : " by " + nick;
    std::string from = json["user"]["nick"].str(nick.empty() ? "Someone" : nick);
    std::string words = text.empty() ? "" : ": " + text;
    if (name == "MSG" ? skips(nick) : (name == "DONATION" || name == "SUBSCRIPTION" || name == "GIFTSUB" || name == "MASSGIFT") && skips(from)) return;
    if (name == "MSG") {
        Message m;
        m.nick = nick;
        m.action = text.compare(0, 4, "/me ") == 0;
        m.text = m.action ? text.substr(4) : text;
        // The site names a message by its time, who wrote it and what it says.
        char whose[32];
        std::snprintf(whose, sizeof whose, "%.0f", json["id"].num());
        const std::string whole = std::string(when) + whose + text;
        uint8_t sum[16];
        av_md5_sum(sum, reinterpret_cast<const uint8_t*>(whole.data()), whole.size());
        for (uint8_t part : sum) { char two[3]; std::snprintf(two, sizeof two, "%02x", part); m.key += two; }
        if (auto found = spotlights.find(m.key); found != spotlights.end()) m.spotlight = found->second;
        const Json& features = json["features"];
        for (const Json& f : features.list) if (m.features.size() < 40) m.features.push_back(f.str());
        m.subscriber = json["subscription"]["tier"].num() > 0 || contains(features, "subscriber");
        m.moderator = contains(features, "admin") || contains(features, "moderator") || contains(json["roles"], "ADMIN") || contains(json["roles"], "MODERATOR");
        m.green = !m.text.empty() && m.text[0] == '>' && (m.subscriber || m.moderator);
        // Ours arrived, so nothing is waiting for an answer.
        if (!past && lower(nick) == lower(self) && last == Words) last = Nothing;
        add(m);
        if (!self.empty()) mention(messages.back(), !past);
    } else if (name == "MUTE") {
        double length = json["duration"].num();
        hide(text);
        notice(text + " was muted" + (length > 0 ? " for " + span(length) : "") + by + ".");
    } else if (name == "BAN") {
        hide(text);
        notice(text + " was banned" + by + ".");
    } else if (name == "UNMUTE" || name == "UNBAN") {
        notice(text + (name == "UNBAN" ? " was unbanned" : " was unmuted") + by + ".");
    } else if (name == "SUBONLY") {
        notice(std::string("Subscriber only mode ") + (text == "on" ? "enabled" : "disabled") + by + ".");
    } else if (name == "BROADCAST") {
        notice(text, Message::Special);
    } else if (name == "XPOST") {
        const std::string link = json["url"].str();
        notice("@" + json["handle"].str("destiny") + " posted on X: " + json["text"].str() + (link.empty() ? "" : " " + link), Message::Special);
    } else if (name == "DONATION") {
        char amount[32];
        std::snprintf(amount, sizeof amount, "$%.2f", json["amount"].num() / 100);
        notice(from + " donated " + amount + words, Message::Special);
    } else if (name == "SUBSCRIPTION") {
        notice(from + " is now a " + json["tierLabel"].str("DGG") + " subscriber" + words, Message::Special);
    } else if (name == "GIFTSUB") {
        if (!json["fromMassGift"].yes()) notice(from + " gifted " + json["recipient"]["nick"].str("someone") + " a subscription" + words, Message::Special);
    } else if (name == "MASSGIFT") {
        const int many = int(json["quantity"].num());
        notice(from + " gifted " + std::to_string(many) + (many == 1 ? " sub" : " subs") + " to the community" + words, Message::Special);
    }
}
