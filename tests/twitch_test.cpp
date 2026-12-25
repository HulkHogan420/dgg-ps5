// Picks a Twitch stream from the list, changes its size, and goes to Kick and back. Needs a live channel on each.
#include <SDL2/SDL.h>
#include <cstdio>
#include "../src/net.h"
#include "../src/player.h"
#include "../src/streams.h"
static int bad;
static void check(bool good, const char* what) { std::printf("%s  %s\n", good ? "ok " : "BAD", what); bad += !good; }
int main(int c, char** v) {
    if (c < 3) return std::printf("Usage: twitch_test live-twitch-channel live-kick-channel\n"), 2;
    SDL_Init(SDL_INIT_AUDIO);
    netStart("assets");
    Player player;
    player.start("assets");
    Streams s(player);
    Streams::View view;
    unsigned known = 0;
    auto plays = [&](const char* site) {
        player.shown = 0;
        for (int i = 0; i < 150; i++) {
            SDL_Delay(100);
            player.picture();
            s.changed(known, view);
            if (i > 20 && player.shown > 20 && view.live && view.platform == site && view.status.empty()) return true;
        }
        return false;
    };
    // The same name on both sites must stay two different channels.
    s.start(std::string("twitch/") + v[1]);
    check(plays("twitch"), "Twitch plays");
    check(view.sizes.size() > 1 && view.height == view.sizes[0] && view.viewers > 0 && !view.title.empty(), "with its sizes, title and viewers");
    int small = view.sizes.empty() ? 0 : view.sizes.back();
    s.quality(small);
    check(plays("twitch") && view.height == small, "in the smallest size too");
    s.pause();
    SDL_Delay(1000);
    s.restart();
    check(plays("twitch"), "again after a pause");
    Channel kick;
    kick.id = kick.name = v[2];
    s.choose(kick);
    check(plays("kick") && view.channel == v[2], "Kick after Twitch");
    s.embeds(std::string(R"({"type":"dggApi:embeds","data":[{"platform":"twitch","id":")") + v[1] + R"(","count":9,"mediaItem":{"metadata":{"displayName":"T","live":true}}},{"platform":"youtube","id":"abc","count":5}]})");
    auto list = s.list();
    Channel twitch, youtube;
    for (const Channel& one : list) { if (one.platform == "twitch") twitch = one; if (one.platform == "youtube") youtube = one; }
    s.choose(youtube);
    s.changed(known, view);
    check(!youtube.playable() && view.channel == v[2], "YouTube is still not chosen");
    s.choose(twitch);
    check(plays("twitch") && view.channel == v[1], "Twitch from the list, after Kick");
    s.stop();
    player.shutdown();
    std::printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad;
}
