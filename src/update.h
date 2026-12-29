// Finding out about newer versions of DGG. It only tells: nothing is ever downloaded or installed.
#pragma once
#include <atomic>
#include <mutex>
#include <string>
#include <thread>

/** Asks GitHub about once a day, while DGG is open, which version is the newest. Only the version number is of interest. */
class Updates {
public:
    /** [folder] is where the last answer is kept, and [own] is the version this is, such as "1.14". */
    void start(const std::string& folder, const std::string& own);
    void stop();
    /** The newest version, if it is newer than this one, or nothing. */
    std::string newer();
    /** The same, but nothing once [told] was called for it, so that each version is announced only once. */
    std::string untold();
    void told();

    /** The version in GitHub's answer, or nothing if it isn't an ordinary version number. */
    static std::string read(const std::string& json);
    /** Whether [a] is newer than [b]. Part by part, as 1.10 comes after 1.9. */
    static bool later(const std::string& a, const std::string& b);

private:
    void work();
    void save();
    std::string folder, own, newest, announced;
    long long asked = 0;
    std::mutex lock;
    std::atomic<bool> stopping{false};
    std::thread thread;
};
