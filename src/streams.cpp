#include "streams.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include "json.h"
#include "net.h"
#include "player.h"

struct Size {
    int height;
    std::string url;
};

/** The picture sizes in a stream's list, biggest first. */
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

std::string Channel::siteName(std::string platform) {
    if (!platform.empty()) platform[0] = char(std::toupper(static_cast<unsigned char>(platform[0])));
    return platform;
}

/** What a site says about one channel. */
struct About {
    enum { Unreachable, Missing, Known } answer = Unreachable;
    bool live = false;
    std::string name, title;
    int viewers = 0;
    /** The address of the list of picture sizes. It can hold a key, so it's never logged. */
    std::string video;
};

static About askKick(const std::string& channel) {
    About about;
    std::string body;
    long code = 0;
    if (!httpGet("https://kick.com/api/v2/channels/" + channel, body, &code)) {
        logLine("Kick answered %ld", code);
        if (code == 404) about.answer = About::Missing;
        return about;
    }
    const Json json = Json::parse(body);
    const Json& now = json["livestream"];
    about.answer = About::Known;
    about.live = now.kind == Json::Object && (now["is_live"].yes() || !now["is_live"].has());
    about.name = json["user"]["username"].str();
    about.title = now["session_title"].str();
    about.viewers = int(now["viewer_count"].num());
    about.video = json["playback_url"].str();
    return about;
}

static std::string escaped(const std::string& text) {
    std::string out;
    char hex[4];
    for (unsigned char l : text) {
        if (std::isalnum(l) || l == '-' || l == '_' || l == '.' || l == '~') out += char(l);
        else { std::snprintf(hex, sizeof hex, "%%%02X", l); out += hex; }
    }
    return out;
}

/** Twitch gives a pass for each viewing, which goes into the video's address. [watch] asks for one. */
static About askTwitch(std::string channel, bool watch) {
    for (char& l : channel) l = char(std::tolower(static_cast<unsigned char>(l)));
    About about;
    std::string query = "query($c:String!){user(login:$c){displayName stream{type title viewersCount}}";
    if (watch) query += "streamPlaybackAccessToken(channelName:$c,params:{platform:\"web\",playerBackend:\"mediaplayer\",playerType:\"site\"}){value signature}";
    std::string body;
    long code = 0;
    // The name Twitch's own web page uses; it isn't anybody's key.
    if (!httpPost("https://gql.twitch.tv/gql", "{\"query\":" + Json::quote(query + "}") + ",\"variables\":{\"c\":" + Json::quote(channel) + "}}",
                  "Client-ID: kimne78kx3ncx6brgo4mv6wki5h1ko", body, &code)) {
        logLine("Twitch answered %ld", code);
        return about;
    }
    const Json json = Json::parse(body);
    const Json& data = json["data"];
    if (data.kind != Json::Object) {
        logLine("Twitch didn't understand the question");
        return about;
    }
    const Json& user = data["user"];
    about.answer = user.kind == Json::Object ? About::Known : About::Missing;
    about.live = user["stream"].kind == Json::Object;
    about.name = user["displayName"].str();
    about.title = user["stream"]["title"].str();
    about.viewers = int(user["stream"]["viewersCount"].num());
    const Json& pass = data["streamPlaybackAccessToken"];
    if (about.live && !pass["value"].str().empty())
        about.video = "https://usher.ttvnw.net/api/channel/hls/" + channel + ".m3u8?allow_source=true&player_backend=mediaplayer&playlist_include_framerate=true&supported_codecs=h264&sig=" +
            escaped(pass["signature"].str()) + "&token=" + escaped(pass["value"].str());
    return about;
}

static About ask(const std::string& platform, const std::string& channel, bool watch) {
    return platform == "twitch" ? askTwitch(channel, watch) : askKick(channel);
}

