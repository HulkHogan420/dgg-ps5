#pragma once
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

/**
 * The live chat page for the user's own phone or laptop. It answers only devices in the home. A device
 * is let in with the code on the TV, which works only while its panel is open, and is then remembered.
 */
class Phone {
public:
    /** Pass the key or message on. Both give what went wrong, or nothing. Called on another thread. */
    std::function<std::string(const std::string&)> onKey, onSay;
    /** The chat since a change number, and the emotes and name colours, both as JSON. */
    std::function<std::string(const std::string& run, unsigned after)> onChat;
    std::function<std::string()> onEmotes;
    /** Everyone in chat, as JSON. */
    std::function<std::string()> onPeople;
    /** Keeps the secret that let-in devices carry, or removes it when empty. */
    std::function<void(const std::string&)> onSecret;

    ~Phone() { stop(); }
    /** Begins answering devices let in before. [secret] is what was kept then. */
    void start(const std::string& secret);
    void stop();
    /** Shows a new code, or stops accepting it. */
    void panel(bool open);
    /** Every device needs a code again. */
    void forget();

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
