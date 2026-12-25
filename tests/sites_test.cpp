// Goes from site to site: Twitch, Kick, YouTube, linkers.ooo and AngelThump. Needs something live on each;
// DGG_STANDIN can stand in for linkers.ooo.
#include <SDL2/SDL.h>
#include <cstdio>
#include "../src/net.h"
#include "../src/player.h"
#include "../src/streams.h"
static int bad;
static void check(bool good, const char* what) { std::printf("%s  %s\n", good ? "ok " : "BAD", what); bad += !good; }
int main(int c, char** v) {
    if (c < 5) return std::printf("Usage: sites_test twitch-channel kick-channel youtube-video linkers-channel [angelthump-channel]\n"), 2;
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
    s.embeds(std::string(R"({"type":"dggApi:embeds","data":[{"platform":"twitch","id":")") + v[1] + R"(","count":9,"mediaItem":{"metadata":{"displayName":"T","live":true}}},{"platform":"rumble","id":"abc","count":5},{"platform":"linkers","id":")" + v[4] + R"(","count":4},{"platform":"youtube","id":")" + v[3] + R"(","count":3,"mediaItem":{"metadata":{"viewers":77,"live":true}}}]})");
    auto list = s.list();
    Channel twitch, youtube, rumble, linkers;
    for (const Channel& one : list) { if (one.platform == "twitch") twitch = one; if (one.platform == "youtube") youtube = one; if (one.platform == "rumble") rumble = one; if (one.platform == "linkers") linkers = one; }
    s.choose(rumble);
    s.changed(known, view);
    check(!rumble.playable() && view.channel == v[2], "a site it can't play is not chosen");
    s.choose(twitch);
    check(plays("twitch") && view.channel == v[1], "Twitch from the list, after Kick");
    s.quality(1080);
    s.choose(youtube);
    check(plays("youtube") && view.viewers == 77 && view.sizes.size() > 2 && !view.title.empty(), "YouTube, with the list's viewers");
    s.quality(360);
    check(plays("youtube") && view.height == 360, "in another size");
    s.pause();
    SDL_Delay(500);
    s.restart();
    check(plays("youtube"), "again after a pause");
    s.choose(linkers);
    check(plays("linkers") && view.on == "linkers" && view.viewers > 0, "linkers.ooo");
    if (c > 5) {
        Channel angel;
        angel.platform = "angelthump";
        angel.id = angel.name = "nobodyhere99x";
        s.choose(angel);
        for (int i = 0; i < 80 && view.status.find("no such channel") == std::string::npos; i++) { SDL_Delay(100); s.changed(known, view); }
        check(view.status == "There is no such channel on AngelThump", "a missing AngelThump channel");
        angel.id = angel.name = v[5];
        s.choose(angel);
        check(plays("angelthump") && view.on == "angelthump" && view.viewers > 0 && !view.title.empty(), "AngelThump");
        s.pause();
        SDL_Delay(500);
        s.restart();
        check(plays("angelthump"), "again after a pause");
    }
    s.stop();
    player.shutdown();
    std::printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad;
}
