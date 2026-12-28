// Video and sound. player.cpp begins with how it works.
#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct AVFrame;

/** One picture of the video, ready to draw, and the moment it belongs to in seconds. */
struct Picture {
    AVFrame* frame = nullptr;
    int w = 0, h = 0;
    double at = 0;
    Picture() = default;
    Picture(const Picture&) = delete;
    ~Picture();
};

/** Plays a live video address: sound through SDL, pictures through [picture]. */
class Player {
public:
    void start(const std::string& assets);
    void shutdown();

    /** Neither of these waits. */
    void play(const std::string& url);
    void stop();
    /** The video stopped by itself. */
    bool ended() const { return over; }

    /** The space for the picture on the screen. */
    void space(int w, int h) { wide = w; high = h; }
    /** What to show now, or null. */
    std::shared_ptr<Picture> picture();
    /** Waiting for the network. */
    bool waiting();

    /** For the log and for tests. */
    std::atomic<int> shown{0}, dropped{0};
    double soundLevel();

private:
    struct Sound { double at; std::vector<short> samples; size_t used; };

    void run();
    void session(const std::string& url, int turn);
    void video(struct AVCodecContext* codec, double unit, int turn);
    double clock();
    static void feed(void* self, unsigned char* out, int size);
    bool current(int turn) const { return turn == wish && !quitting; }

    std::string assets;
    std::thread worker;
    std::mutex lock;
    std::condition_variable turned;
    std::string address;
    std::atomic<int> wish{0};
    std::atomic<bool> over{false}, quitting{false};
    std::atomic<int> wide{1440}, high{810};

    unsigned device = 0;
    // Everything below is guarded by [data].
    std::mutex data;
    std::condition_variable moved;
    std::deque<Sound> sounds;
    size_t soundSize = 0;
    bool hasSound = false, flowing = false;
    double heardAt = 0, heardWhen = 0, level = 0;
    std::deque<struct AVPacket*> packets;
    bool finished = false;
    std::deque<std::shared_ptr<Picture>> ready;
    std::vector<std::shared_ptr<Picture>> pool;
    std::shared_ptr<Picture> now;
};
