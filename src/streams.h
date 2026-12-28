#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "sites.h"

/** Finds out who is live on Kick, Twitch, YouTube, linkers.ooo or AngelThump, and keeps [Player] supplied with the right video address. */
class Streams {
public:
    explicit Streams(class Player& player) : player(player) {}
    /** A Kick channel, or one elsewhere: "twitch/name", "youtube/video", "linkers/name", "angelthump/name". */
    void start(const std::string& first);
    void stop();

    struct View {
        std::string channel, platform = "kick", on = "kick", name, title, status;
        int viewers = 0, height = 0;
        /** The picture heights this stream comes in, biggest first. */
        std::vector<int> sizes;
        bool live = false;
    };
    bool changed(unsigned& version, View& view);

    /** What chat is watching, the most watched first. Destiny comes before it while live, and after it otherwise. */
    std::vector<Channel> list();
    /** Goes up when the list changes. */
    unsigned listVersion() const { return listed; }
    /** Goes up when Destiny goes live after being offline for a while. */
    unsigned arrivals() const { return arrived; }
    void choose(const Channel& next);
    /** Uses the biggest picture that is no taller than this. */
    void quality(int height);
    /** Starts again at the live moment. */
    void restart();
    /** Stays silent until [restart] or [choose], even if a stream starts. */
    void pause();

    /** For tests too: one message from the site's list of streams. */
    void embeds(const std::string& text);

private:
    void follow();
    bool watchOver(unsigned asked, const std::string& on, const std::string& there);
    void linger(int seconds, unsigned asked);
    void retry(unsigned asked, const std::string& why);
    void update(unsigned asked, const char* status);
    void wake();

    class Player& player;
    std::mutex lock;
    std::condition_variable turned;
    View view;
    std::vector<Channel> channels;
    Channel destiny;
    std::atomic<unsigned> listed{1}, arrived{0};
    /** Whether the site has said yet if Destiny is live, and since when he isn't. */
    bool heard = false;
    std::chrono::steady_clock::time_point offlineSince{};
    unsigned version = 1, wish = 1;
    int limit = 1080;
    bool held = false;
    std::atomic<bool> stopping{false};
    /** How often in a row it didn't work. Only for [follow]. */
    int failures = 0;
    std::thread follower, lister;
};
