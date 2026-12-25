#include "chat.h"
#include <algorithm>
#include <cstdio>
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
            version++;
        };
        wire.run("chat.destiny.gg", "/ws", stopping);
        socket = nullptr;
    });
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
    // The same words by several people in a row, usually an emote, become one line with a count.
    if (message.kind == Message::Said && !messages.empty()) {
        const Message& last = *messages.back();
        if (last.kind == Message::Said && last.text == message.text && message.text.find(' ') == std::string::npos) {
            message.combo = last.combo + 1;
            messages.pop_back();
        }
    }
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
    if (name == "NAMES") {
        people.clear();
        for (const Json& user : json["users"].list) people.insert(lower(user["nick"].str()));
        connected = true;
        return;
    }
    if (name == "JOIN" || name == "QUIT") {
        std::string nick = lower(json["nick"].str());
        if (name == "JOIN") people.insert(nick); else people.erase(nick);
        return;
    }
    if (name == "USERSDELTA") {
        for (const Json& user : json["added"].list) people.insert(lower(user["nick"].str()));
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
