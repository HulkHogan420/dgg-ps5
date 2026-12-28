// Asks Kick, Twitch, YouTube, linkers.ooo and AngelThump about a channel. Each has its own way of answering.
#include "sites.h"
#include <cstdio>
#include <cstdlib>
#include "json.h"
#include "net.h"

std::vector<Size> sizes(const std::string& list, const std::string& base) {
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
    const std::string question = R"({"context":{"client":{"clientName":"ANDROID","clientVersion":"20.10.38","androidSdkVersion":30,)"
        R"("osName":"Android","osVersion":"11","hl":"en"}},"videoId":)" + Json::quote(video) + "}";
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

About ask(const std::string& platform, const std::string& channel, bool watch) {
    if (platform == "twitch") return askTwitch(channel, watch);
    if (platform == "youtube") return askYouTube(channel);
    if (platform == "linkers") return askLinkers(channel);
    if (platform == "angelthump") return askAngelThump(channel, watch);
    return askKick(channel);
}

void seekDestiny(About& now, std::string& on, std::string& channel) {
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
