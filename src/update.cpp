// Asks GitHub for the newest version, and remembers the answer and what was announced.
#include "update.h"
#include <cstdlib>
#include <ctime>
#include <sstream>
#include <vector>
#include "json.h"
#include "kept.h"
#include "net.h"

static const char* const ADDRESS = "https://api.github.com/repos/HulkHogan420/dgg-ps5/releases/latest";
static const long long DAY = 24 * 60 * 60, AGAIN = 60 * 60;

/** The numbers of a version, or none if it is anything but one to four numbers with dots between them. */
static std::vector<int> parts(const std::string& version) {
    std::vector<int> all;
    std::istringstream in(version);
    for (std::string part; std::getline(in, part, '.');) {
        if (part.empty() || part.size() > 5 || part.find_first_not_of("0123456789") != std::string::npos || all.size() == 4) return {};
        all.push_back(std::atoi(part.c_str()));
    }
    if (version.empty() || version.back() == '.') return {};
    return all;
}

std::string Updates::read(const std::string& json) {
    std::string version = Json::parse(json)["tag_name"].str();
    if (!version.empty() && version[0] == 'v') version.erase(0, 1);
    return parts(version).empty() ? "" : version;
}

bool Updates::later(const std::string& a, const std::string& b) {
    std::vector<int> one = parts(a), other = parts(b);
    if (one.empty() || other.empty()) return false;
    one.resize(4);
    other.resize(4);
    return one > other;
}

void Updates::start(const std::string& where, const std::string& version) {
    folder = where;
    own = version;
    // When it was asked, the answer, and what was announced.
    const std::vector<std::string> kept = recallList(folder, "update");
    if (kept.size() >= 2) { asked = std::atoll(kept[0].c_str()); newest = parts(kept[1]).empty() ? "" : kept[1]; }
    if (kept.size() >= 3) announced = kept[2];
    thread = std::thread([this] { work(); });
}

void Updates::stop() {
    stopping = true;
    if (thread.joinable()) thread.join();
}

/** Looks at the clock every minute rather than sleeping for a day, as the PS5 may be in rest mode for part of it. */
void Updates::work() {
    long long failed = 0;
    // The video and chat go first.
    rest(10000, stopping);
    while (!stopping) {
        const long long now = std::time(nullptr);
        // A time that is still to come means the clock was changed.
        if ((now - asked >= DAY || asked > now) && (now - failed >= AGAIN || failed > now)) {
            std::string answer;
            const std::string found = httpGet(ADDRESS, answer) ? read(answer) : "";
            if (stopping) return;
            if (found.empty()) failed = now;
            else {
                std::lock_guard<std::mutex> hold(lock);
                asked = now;
                newest = found;
                save();
                logLine("The newest version is %s", newest.c_str());
            }
        }
        rest(60000, stopping);
    }
}

std::string Updates::newer() {
    std::lock_guard<std::mutex> hold(lock);
    return later(newest, own) ? newest : "";
}

std::string Updates::untold() {
    const std::string version = newer();
    std::lock_guard<std::mutex> hold(lock);
    return version == announced ? "" : version;
}

void Updates::told() {
    std::lock_guard<std::mutex> hold(lock);
    announced = newest;
    save();
}

void Updates::save() {
    std::vector<std::string> all{std::to_string(asked), newest};
    if (!announced.empty()) all.push_back(announced);
    keepList(folder, "update", all);
}
