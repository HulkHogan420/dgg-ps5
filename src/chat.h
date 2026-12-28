// DGG chat: its messages, people, polls and whispers, and the connection that brings them.
#pragma once
#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <map>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

struct Json;

struct Message {
    enum Kind { Said, Notice, Special } kind = Said;
    std::string nick, text;
    bool action = false, green = false, subscriber = false, moderator = false;
    /** How many people said exactly this in a row. */
    int combo = 1;
    std::vector<std::string> features;
    double when = 0;
    /** How chat names this message when a moderator puts a spotlight on it, and who did. */
    std::string key, spotlight;
    /** The same message keeps its number when it changes, and [change] tells when it last did. */
    unsigned id = 0, change = 0;
};

/** Someone in chat right now. */
struct Present {
    std::string nick;
    std::vector<std::string> features;
    /** The stream they watch, such as "kick/name", or empty. */
    std::string watching;
    /** Which of [Chat::groupName] they belong to. */
    int group = 0;
};

struct Poll {
    std::string question, by;
    std::vector<std::string> options;
    std::vector<int> votes;
    int total = 0;
    /** Our vote, counted from 1. 0 is none. */
    int mine = 0;
    /** The votes of some polls are kept secret until the end. */
    bool hidden = false, canVote = true, ended = false;
    /** On the [Chat::clockNow] clock, in milliseconds. */
    long long ends = 0;
    int percent(size_t option) const;
    /** Counted from 0, or -1 if there is none. */
    int winner() const;
};

struct Whisper {
    enum State { Fine, Sending, Failed } state = Fine;
    bool mine = false;
    std::string text;
    double when = 0;
};

/** Whispers with one person since DGG opened, kept only in memory. */
struct Talk {
    std::string nick;
    std::vector<Whisper> lines;
    int unread = 0;
};

/** DGG chat. Read only until [login] is given a key. */
class Chat {
public:
    void start();
    void stop();
    /** Whether a word is an emote. Only emotes are counted instead of repeated. Set it before [start]. */
    std::function<bool(const std::string&)> isEmote;

    struct View {
        std::vector<std::shared_ptr<const Message>> messages;
        std::shared_ptr<const Message> pinned;
        int people = 0;
        bool connected = false;
        /** Who we are logged in as, or empty. */
        std::string me;
        enum Login { Out, Checking, In, Refused } login = Out;
        /** What chat said about our last message, or empty. */
        std::string trouble, said;
        /** Goes up with each trouble, so the same one isn't shown twice. */
        unsigned troubles = 0;
        /** Who a refused whisper was for, or empty, and what it said. */
        std::string failedTo, failedText;
        std::shared_ptr<const Poll> poll;
        /** Messages with our name, oldest first, and how many of them came while we were here. */
        std::vector<std::shared_ptr<const Message>> mentions;
        unsigned mentioned = 0;
    };
    /** Gives what to show if it changed since [version]. */
    bool changed(unsigned& version, View& view);

    /** Connects again with a login key from the DGG profile page, or without one if it is empty. */
    void login(const std::string& key);
    /** A key has only letters and digits, so nothing else can slip into the connection. */
    static bool plausible(const std::string& key);
    /** Sends a message as the user. False if it can't be sent now. */
    bool say(const std::string& text);

    /** Sends what was written: a message, or a whisper if it begins with "/w name". Gives what went wrong, or nothing. */
    std::string write(const std::string& written);
    std::string whisper(const std::string& nick, const std::string& text);
    /** Votes for an option, counted from 0. Gives what went wrong, or nothing. */
    std::string vote(size_t option);
    /** Gives the whispers if they changed since [version], the newest first. */
    bool talks(unsigned& version, std::vector<Talk>& all);
    void read(const std::string& nick);
    static long long clockNow();

