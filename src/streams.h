#pragma once
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct Channel {
    std::string id, name, platform = "kick", title, picture;
    /** People from chat watching it here, and everyone watching it. */
    int watchers = 0, viewers = 0;
    bool live = true;
    bool playable() const { return platform == "kick" || platform == "twitch"; }
    bool same(const std::string& site, const std::string& channel) const { return platform == site && id == channel; }
    /** "twitch" as people write it: "Twitch". */
    static std::string siteName(std::string platform);
};

/** Finds out who is live on Kick or Twitch, and keeps [Player] supplied with the right video address. */
class Streams {
public:
    explicit Streams(class Player& player) : player(player) {}
    /** A Kick channel, or "twitch/name" for one on Twitch. */
    void start(const std::string& first);
    void stop();

    struct View {
        std::string channel, platform = "kick", name, title, status;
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
    void update(const char* status);
    void wake();

    class Player& player;
    std::mutex lock;
    std::condition_variable turned;
    View view;
    std::vector<Channel> channels;
    Channel destiny;
    std::atomic<unsigned> listed{1};
    unsigned version = 1, wish = 1;
    int limit = 1080;
    bool held = false;
    std::atomic<bool> stopping{false};
    std::thread follower, lister;
};
