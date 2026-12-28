// DGG's emotes and badges, ready to be drawn.
#pragma once
#include <atomic>
#include <chrono>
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
    /** The subscription it needs, or 0. */
    int tier = 0;
    /** Only for subscribers of the Blue Wave podcast. */
    bool podcast = false;
};

/** What the site calls a flair: a colour for someone's name, a badge before it, or both. */
struct Flair {
    std::string name;
    bool coloured = false, rainbow = false;
    uint8_t r = 0, g = 0, b = 0;
    /** Without an address there is no badge. */
    Emote badge;
};

/** How a name is shown. Until [known], the site's list hasn't arrived. */
struct NameLook {
    bool known = false, coloured = false, rainbow = false;
    uint8_t r = 0, g = 0, b = 0;
    std::vector<const Emote*> badges;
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
    /** The emotes with [part] in their name, ignoring case. Those that start with it come first. */
    std::vector<const Emote*> with(const std::string& part);
    /** Its picture, or nothing until it has arrived. [still] ones are kept apart, so that a list of
        them all doesn't use up the memory for moving ones. */
    std::shared_ptr<const EmotePicture> picture(const Emote* emote, bool still = false);
    /** The colour and badges that go with what chat says about someone. */
    NameLook look(const std::vector<std::string>& features);
    /** Goes up when something new can be drawn. */
    unsigned version() const { return news; }
    /** For tests too. */
    static std::vector<Emote> read(const std::string& json, const std::string& css);
    /** The most important first. */
    static std::vector<Flair> readFlairs(const std::string& json);
    static std::shared_ptr<EmotePicture> open(const Emote& emote, const std::string& file, bool still);

private:
    enum State { Idle, Asked, Here, Broken };
    struct Entry {
        Emote emote;
        State state = Idle;
        bool still = false;
        /** After a failed download: when to try again. */
        std::chrono::steady_clock::time_point again{};
        std::shared_ptr<const EmotePicture> picture;
    };
    void work(bool first);
    bool load();
    bool loadFlairs();
    std::mutex lock;
    std::condition_variable turned;
    std::unordered_map<std::string, Entry> all, stills;
    /** Never changes once it has arrived. */
    std::vector<Flair> flairs;
    std::vector<std::string> order;
    std::deque<Entry*> asked;
    size_t held = 0;
    std::atomic<unsigned> news{0};
    std::atomic<bool> stopping{false};
    std::vector<std::thread> threads;
};
