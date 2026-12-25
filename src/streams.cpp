#include "streams.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include "json.h"
#include "net.h"
#include "player.h"

struct Size {
    int height;
    std::string url;
};

/** The picture sizes in Kick's list, biggest first. */
static std::vector<Size> sizes(const std::string& list, const std::string& base) {
    std::vector<Size> found;
    int height = 0;
    for (size_t at = 0; at < list.size();) {
        size_t end = std::min(list.find('\n', at), list.size());
        std::string line = list.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.compare(0, 18, "#EXT-X-STREAM-INF:") == 0) {
            int width = 0;
            size_t r = line.find("RESOLUTION=");
            if (r == std::string::npos || std::sscanf(line.c_str() + r, "RESOLUTION=%dx%d", &width, &height) != 2) height = 1;
        } else if (height && !line.empty() && line[0] != '#') {
            if (line.compare(0, 8, "https://") != 0) line = base.substr(0, base.substr(0, base.find('?')).rfind('/') + 1) + line;
            found.push_back({height, line});
            height = 0;
        }
    }
    std::stable_sort(found.begin(), found.end(), [](const Size& a, const Size& b) { return a.height > b.height; });
    return found;
}

void Streams::start(const std::string& first) {
    view.channel = first;
    view.name = first == "destiny" ? "Destiny" : first;
    view.status = "Connecting...";
    follower = std::thread([this] { follow(); });
    lister = std::thread([this] {
        Socket wire;
        wire.onText = [this](const std::string& text) { embeds(text); };
        wire.run("live.destiny.gg", "/", stopping);
    });
}

void Streams::stop() {
    stopping = true;
    turned.notify_all();
    if (follower.joinable()) follower.join();
    if (lister.joinable()) lister.join();
}

bool Streams::changed(unsigned& known, View& out) {
    std::lock_guard<std::mutex> hold(lock);
    if (known == version) return false;
    known = version;
    out = view;
    return true;
}

void Streams::update(const char* status) {
    std::lock_guard<std::mutex> hold(lock);
    view.status = status;
    version++;
}

/** Call while holding the lock. */
void Streams::wake() {
    held = false;
    wish++;
    version++;
    player.stop();
    turned.notify_all();
}

std::vector<Channel> Streams::list() {
    std::lock_guard<std::mutex> hold(lock);
    std::vector<Channel> all{destiny};
    all[0].id = "destiny";
    all[0].name = "Destiny";
    all.insert(destiny.live ? all.end() : all.begin(), channels.begin(), channels.end());
    return all;
}

void Streams::choose(const Channel& next) {
    std::lock_guard<std::mutex> hold(lock);
    if (!next.playable() || (next.id == view.channel && !held)) return;
    view = View();
    view.channel = next.id;
    view.name = next.name;
    view.status = "Loading...";
    wake();
}

void Streams::quality(int height) {
    std::lock_guard<std::mutex> hold(lock);
    limit = height;
    // Already playing that one: no need to load it again.
    if (view.height == height) return;
    view.status = "Loading...";
    wake();
}

void Streams::restart() {
    std::lock_guard<std::mutex> hold(lock);
    view.status = "Loading...";
    wake();
}

void Streams::pause() {
    std::lock_guard<std::mutex> hold(lock);
    held = true;
    player.stop();
}

void Streams::embeds(const std::string& text) {
    if (text.find(":streamInfo\"") != std::string::npos) {
        const Json json = Json::parse(text);
        const Json& kick = json["data"]["streams"]["kick"];
        std::lock_guard<std::mutex> hold(lock);
        destiny.live = kick["live"].yes();
        destiny.viewers = int(kick["viewers"].num());
        destiny.title = destiny.live ? kick["status_text"].str() : "";
        destiny.picture = destiny.live ? kick["preview"].str() : "";
        listed++;
        return;
    }
    if (text.find(":embeds\"") == std::string::npos) return;
    const Json json = Json::parse(text);
    std::vector<Channel> found;
    int watching = 0;
    for (const Json& item : json["data"].list) {
        Channel c;
        c.id = item["id"].str();
        c.platform = item["platform"].str();
        c.watchers = int(item["count"].num());
        bool plain = !c.id.empty() && c.id.size() < 65 && std::all_of(c.id.begin(), c.id.end(), [](unsigned char l) { return std::isalnum(l) || l == '_' || l == '-'; });
        if (!plain || c.platform.empty() || found.size() >= 50) continue;
        if (c.playable() && c.id == "destiny") { watching = c.watchers; continue; }
        const Json& about = item["mediaItem"]["metadata"];
        c.name = about["displayName"].str(c.id);
        c.title = about["title"].str();
        c.picture = about["previewUrl"].str();
        c.viewers = int(about["viewers"].num());
        c.live = about["live"].yes();
        found.push_back(c);
    }
    std::stable_sort(found.begin(), found.end(), [](const Channel& a, const Channel& b) { return a.watchers > b.watchers; });
    std::lock_guard<std::mutex> hold(lock);
    if (found.size() != channels.size()) logLine("Chat is watching %d other streams", int(found.size()));
    channels = found;
    destiny.watchers = watching;
    listed++;
}

