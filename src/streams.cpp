#include "streams.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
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
            if (r == std::string::npos || std::sscanf(line.c_str() + r, "RESOLUTION=%dx%d", &width, &height) != 2 || height < 1) height = 1;
        } else if (height && !line.empty() && line[0] != '#') {
            if (line.compare(0, 8, "https://") != 0) line = base.substr(0, base.substr(0, base.find('?')).rfind('/') + 1) + line;
            found.push_back({height, line});
            height = 0;
        }
    }
    std::stable_sort(found.begin(), found.end(), [](const Size& a, const Size& b) { return a.height > b.height; });
    // The one without a height is only the sound, if the others have one.
    while (found.size() > 1 && found[0].height > 1 && found.back().height == 1) found.pop_back();
    return found;
}

std::string Channel::siteName(std::string platform) {
    if (platform == "youtube") return "YouTube";
    if (platform == "linkers") return "linkers.ooo";
    if (platform == "angelthump") return "AngelThump";
    if (!platform.empty()) platform[0] = char(std::toupper(static_cast<unsigned char>(platform[0])));
    return platform;
}

/** What a site says about one channel. */
struct About {
    enum { Unreachable, Missing, Known } answer = Unreachable;
    bool live = false;
    std::string name, title;
    /** Below 0 when the site doesn't say. */
    int viewers = 0;
    /** What to tell instead of the usual words when it can't be played. */
    std::string trouble;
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

/** [video] is the part after "watch?v=". Only live ones have a list of sizes. */
static About askYouTube(const std::string& video) {
    About about;
    about.viewers = -1;
    std::string body;
    long code = 0;
    const std::string question = "{\"context\":{\"client\":{\"clientName\":\"ANDROID\",\"clientVersion\":\"20.10.38\",\"androidSdkVersion\":30,\"osName\":\"Android\",\"osVersion\":\"11\",\"hl\":\"en\"}},\"videoId\":" + Json::quote(video) + "}";
    if (!httpPost("https://www.youtube.com/youtubei/v1/player?prettyPrint=false", question, "Accept: application/json", body, &code)) {
        logLine("YouTube answered %ld", code);
        return about;
    }
    const Json json = Json::parse(body);
    const Json& details = json["videoDetails"];
    const std::string status = json["playabilityStatus"]["status"].str();
    if (status.empty()) {
        logLine("YouTube didn't understand the question");
        return about;
    }
    about.answer = About::Known;
    about.name = details["author"].str();
    about.title = details["title"].str();
    about.video = json["streamingData"]["hlsManifestUrl"].str();
    about.live = status == "OK" && details["isLive"].yes();
    if (about.live) return about;
    logLine("YouTube says %s", status.c_str());
    if (status == "LOGIN_REQUIRED" && json["playabilityStatus"]["reason"].str().find("bot") != std::string::npos) about.trouble = "YouTube is checking for bots. Trying again...";
    else if (status == "LOGIN_REQUIRED") about.trouble = "YouTube wants a sign-in for this one, so it can't play here";
    else if (status == "LIVE_STREAM_OFFLINE") about.trouble = "This YouTube stream is offline. It hasn't started yet, or it's over";
    else if (status == "OK") about.trouble = "This is a YouTube video, not a live stream, so it can't play here";
    else about.trouble = "YouTube says this one isn't available";
    return about;
}

static About askLinkers(const std::string& channel) {
    About about;
    std::string body;
    long code = 0;
    if (!httpGet("https://linkers.ooo/streaming/api/v1/bootstrap?channel=" + escaped(channel), body, &code)) {
        if (code == 404) about.answer = About::Missing;
        else logLine("linkers.ooo answered %ld", code);
        return about;
    }
    const Json json = Json::parse(body);
    if (json.kind != Json::Object) return about;
    const Json& now = json["channel"];
    const std::string state = now["state"].str();
    about.answer = About::Known;
    about.name = now["name"].str();
    about.title = now["title"].str();
    about.viewers = int(now["viewerCount"].num());
    about.video = now["playback"]["url"].str();
    if (!about.video.empty() && about.video[0] == '/') about.video = (about.video.compare(0, 2, "//") == 0 ? "https:" : "https://linkers.ooo") + about.video;
    about.live = !about.video.empty() && (state == "live" || state == "reconnecting");
    if (!about.live && (state == "live" || state == "starting" || state == "reconnecting")) about.trouble = "The stream is starting...";
    return about;
}

/** Like Twitch, AngelThump gives a pass for each viewing. [watch] asks for one. */
static About askAngelThump(std::string channel, bool watch) {
    for (char& l : channel) l = char(std::tolower(static_cast<unsigned char>(l)));
    About about;
    std::string body;
    long code = 0;
    if (!httpGet("https://api.angelthump.com/v3/streams?username=" + escaped(channel), body, &code)) {
        logLine("AngelThump answered %ld", code);
        // It answers a name nobody has with an error, so look for the name itself.
        if (code == 500 && httpGet("https://api.angelthump.com/v3/users?username=" + escaped(channel), body)) {
            const Json users = Json::parse(body);
            if (users.kind == Json::List && users.list.empty()) about.answer = About::Missing;
        }
        return about;
    }
    const Json json = Json::parse(body);
    if (json.kind != Json::List) return about;
    about.answer = About::Known;
    if (json.list.empty()) return about;
    const Json& now = json.list[0];
    const Json& user = now["user"];
    about.live = now["type"].str() == "live";
    about.name = user["display_name"].str();
    about.title = user["title"].str();
    // The count comes as text.
    about.viewers = std::atoi(now["viewer_count"].str("0").c_str());
    if (about.live && user["password_protect"].yes()) {
        about.live = false;
        about.trouble = "This AngelThump stream needs a password, so it can't play here";
    }
    if (!about.live || !watch) return about;
    // The name AngelThump's own player uses for everyone; it isn't anybody's key.
    if (!httpPost("https://vigor.angelthump.com/" + escaped(channel) + "/token", "{\"patreon\":false}", "Identifier: SwnpX0RnA99YdRj0SPqs", body, &code)) {
        logLine("AngelThump gave no pass: %ld", code);
        return about;
    }
    const std::string pass = Json::parse(body)["token"].str();
    if (!pass.empty()) about.video = "https://vigor.angelthump.com/hls/" + escaped(channel) + ".m3u8?token=" + escaped(pass);
    return about;
}

static About ask(const std::string& platform, const std::string& channel, bool watch) {
    return platform == "twitch" ? askTwitch(channel, watch) : platform == "youtube" ? askYouTube(channel) : platform == "linkers" ? askLinkers(channel) : platform == "angelthump" ? askAngelThump(channel, watch) : askKick(channel);
}

/** Looks for Destiny outside Kick. Changes [now], [on] and [channel] if he is live somewhere, or says where in [now.trouble]. */
static void seekDestiny(About& now, std::string& on, std::string& channel) {
    std::string body, only;
    if (httpGet("https://www.destiny.gg/api/info/stream", body)) {
        const Json info = Json::parse(body);
        for (auto& [name, about] : info["data"]["streams"].object) {
            if (!about["live"].yes() || name == "kick") continue;
            const std::string id = name == "linkers" ? "destiny" : about["id"].str();
            Channel there;
            there.platform = name;
            About found;
            if (there.playable() && !id.empty()) found = ask(name, id, true);
            if (found.answer == About::Known && found.live) {
                if (found.viewers < 0) found.viewers = int(about["viewers"].num());
                now = found;
                on = name;
                channel = id;
                return;
            }
            only = "Live on " + Channel::siteName(name) + (there.playable() ? ", but it won't play right now. Trying again..." : ", which this version can't play yet");
        }
    }
    // The site doesn't list this one, so ask there too.
    const About linkers = askLinkers("destiny");
    if (linkers.answer == About::Known && linkers.live) {
        now = linkers;
        on = "linkers";
        channel = "destiny";
        return;
    }
    if (!only.empty()) {
        now.answer = About::Known;
        now.live = false;
        now.trouble = only;
    }
}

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

void Streams::follow() {
    int failures = 0;
    // Twitch starts every new viewing with an ad, and YouTube needs asking only once,
    // so another size or a pause goes on with the same viewing.
    std::vector<Size> kept;
    std::string keptFor, keptOn, keptThere;
    About keptAbout;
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
        const bool destinys = platform == "kick" && channel == "destiny";
        if (platform + "/" + channel != keptFor) kept.clear();
        // What is really played, which can be elsewhere for Destiny.
        std::string on = platform, there = channel;
        About now;
        const bool video = !kept.empty() && keptOn == "youtube";
        if (!video || destinys) now = ask(platform, channel, kept.empty());
        if (video && !now.live) {
            now = keptAbout;
            on = keptOn;
            there = keptThere;
        } else if (destinys && !now.live) seekDestiny(now, on, there);
        // Destiny has moved, so what was kept is the old place's video.
        if (on != keptOn || there != keptThere) kept.clear();
        const std::string site = Channel::siteName(on);
        if (now.answer != About::Known) {
            update(asked, (now.answer == About::Missing ? "There is no such channel on " + site : "Can't reach " + site + ". Trying again...").c_str());
            pause(std::min(30, 5 << std::min(failures++, 3)));
            continue;
        }
        const bool live = now.live;
        {
            std::lock_guard<std::mutex> hold(lock);
            if (wish != asked) continue;
            view.live = live;
            view.on = on;
            view.title = now.title;
            if (now.viewers >= 0) view.viewers = now.viewers;
            if (!destinys && !now.name.empty()) view.name = now.name;
            if (!live) {
                view.height = 0;
                view.sizes.clear();
                view.status = now.trouble.empty() ? view.name + " is offline" : now.trouble;
            }
            version++;
        }
        if (!live) {
            kept.clear();
            failures = 0;
            pause(on == "linkers" && !now.trouble.empty() ? 3 : 30);
            continue;
        }

        const std::string& master = now.video;
        std::vector<Size> all = kept;
        if (all.empty() && master.compare(0, 8, "https://") == 0 && httpGet(master, list)) {
            all = sizes(list, master);
            // One size only: the list is the video itself.
            if (all.empty() && list.find("#EXTINF:") != std::string::npos) all.push_back({1, master});
        }
        const Size* best = nullptr;
        for (const Size& size : all) if (!best || best->height > most) best = &size;
        if (!best) {
            logLine("No video from %s", site.c_str());
            update(asked, (site + " didn't give a video. Trying again...").c_str());
            pause(std::min(30, 5 << std::min(failures++, 3)));
            continue;
        }
        if (on == "twitch" || on == "youtube") {
            kept = all;
            keptOn = on;
            keptThere = there;
            keptAbout = now;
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
                logLine("Playing %s on %s at %s", channel.c_str(), site.c_str(), best->height > 1 ? (std::to_string(best->height) + "p").c_str() : "its only size");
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
                update(asked, "Reconnecting...");
                pause(std::min(20, 1 << std::min(failures, 5)));
                break;
            }
            if (on != "youtube" && std::chrono::steady_clock::now() - checked > std::chrono::seconds(60)) {
                checked = std::chrono::steady_clock::now();
                const About fresh = ask(on, there, false);
                if (fresh.answer != About::Known || !fresh.live) continue;
                std::lock_guard<std::mutex> hold(lock);
                if (wish != asked) break;
                view.title = fresh.title;
                if (fresh.viewers >= 0) view.viewers = fresh.viewers;
                version++;
            }
        }
    }
}
