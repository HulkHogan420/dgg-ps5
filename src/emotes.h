#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

/** An emote's frames at the size they're shown, 4 bytes a dot with the see-through part worked in. */
struct EmotePicture {
    std::vector<std::vector<uint8_t>> frames;
    /** When each frame ends, in thousandths of a second from the start. */
    std::vector<int> ends;
    int rounds = 1, rest = 0;
    /** The frame to show [age] ms after it appeared. [moving] turns true if there's more to come. With [again] it never rests. */
    const std::vector<uint8_t>& at(uint32_t age, bool& moving, bool again = false) const;
};

struct Emote {
    std::string name, url;
    /** One frame in the site's picture: some are long strips of frames side by side. */
    int width = 0, height = 0, frames = 1, millis = 1000, rest = 0;
    bool strip = false;
    /** On the TV. */
    int w = 0, h = 0;
};

/** DGG's emotes. The list and each picture are fetched on other threads, pictures only once used. */
class Emotes {
public:
    void start();
    void stop();
    /** The emote with this exact name, or nothing. Also nothing if its picture can't be opened. */
    const Emote* find(const std::string& word);
    /** Emote names that start with [start], ignoring case, best first and at most [most]. */
    std::vector<std::string> startingWith(const std::string& start, size_t most);
    /** Its picture, or nothing until it has arrived. */
    std::shared_ptr<const EmotePicture> picture(const Emote* emote);
    /** Goes up when something new can be drawn. */
    unsigned version() const { return news; }
    /** The names, and the colours of people's names, for the page on the phone. */
    std::string page();

    /** For tests too. */
    static std::vector<Emote> read(const std::string& json, const std::string& css);
    static std::shared_ptr<EmotePicture> open(const Emote& emote, const std::string& file, bool still);

private:
    enum State { Idle, Asked, Here, Broken };
    struct Entry {
        Emote emote;
        State state = Idle;
        std::shared_ptr<const EmotePicture> picture;
    };
    void work(bool first);
    bool load();
    std::mutex lock;
    std::condition_variable turned;
    std::unordered_map<std::string, Entry> all;
    std::vector<std::string> order;
    std::deque<Entry*> asked;
    std::string forPage = "{\"emotes\":[],\"colours\":[]}";
    size_t held = 0;
    std::atomic<unsigned> news{0};
    std::atomic<bool> stopping{false};
    std::vector<std::thread> threads;
};
