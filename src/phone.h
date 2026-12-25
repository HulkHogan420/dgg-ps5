#pragma once
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

/**
 * A small page for the user's own phone, to paste the login key and type messages. It runs only while
 * its panel is open on the TV, answers only devices in the home, and needs the code shown on the TV.
 */
class Phone {
public:
    /** Both give what to tell the person on the phone. Called on another thread. */
    std::function<std::string(const std::string&)> onKey, onSay;

    ~Phone() { close(); }
    void open();
    void close();
    bool isOpen() const { return thread.joinable(); }

    struct View { std::string address, code; };
    View view();

    /** For tests too: the whole answer to one request. */
    std::string answer(const std::string& request);
    static std::string field(const std::string& form, const std::string& name);

private:
    void serve(int door);
    void renew();
    std::mutex lock;
    View show;
    int wrong = 0;
    std::atomic<bool> stopping{false};
    std::thread thread;
};
