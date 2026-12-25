#include "chat.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <random>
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
    long s = long(seconds);
    if (s < 60) return std::to_string(s) + " seconds";
    if (s < 3600) return std::to_string((s + 30) / 60) + " minutes";
    if (s < 86400) return std::to_string((s + 1800) / 3600) + " hours";
    return std::to_string((s + 43200) / 86400) + " days";
}

void Chat::start() {
    thread = std::thread([this] {
        Socket wire;
        socket = &wire;
        wire.onOpen = [] { logLine("Chat connected"); };
        wire.onText = [this](const std::string& text) { line(text); };
        wire.onClose = [this] {
            std::lock_guard<std::mutex> hold(lock);
            connected = false;
            me.clear();
            // A message that didn't get out in time is not sent later by surprise.
            if (!outgoing.empty()) trouble = "Chat disconnected, so that wasn't sent.";
            outgoing.clear();
            version++;
        };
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
            std::vector<std::string> now;
            {
                std::lock_guard<std::mutex> hold(lock);
                if (renew) return false;
                now.swap(outgoing);
            }
            for (const std::string& text : now) socket->send(text);
            return true;
        };
        wire.run("chat.destiny.gg", "/ws", stopping);
        socket = nullptr;
    });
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
    renew = true;
    version++;
}

bool Chat::say(const std::string& text) {
    std::lock_guard<std::mutex> hold(lock);
    if (!connected || me.empty() || text.empty() || outgoing.size() > 4) return false;
    trouble.clear();
    said = text;
    version++;
    outgoing.push_back("MSG {\"data\":" + Json::quote(text) + "}");
    return true;
}

std::string Chat::since(const std::string& known, unsigned after) {
    std::lock_guard<std::mutex> hold(lock);
    if (run.empty()) run = std::to_string(std::random_device{}());
    if (known != run) after = 0;
    auto yes = [](bool b) { return b ? "true" : "false"; };
    std::string out = "{\"run\":\"" + run + "\",\"rev\":" + std::to_string(lastChange) + ",\"connected\":" + yes(connected) + ",\"people\":" + std::to_string(people.size()) +
        ",\"me\":" + Json::quote(me) + ",\"login\":" + std::to_string(int(state)) + ",\"trouble\":" + Json::quote(trouble) + ",\"said\":" + Json::quote(said) + ",\"pinned\":";
    out += pinned ? "{\"n\":" + Json::quote(pinned->nick) + ",\"t\":" + Json::quote(pinned->text) + "}" : "null";
    out += ",\"messages\":[";
    bool first = true;
    for (const auto& m : messages) {
        if (m->change <= after) continue;
        char when[32];
        std::snprintf(when, sizeof when, "%.0f", m->when);
        out += std::string(first ? "" : ",") + "{\"id\":" + std::to_string(m->id) + ",\"k\":" + std::to_string(int(m->kind)) + ",\"n\":" + Json::quote(m->nick) + ",\"t\":" + Json::quote(m->text) +
            ",\"a\":" + yes(m->action) + ",\"g\":" + yes(m->green) + ",\"s\":" + yes(m->subscriber) + ",\"m\":" + yes(m->moderator) + ",\"c\":" + std::to_string(m->combo) + ",\"w\":" + when + ",\"f\":[";
        for (size_t i = 0; i < m->features.size(); i++) out += (i ? "," : "") + Json::quote(m->features[i]);
        out += "]}";
        first = false;
    }
    return out + "]}";
}

std::vector<std::string> Chat::names(const std::string& start, size_t most) {
    std::lock_guard<std::mutex> hold(lock);
    std::vector<std::string> found;
    const std::string wanted = lower(start), self = lower(me);
    std::unordered_set<std::string> used;
    auto take = [&](const std::string& nick) {
        auto person = people.find(nick);
        if (found.size() >= most || person == people.end() || nick.compare(0, wanted.size(), wanted) || nick == self || person->second == start || !used.insert(nick).second) return;
        found.push_back(person->second);
    };
    for (size_t i = messages.size(); i-- > 0 && found.size() < most;) if (messages[i]->kind == Message::Said) take(lower(messages[i]->nick));
    for (auto at = people.lower_bound(wanted); at != people.end() && found.size() < most && !at->first.compare(0, wanted.size(), wanted); ++at) take(at->first);
    return found;
}

