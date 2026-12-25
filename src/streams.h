#pragma once
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct Channel {
    std::string id, name;
    int watchers = 0;
};

/** Finds out who is live on Kick, and keeps [Player] supplied with the right video address. */
class Streams {
public:
    explicit Streams(class Player& player) : player(player) {}
    void start(const std::string& first);
    void stop();

    struct View {
        std::string channel, name, title, status;
        int viewers = 0, height = 0;
        /** The picture heights this stream comes in, biggest first. */
        std::vector<int> sizes;
        bool live = false;
    };
    bool changed(unsigned& version, View& view);

    /** To the next or previous channel: Destiny first, then what chat is watching on Kick. */
    void step(int by);
    /** Uses the biggest picture that is no taller than this. */
    void quality(int height);
    /** Starts again at the live moment. */
    void restart();
    /** Stays silent until [restart] or [step], even if a stream starts. */
    void pause();

private:
    void follow();
    void embeds(const std::string& text);
    void update(const char* status);
    void wake();

    class Player& player;
    std::mutex lock;
    std::condition_variable turned;
    View view;
    std::vector<Channel> channels{{"destiny", "Destiny", 0}};
    unsigned version = 1, wish = 1;
    int limit = 1080;
    bool held = false;
    std::atomic<bool> stopping{false};
    std::thread follower, lister;
};