void Streams::start(const std::string& first) {
    bool twitch = first.compare(0, 7, "twitch/") == 0;
    view.platform = twitch ? "twitch" : "kick";
    view.channel = twitch ? first.substr(7) : first;
    view.name = first == "destiny" ? "Destiny" : view.channel;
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
    if (!next.playable() || (next.same(view.platform, view.channel) && !held)) return;
    view = View();
    view.channel = next.id;
    view.platform = next.platform;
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
    destiny.watchers = watching;
    listed++;
}

void Streams::follow() {
    int failures = 0;
    // Twitch starts every new viewing with an ad, so another size or a pause goes on with the same one.
    std::vector<Size> kept;
    std::string keptFor;
    while (!stopping) {
        std::string channel, platform;
        unsigned asked;
        int most;
        {
            std::lock_guard<std::mutex> hold(lock);
            channel = view.channel;
            platform = view.platform;
            asked = wish;
            most = limit;
        }
        auto pause = [&](int seconds) {
            std::unique_lock<std::mutex> hold(lock);
            turned.wait_for(hold, std::chrono::seconds(seconds), [&] { return stopping || wish != asked; });
            if (wish != asked) failures = 0;
        };

        std::string body, list;
        const std::string site = Channel::siteName(platform);
        const bool destinys = platform == "kick" && channel == "destiny";
        if (platform + "/" + channel != keptFor) kept.clear();
        const About now = ask(platform, channel, kept.empty());
        if (now.answer != About::Known) {
            update((now.answer == About::Missing ? "There is no such channel on " + site : "Can't reach " + site + ". Trying again...").c_str());
            pause(std::min(30, 5 << std::min(failures++, 3)));
            continue;
        }
        const bool live = now.live;
        std::string elsewhere;
        if (!live && destinys && httpGet("https://www.destiny.gg/api/info/stream", body)) {
            Json info = Json::parse(body);
            for (auto& [name, about] : info["data"]["streams"].object) if (about["live"].yes() && name != "kick") elsewhere = name;
        }
        {
            std::lock_guard<std::mutex> hold(lock);
            if (wish != asked) continue;
            view.live = live;
            view.title = now.title;
            view.viewers = now.viewers;
            if (!destinys && !now.name.empty()) view.name = now.name;
            if (!live) {
                view.height = 0;
                view.sizes.clear();
                view.status = elsewhere == "youtube" ? "Live on YouTube, which this version can't play yet" :
                    !elsewhere.empty() ? "Live on " + Channel::siteName(elsewhere) + (elsewhere == "twitch" ? "" : ", which this version can't play yet") : view.name + " is offline";
            }
            version++;
        }
        if (!live) {
            kept.clear();
            failures = 0;
            pause(30);
            continue;
        }

        const std::string& master = now.video;
        std::vector<Size> all = kept;
        if (all.empty() && master.compare(0, 8, "https://") == 0 && httpGet(master, list)) all = sizes(list, master);
        const Size* best = nullptr;
        for (const Size& size : all) if (!best || best->height > most) best = &size;
        if (!best) {
            logLine("No video from %s", site.c_str());
            update((site + " didn't give a video. Trying again...").c_str());
            pause(std::min(30, 5 << std::min(failures++, 3)));
            continue;
        }
        if (platform == "twitch") {
            kept = all;
            keptFor = platform + "/" + channel;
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
                logLine("Playing %s on %s at %dp", channel.c_str(), site.c_str(), best->height);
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
                kept.clear();
                update("Reconnecting...");
                pause(std::min(20, 1 << std::min(failures, 5)));
                break;
            }
            if (std::chrono::steady_clock::now() - checked > std::chrono::seconds(60)) {
                checked = std::chrono::steady_clock::now();
                const About fresh = ask(platform, channel, false);
                if (fresh.answer != About::Known || !fresh.live) continue;
                std::lock_guard<std::mutex> hold(lock);
                if (wish != asked) break;
                view.title = fresh.title;
                view.viewers = fresh.viewers;
                version++;
            }
        }
    }
}