std::string Chat::everyone() {
    std::lock_guard<std::mutex> hold(lock);
    std::string out = "[";
    for (const auto& person : people) out += (out.size() > 1 ? "," : "") + Json::quote(person.second);
    return out + "]";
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
    if (known == version) return false;
    known = version;
    view.messages.assign(messages.begin(), messages.end());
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
    // The same words by several people in a row, usually an emote, become one line with a count.
    if (message.kind == Message::Said && !messages.empty()) {
        const Message& last = *messages.back();
        if (last.kind == Message::Said && last.text == message.text && message.text.find(' ') == std::string::npos) {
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
        if (old->kind != Message::Said || lower(old->nick) != lower(nick)) continue;
        Message gone = *old;
        gone.text = "<message removed>";
        gone.green = gone.action = false;
        gone.combo = 1;
        gone.change = ++lastChange;
        old = std::make_shared<Message>(gone);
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
        for (const Json& old : json.list) {
            size_t space = old.text.find(' ');
            if (space != std::string::npos && old.text.compare(0, 7, "HISTORY")) event(old.text.substr(0, space), old.text.substr(space + 1));
        }
        return;
    }
    if (name == "ME") {
        me = json["nick"].str();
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
            {"nochatting", "Your account can't chat yet. Pick a username on your profile first."}};
        std::string why = json["description"].str(json.str("unknown"));
        auto found = known.find(why);
        trouble = found != known.end() ? found->second : "Chat said no: " + why.substr(0, 60);
        return;
    }
    auto arrives = [&](const std::string& nick) { if (!nick.empty()) people[lower(nick)] = nick; };
    if (name == "NAMES") {
        people.clear();
        for (const Json& user : json["users"].list) arrives(user["nick"].str());
        connected = true;
        return;
    }
    if (name == "JOIN" || name == "QUIT") {
        std::string nick = json["nick"].str();
        if (name == "JOIN") arrives(nick); else people.erase(lower(nick));
        return;
    }
    if (name == "USERSDELTA") {
        for (const Json& user : json["added"].list) arrives(user["nick"].str());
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
    if (name == "MSG") {
        Message m;
        m.nick = nick;
        m.action = text.compare(0, 4, "/me ") == 0;
        m.text = m.action ? text.substr(4) : text;
        const Json& features = json["features"];
        for (const Json& f : features.list) if (m.features.size() < 40) m.features.push_back(f.str());
        m.subscriber = json["subscription"]["tier"].num() > 0 || contains(features, "subscriber");
        m.moderator = contains(features, "admin") || contains(features, "moderator") || contains(json["roles"], "ADMIN") || contains(json["roles"], "MODERATOR");
        m.green = !m.text.empty() && m.text[0] == '>' && (m.subscriber || m.moderator);
        add(m);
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
    } else if (name == "DONATION") {
        char amount[32];
        std::snprintf(amount, sizeof amount, "$%.2f", json["amount"].num() / 100);
        notice(from + " donated " + amount + words, Message::Special);
    } else if (name == "SUBSCRIPTION") {
        notice(from + " is now a " + json["tierLabel"].str("DGG") + " subscriber" + words, Message::Special);
    } else if (name == "GIFTSUB") {
        if (!json["fromMassGift"].yes()) notice(from + " gifted " + json["recipient"]["nick"].str("someone") + " a subscription" + words, Message::Special);
    } else if (name == "MASSGIFT") {
        notice(from + " gifted " + std::to_string(int(json["quantity"].num())) + " subs to the community" + words, Message::Special);
    }
}
