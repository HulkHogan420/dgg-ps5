#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

/** The little pictures of streams in the menu, fetched on another thread. */
class Thumbs {
public:
    static const int WIDE = 224, HIGH = 126;
    using Dots = std::vector<uint8_t>;
    void start();
    void stop();
    /** The picture at this address, or nothing yet. Asks again for one that is over a minute old. */
    std::shared_ptr<const Dots> get(const std::string& url);
    /** Goes up when something new can be drawn. */
    unsigned version() const { return news; }
    /** For tests too. Nothing if the file can't be opened. */
    static std::shared_ptr<const Dots> open(const std::string& file);

private:
    struct Entry { std::shared_ptr<const Dots> dots; long long asked = 0; bool waiting = false; };
    std::mutex lock;
    std::condition_variable turned;
    std::map<std::string, Entry> all;
    std::atomic<unsigned> news{0};
    std::atomic<bool> stopping{false};
    std::thread thread;
};