void Streams::follow() {
    int failures = 0;
    while (!stopping) {
        std::string channel;
        unsigned asked;
        int most;
        {
            std::lock_guard<std::mutex> hold(lock);
            channel = view.channel;
            asked = wish;
            most = limit;
        }
        auto pause = [&](int seconds) {
            std::unique_lock<std::mutex> hold(lock);
            turned.wait_for(hold, std::chrono::seconds(seconds), [&] { return stopping || wish != asked; });
            if (wish != asked) failures = 0;
        };

        std::string body, list;
        long code = 0;
        bool reached = httpGet("https://kick.com/api/v2/channels/" + channel, body, &code);
        if (!reached) {
            logLine("Kick answered %ld", code);
            update(code == 404 ? "There is no such channel on Kick" : "Can't reach Kick. Trying again...");
            pause(std::min(30, 5 << std::min(failures++, 3)));
            continue;
        }
        Json json = Json::parse(body);
        const Json& now = json["livestream"];
        bool live = now.kind == Json::Object && (now["is_live"].yes() || !now["is_live"].has());
        std::string elsewhere;
        if (!live && channel == "destiny" && httpGet("https://www.destiny.gg/api/info/stream", body)) {
            Json info = Json::parse(body);
            for (auto& [name, about] : info["data"]["streams"].object) if (about["live"].yes() && name != "kick") elsewhere = name;
        }
        {
            std::lock_guard<std::mutex> hold(lock);
            if (wish != asked) continue;
            view.live = live;
            view.title = now["session_title"].str();
            view.viewers = int(now["viewer_count"].num());
            view.name = channel == "destiny" ? "Destiny" : json["user"]["username"].str(view.name);
            if (!live) {
                view.height = 0;
                view.sizes.clear();
                view.status = elsewhere == "youtube" ? "Live on YouTube, which this version can't play yet" :
                    !elsewhere.empty() ? "Live on " + elsewhere + ", which this version can't play yet" : view.name + " is offline";
            }
            version++;
        }
        if (!live) {
            failures = 0;
            pause(30);
            continue;
        }

        std::string master = json["playback_url"].str();
        std::vector<Size> all;
        if (master.compare(0, 8, "https://") == 0 && httpGet(master, list)) all = sizes(list, master);
        const Size* best = nullptr;
        for (const Size& size : all) if (!best || best->height > most) best = &size;
        if (!best) {
            logLine("No video address in Kick's answer");
            update("Kick didn't give a video. Trying again...");
            pause(std::min(30, 5 << std::min(failures++, 3)));
            continue;
        }
        {
            std::lock_guard<std::mutex> hold(lock);
            if (wish != asked) continue;
            view.height = best->height;
            view.sizes.clear();
            for (const Size& size : all) if (size.height > 1 && (view.sizes.empty() || view.sizes.back() != size.height)) view.sizes.push_back(size.height);
            view.status.clear();
            version++;
            if (held) player.stop();
            else {
                logLine("Playing %s at %dp", channel.c_str(), best->height);
                player.play(best->url);
            }
        }
        auto began = std::chrono::steady_clock::now(), checked = began;
        // Watch over it, and refresh the title now and then.
        while (!stopping) {
            pause(1);
            {
                std::lock_guard<std::mutex> hold(lock);
                if (wish != asked) break;
            }
            if (player.ended()) {
                failures = std::chrono::steady_clock::now() - began > std::chrono::seconds(60) ? 0 : failures + 1;
                logLine("Video ended");
                update("Reconnecting...");
                pause(std::min(20, 1 << std::min(failures, 5)));
                break;
            }
            if (std::chrono::steady_clock::now() - checked > std::chrono::seconds(60)) {
                checked = std::chrono::steady_clock::now();
                if (!httpGet("https://kick.com/api/v2/channels/" + channel, body)) continue;
                Json fresh = Json::parse(body);
                if (fresh["livestream"].kind != Json::Object) continue;
                std::lock_guard<std::mutex> hold(lock);
                if (wish != asked) break;
                view.title = fresh["livestream"]["session_title"].str();
                view.viewers = int(fresh["livestream"]["viewer_count"].num());
                version++;
            }
        }
    }
}
