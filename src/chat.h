#pragma once
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

struct Message {
    enum Kind { Said, Notice, Special } kind = Said;
    std::string nick, text;
    bool action = false, green = false, subscriber = false, moderator = false;
    /** How many people said exactly this in a row. */
    int combo = 1;
    std::vector<std::string> features;
    double when = 0;
    /** The same message keeps its number when it changes, and [change] tells when it last did. */
    unsigned id = 0, change = 0;
};

/** DGG chat. Read only until [login] is given a key. */
class Chat {
public:
    void start();
    void stop();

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
    };
    /** Gives what to show if it changed since [version]. */
    bool changed(unsigned& version, View& view);

    /** Connects again with a login key from the DGG profile page, or without one if it is empty. */
    void login(const std::string& key);
    /** A key has only letters and digits, so nothing else can slip into the connection. */
    static bool plausible(const std::string& key);
    /** Sends a message as the user. False if it can't be sent now. */
    bool say(const std::string& text);

    /** Everything that changed after change number [after], for the page. All of it if [run] isn't ours. */
    std::string since(const std::string& run, unsigned after);

    /** For tests too. */
    void line(const std::string& line);

private:
    void event(const std::string& name, const std::string& data);
    void add(Message message);
    void hide(const std::string& nick);

    std::mutex lock;
    std::deque<std::shared_ptr<const Message>> messages;
    std::shared_ptr<const Message> pinned;
    std::set<std::string> people;
    std::unordered_set<std::string> seen;
    std::deque<std::string> seenOrder;
    bool connected = false;
    unsigned version = 1;
    std::string key, me, trouble, said, run;
    unsigned lastId = 0, lastChange = 0;
    double clock = 0;
    View::Login state = View::Out;
    std::vector<std::string> outgoing;
    bool renew = false;
    std::atomic<bool> stopping{false};
    std::thread thread;
    class Socket* socket = nullptr;
};
