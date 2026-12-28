#pragma once
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

/**
 * How devices in the home reach the app, always let in first with a code shown on the TV. The page where the
 * user's own phone or laptop gives the login key is there only while its panel is open. DGG on a phone that
 * was let in once may also choose what plays, and nothing else, for as long as it isn't forgotten.
 */
class Phone {
public:
    /** Passes the key on. Gives what went wrong, or nothing. Called on another thread. */
    std::function<std::string(const std::string&)> onKey;
    /** How the login is going: "out", "checking", "in" or "refused". Called on another thread. */
    std::function<std::string()> onState;

    /** Plays a stream: its site and its name there. Gives what went wrong, or nothing. Called on another thread. */
    std::function<std::string(const std::string&, const std::string&)> onPlay;
    /** Passes on the secret for phones that may choose, to be kept. Called on another thread. */
    std::function<void(const std::string&)> onPaired;

    ~Phone() { stop(); }
    void stop();
    enum Panel { Closed, Login, Remote };
    /** Opens the page for logging in, or lets in phones that may choose, with a new code. Or closes both. */
    void panel(Panel next);
    /** Lets phones that know this secret choose what plays. Empty forgets them all. */
    void remember(const std::string& kept);
    bool paired();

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
    void attend(bool needed);
    std::string wrongCode(const std::string& given, Panel at);
    static int openDoor();
    void serve(int door);
    void renew();
    bool known(const std::string& head);
    std::mutex lock;
    View show;
    std::string secret, remote;
    Panel mode = Closed;
    int wrong = 0;
    std::atomic<bool> stopping{false};
    std::thread thread;
};
