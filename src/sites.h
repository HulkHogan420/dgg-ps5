#pragma once
#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

// What Kick, Twitch, YouTube, linkers.ooo and AngelThump say about their streams.

struct Channel {
    std::string id, name, platform = "kick", title, picture;
    /** People from chat watching it here, and everyone watching it. */
    int watchers = 0, viewers = 0;
    bool live = true;
    /** Where it is live, if that isn't [platform]: Destiny is followed from site to site. */
    std::string on;
    bool playable() const { return platform == "kick" || platform == "twitch" || platform == "youtube" || platform == "linkers" || platform == "angelthump"; }
    /** Whether the name can go into an address as it is. */
    bool plain() const { return !id.empty() && id.size() < 65 && std::all_of(id.begin(), id.end(), [](unsigned char l) { return std::isalnum(l) || l == '_' || l == '-'; }); }
    std::string site() const { return siteName(on.empty() ? platform : on); }
    bool same(const std::string& site, const std::string& channel) const { return platform == site && id == channel; }
    /** "youtube" as people write it: "YouTube". */
    static std::string siteName(std::string platform);
};

/** One picture size a stream comes in, and the address of its video. */
struct Size {
    int height;
    std::string url;
};

/** The picture sizes in a stream's list, biggest first. */
std::vector<Size> sizes(const std::string& list, const std::string& base);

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

/** Asks a site about a channel. [watch] also asks for the video, which on some sites counts as a new viewing. */
About ask(const std::string& platform, const std::string& channel, bool watch);
/** Looks for Destiny outside Kick. Changes [now], [on] and [channel] if he is live somewhere, or says where in [now.trouble]. */
void seekDestiny(About& now, std::string& on, std::string& channel);