    /** Stops or starts showing what someone writes, whispers included. Chat isn't told. Gives what went wrong, or nothing. */
    std::string ignore(const std::string& nick, bool on);
    /** Hides messages marked NSFW or NSFL. They come back when it is turned off. */
    void filter(bool nsfw, bool nsfl);
    /** Whether [text] has a warning such as NSFW in it, as a word of its own. */
    static bool marked(const std::string& text, const char* warning) { return mentions(text, warning); }
    /** The same with stars instead of the words the site hides. */
    static std::string starred(const std::string& text);
    /** Everyone in chat with [part] in their name, in the site's order: admins first and bots last. */
    std::vector<Present> everyone(const std::string& part);
    static const char* groupName(int group);

    /** Gives the ignored people if they changed since [version], in the order of the alphabet. */
    bool ignoring(unsigned& version, std::vector<std::string>& names);
    /** Whether this could be a name in chat. */
    static bool isName(const std::string& nick);

    /** People in chat whose name begins with [start], whoever spoke last first, and at most [most]. */
    std::vector<std::string> names(const std::string& start, size_t most);
    /** Whether [text] has the name [nick] in it as a word of its own. */
    static bool mentions(const std::string& text, const std::string& nick);

    /** For tests too. */
    void line(const std::string& line);
    /** The connection to chat is gone. */
    void lost();
    /** Takes what is ready to be sent. */
    std::vector<std::string> take();

private:
    // ---- events.cpp: what chat sends
    void event(const std::string& name, const std::string& data);
    bool repeated(const std::string& id);
    bool aboutUs(const std::string& name, const Json& json);
    bool aboutPeople(const std::string& name, const Json& json);
    bool aboutSpotlights(const std::string& name, const Json& json);
    bool aboutWhispers(const std::string& name, const Json& json);
    bool aboutPolls(const std::string& name, const Json& json);
    void arrives(const Json& user);
    void spoken(const Json& json, const std::string& nick, const std::string& text);
    void supported(const std::string& name, const Json& json, const std::string& nick, const std::string& text);
    void announced(const std::string& name, const Json& json, const std::string& nick, const std::string& text);
    void notice(const std::string& text, Message::Kind kind = Message::Notice);
    void add(Message message);
    void hide(const std::string& nick);
    static int groupOf(const std::vector<std::string>& features);
    void mention(const std::shared_ptr<const Message>& message, bool fresh);
    void startPoll(const Json& json);
    void endPoll(const Json& json);
    Talk& talk(const std::string& nick);
    void refuse(const std::string& why);
    void settle();
    bool skips(const std::string& nick) const;
    bool skips(const Message& message) const;

    std::mutex lock;
    std::deque<std::shared_ptr<const Message>> messages;
    std::shared_ptr<const Message> pinned;
    /** Everyone in chat: their name in small letters, then the rest. */
    std::map<std::string, Present> people;
    bool noNsfw = false, noNsfl = false;
    /** Messages with a spotlight: the message's key, then who put it there. */
    std::map<std::string, std::string> spotlights;
    void spotlit();
    /** The ignored: the name in small letters, then as they write it. */
    std::map<std::string, std::string> ignored;
    unsigned ignoredVersion = 1;
    std::unordered_set<std::string> seen;
    std::deque<std::string> seenOrder;
    bool connected = false;
    unsigned version = 1;
    std::string key, me, trouble, said;
    unsigned lastId = 0, lastChange = 0;
    double clock = 0;
    /** Our name even while chat reconnects, which [me] isn't. */
    std::string self;
    bool past = false;
    std::deque<std::shared_ptr<const Message>> named;
    unsigned mentioned = 0, troubles = 0, talkVersion = 1;
    std::shared_ptr<const Poll> poll;
    long long pollGone = 0;
    std::vector<Talk> conversations;
    std::string failedTo, failedText;
    /** What was sent last, as a refusal doesn't say what it is about. */
    enum Sent { Nothing, Words, Whispered, Voted } last = Nothing;
    /** When we last sent a message, on the [clockNow] clock. */
    long long saidAt = 0;
    View::Login state = View::Out;
    std::vector<std::string> outgoing;
    bool renew = false;
    std::atomic<bool> stopping{false};
    std::thread thread;
    class Socket* socket = nullptr;
};
