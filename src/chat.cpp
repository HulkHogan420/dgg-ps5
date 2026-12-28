// The connection to DGG chat, and what we do there: writing, whispering, voting and ignoring people.
// What chat sends is taken in by events.cpp.
#include "chat.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <chrono>
#include "common.h"
#include "json.h"
#include "net.h"

/**
 * Connects to chat on a thread of its own, which goes on until DGG closes. If the login key is refused, it carries on
 * without one, so chat can still be read. A changed key makes [onTurn] end the connection, and the next one uses it.
 */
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

/**
 * Sends what was written, or does what a command such as "/w name" asks. Gives what is wrong, or nothing.
 * A command DGG doesn't know is never sent, as everyone would see it.
 */
std::string Chat::write(const std::string& written) {
    // With a space before it, "/w name" would otherwise go to everyone.
    const std::string text = written.substr(std::min(written.find_first_not_of(" \t\r\n"), written.size()));
    if (text.size() > 1 && text[0] == '/' && std::isalpha(static_cast<unsigned char>(text[1]))) {
        size_t space = text.find(' ');
        std::string command = small(text.substr(0, space));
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
    const std::string who = small(nick);
    if (!isName(nick)) return "That isn't a name in chat.";
    if (on && who == small(self)) return "You can't ignore yourself.";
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
    const std::string who = small(nick);
    return ignored.count(who) && who != small(self);
}

/** One line for several people stays, as it isn't only theirs. */
bool Chat::skips(const Message& message) const {
    if (message.kind != Message::Said || message.combo > 1) return false;
    if (skips(message.nick)) return true;
    return small(message.nick) != small(self) && ((noNsfw && marked(message.text, "nsfw")) || (noNsfl && marked(message.text, "nsfl")));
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
    const std::string plain = small(text);
    std::string stars = text;
    for (const char* word : words) {
        const size_t size = std::char_traits<char>::length(word);
        for (size_t at = plain.find(word); at != std::string::npos; at = plain.find(word, at + size)) stars.replace(at, size, size, '*');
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

int Chat::groupOf(const std::vector<std::string>& features) {
    auto fits = [&](int group) {
        const auto& signs = GROUPS[group].features;
        return std::any_of(features.begin(), features.end(), [&](const std::string& f) { return !f.empty() && (f == signs[0] || f == signs[1]); });
    };
    if (fits(BOTS)) return BOTS;
    for (int i = 0; i < BOTS - 1; i++) if (fits(i)) return i;
    return BOTS - 1;
}

std::vector<Present> Chat::everyone(const std::string& part) {
    std::lock_guard<std::mutex> hold(lock);
    const std::string wanted = small(part);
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
    if (small(nick) == small(self)) return "You can't whisper to yourself.";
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
    auto found = std::find_if(conversations.begin(), conversations.end(), [&](const Talk& t) { return small(t.nick) == small(nick); });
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
    for (Talk& t : conversations) if (t.unread && small(t.nick) == small(nick)) { t.unread = 0; talkVersion++; }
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

/** Remembers a message with our name. Call while holding the lock. */
void Chat::mention(const std::shared_ptr<const Message>& message, bool fresh) {
    if (message->kind != Message::Said || small(message->nick) == small(self) || !Chat::mentions(message->text, self)) return;
    for (const auto& old : named) if (old->id == message->id) return;
    named.push_back(message);
    if (named.size() > 50) named.pop_front();
    // A hidden one has nothing to show.
    if (fresh && !skips(*message)) mentioned++;
}

std::vector<std::string> Chat::names(const std::string& start, size_t most) {
    std::lock_guard<std::mutex> hold(lock);
    std::vector<std::string> found;
    const std::string wanted = small(start), self = small(me);
    std::unordered_set<std::string> used;
    auto take = [&](const std::string& nick) {
        auto person = people.find(nick);
        if (found.size() >= most || person == people.end() || nick.compare(0, wanted.size(), wanted) || nick == self || ignored.count(nick) || person->second.nick == start || !used.insert(nick).second) return;
        found.push_back(person->second.nick);
    };
    for (size_t i = messages.size(); i-- > 0 && found.size() < most;) if (messages[i]->kind == Message::Said) take(small(messages[i]->nick));
    for (auto at = people.lower_bound(wanted); at != people.end() && found.size() < most && !at->first.compare(0, wanted.size(), wanted); ++at) take(at->first);
    return found;
}

bool Chat::mentions(const std::string& text, const std::string& nick) {
    if (nick.empty()) return false;
    auto letter = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    const std::string in = small(text), name = small(nick);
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
