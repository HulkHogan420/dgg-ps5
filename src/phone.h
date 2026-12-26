#pragma once
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

/**
 * The page where the user's own phone or laptop gives the login key. It is there only while its panel is
 * open on the TV, answers only devices in the home, and lets them in with the code shown there.
 */
class Phone {
public:
    /** Passes the key on. Gives what went wrong, or nothing. Called on another thread. */
    std::function<std::string(const std::string&)> onKey;
    /** How the login is going: "out", "checking", "in" or "refused". Called on another thread. */
    std::function<std::string()> onState;

    ~Phone() { stop(); }
    void stop();
    /** Opens the page with a new code, or closes it. */
    void panel(bool open);

    struct View {
        std::string address, code;
        bool joined = false;
    };
    View view();

    /** For tests too: the whole answer to one request. */
    std::string answer(const std::string& request);
    static std::string field(const std::string& form, const std::string& name);

private:
    void listen();
    static int openDoor();
    void serve(int door);
    void renew();
    bool known(const std::string& head);
    std::mutex lock;
    View show;
    std::string secret;
    int wrong = 0;
    std::atomic<bool> stopping{false};
    std::thread thread;
};
