// Follows the chosen stream and keeps the player going, and keeps the list of what others are watching.
#include "streams.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include "json.h"
#include "net.h"
#include "player.h"

void Streams::start(const std::string& first) {
    size_t slash = first.find('/');
    view.on = view.platform = slash == std::string::npos ? "kick" : first.substr(0, slash);
    view.channel = slash == std::string::npos ? first : first.substr(slash + 1);
    view.name = first == "destiny" ? "Destiny" : view.channel;
    view.status = "Connecting...";
    follower = std::thread([this] { follow(); });
#ifndef __PROSPERO__
    // The site allows a limited number of connections an hour from one home, and tests with a made-up chat could
    // use them all up. They get a made-up list instead, with one message on each line, or none.
    if (std::getenv("DGG_LINES")) {
        std::ifstream in(std::getenv("DGG_LIST") ? std::getenv("DGG_LIST") : "");
        for (std::string line; std::getline(in, line);) embeds(line);
        return;
    }
#endif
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

void Streams::update(unsigned asked, const char* status) {
    std::lock_guard<std::mutex> hold(lock);
    // Something else was chosen meanwhile, and this isn't about that.
    if (wish != asked) return;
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
    if (!next.playable() || (next.same(view.platform, view.channel) && !held)) return;
    view = View();
    view.channel = next.id;
    view.platform = view.on = next.platform;
    view.viewers = next.viewers;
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

/** Takes in the site's two kinds of news about streams: where Destiny is live, and what people in chat are watching. */
void Streams::embeds(const std::string& text) {
    if (text.find(":streamInfo\"") != std::string::npos) {
        const Json json = Json::parse(text);
        const Json& sites = json["data"]["streams"];
        std::string on = "kick";
        // Kick first, the same way as the video is looked for.
        if (!sites["kick"]["live"].yes()) for (auto& [name, about] : sites.object) if (about["live"].yes()) { on = name; break; }
        const Json& now = sites[on.c_str()];
        std::lock_guard<std::mutex> hold(lock);
        destiny.on = on;
        const bool was = destiny.live, live = now["live"].yes();
        const auto clock = std::chrono::steady_clock::now();
        // A short break, such as a move to another site, is no news.
        if (heard && !was && live && (offlineSince == std::chrono::steady_clock::time_point() || clock - offlineSince > std::chrono::minutes(5))) arrived++;
        if (heard && was && !live) offlineSince = clock;
        heard = true;
        destiny.live = live;
        destiny.viewers = int(now["viewers"].num());
        destiny.title = destiny.live ? now["status_text"].str() : "";
        destiny.picture = destiny.live ? now["preview"].str() : "";
        if (view.live && view.platform == "kick" && view.channel == "destiny" && view.on == "youtube" && on == "youtube") {
            view.viewers = destiny.viewers;
            version++;
        }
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
        if (!c.plain() || c.platform.empty() || found.size() >= 50) continue;
        if (c.same("kick", "destiny")) { watching = c.watchers; continue; }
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
    // YouTube's own answer has no count of who is watching now, so use the list's.
    if (view.live && view.platform == "youtube") for (const Channel& c : channels) if (c.same("youtube", view.channel) && c.viewers != view.viewers) {
        view.viewers = c.viewers;
        version++;
    }
    destiny.watchers = watching;
    listed++;
}

/** Twitch starts every new viewing with an ad, and YouTube needs asking only once, so another size or a pause goes on with the same viewing. */
struct Kept {
    std::vector<Size> sizes;
    /** What was asked for, and where that is really played, which can be elsewhere for Destiny. */
    std::string wanted, on, there;
    About about;
};

/** Finds out where [platform]/[channel] is really played, into [on] and [there]. Forgets what was kept if that has changed. */
static About find(const std::string& platform, const std::string& channel, Kept& kept, std::string& on, std::string& there) {
    const bool destinys = platform == "kick" && channel == "destiny";
    if (platform + "/" + channel != kept.wanted) kept.sizes.clear();
    on = platform;
    there = channel;
    About now;
    const bool video = !kept.sizes.empty() && kept.on == "youtube";
    if (!video || destinys) now = ask(platform, channel, kept.sizes.empty());
    if (video && !now.live) {
        now = kept.about;
        on = kept.on;
        there = kept.there;
    } else if (destinys && !now.live) seekDestiny(now, on, there);
    // Destiny has moved, so what was kept is the old place's video.
    if (on != kept.on || there != kept.there) kept.sizes.clear();
    return now;
}

static std::vector<Size> sizesOf(const About& now) {
    std::string list;
    if (now.video.compare(0, 8, "https://") != 0 || !httpGet(now.video, list)) return {};
    std::vector<Size> all = sizes(list, now.video);
    // One size only: the list is the video itself.
    if (all.empty() && list.find("#EXTINF:") != std::string::npos) all.push_back({1, now.video});
    return all;
}

/** Waits, but no longer than until something else is asked for. */
void Streams::linger(int seconds, unsigned asked) {
    std::unique_lock<std::mutex> hold(lock);
    turned.wait_for(hold, std::chrono::seconds(seconds), [&] { return stopping || wish != asked; });
    if (wish != asked) failures = 0;
}

/** Waits a little longer after each time it didn't work. */
void Streams::retry(unsigned asked, const std::string& why) {
    update(asked, why.c_str());
    linger(std::min(30, 5 << std::min(failures++, 3)), asked);
}

/**
 * Goes on for as long as the app runs. Each round finds out where the chosen stream is, picks the size, starts the player and
 * watches over it. Then it begins again, because the stream ended or something else was chosen.
 */
void Streams::follow() {
    Kept kept;
    while (!stopping) {
        std::string channel, platform, on, there;
        unsigned asked;
        int most;
        {
            std::lock_guard<std::mutex> hold(lock);
            channel = view.channel;
            platform = view.platform;
            asked = wish;
            most = limit;
        }
        const About now = find(platform, channel, kept, on, there);
        const std::string site = Channel::siteName(on);
        if (now.answer != About::Known) {
            retry(asked, now.answer == About::Missing ? "There is no such channel on " + site : "Can't reach " + site + ". Trying again...");
            continue;
        }
        {
            std::lock_guard<std::mutex> hold(lock);
            if (wish != asked) continue;
            view.live = now.live;
            view.on = on;
            view.title = now.title;
            if (now.viewers >= 0) view.viewers = now.viewers;
            if (!(platform == "kick" && channel == "destiny") && !now.name.empty()) view.name = now.name;
            if (!now.live) {
                view.height = 0;
                view.sizes.clear();
                view.status = now.trouble.empty() ? view.name + " is offline" : now.trouble;
            }
            version++;
        }
        if (!now.live) {
            kept.sizes.clear();
            failures = 0;
            linger(on == "linkers" && !now.trouble.empty() ? 3 : 30, asked);
            continue;
        }

        const std::vector<Size> all = kept.sizes.empty() ? sizesOf(now) : kept.sizes;
        const Size* best = nullptr;
        for (const Size& size : all) if (!best || best->height > most) best = &size;
        if (!best) {
            logLine("No video from %s", site.c_str());
            retry(asked, site + " didn't give a video. Trying again...");
            continue;
        }
        if (on == "twitch" || on == "youtube") kept = {all, platform + "/" + channel, on, there, now};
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
                logLine("Playing %s on %s at %s", channel.c_str(), site.c_str(), best->height > 1 ? (std::to_string(best->height) + "p").c_str() : "its only size");
                player.play(best->url);
            }
        }
        if (watchOver(asked, on, there)) kept.sizes.clear();
    }
}

/** Refreshes the title now and then while a stream plays. Gives whether it ended by itself. */
bool Streams::watchOver(unsigned asked, const std::string& on, const std::string& there) {
    using Clock = std::chrono::steady_clock;
    const auto began = Clock::now();
    auto checked = began;
    while (!stopping) {
        linger(1, asked);
        {
            std::lock_guard<std::mutex> hold(lock);
            if (wish != asked) return false;
        }
        if (player.ended()) {
            failures = Clock::now() - began > std::chrono::seconds(60) ? 0 : failures + 1;
            logLine("Video ended");
            update(asked, "Reconnecting...");
            linger(std::min(20, 1 << std::min(failures, 5)), asked);
            return true;
        }
        if (on == "youtube" || Clock::now() - checked <= std::chrono::seconds(60)) continue;
        checked = Clock::now();
        const About fresh = ask(on, there, false);
        if (fresh.answer != About::Known || !fresh.live) continue;
        std::lock_guard<std::mutex> hold(lock);
        if (wish != asked) return false;
        view.title = fresh.title;
        if (fresh.viewers >= 0) view.viewers = fresh.viewers;
        version++;
    }
    return false;
}
