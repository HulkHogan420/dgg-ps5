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
};

/** DGG chat, read only. */
class Chat {
public:
    void start();
    void stop();

    struct View {
        std::vector<std::shared_ptr<const Message>> messages;
        std::shared_ptr<const Message> pinned;
        int people = 0;
        bool connected = false;
    };
    /** Gives what to show if it changed since [version]. */
    bool changed(unsigned& version, View& view);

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
    std::atomic<bool> stopping{false};
    std::thread thread;
    class Socket* socket = nullptr;
};
