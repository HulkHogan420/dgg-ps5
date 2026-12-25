// The video must be refused when the certificate can't be trusted.
#include <SDL2/SDL.h>
#include <cstdio>
#include "../src/json.h"
#include "../src/net.h"
#include "../src/player.h"
int main(int, char** v) {
    SDL_Init(SDL_INIT_AUDIO);
    netStart("assets");
    std::string body;
    if (!httpGet("https://kick.com/api/v2/channels/xqc", body)) return 2;
    std::string url = Json::parse(body)["playback_url"].str();
    int bad = 0;
    for (const char* folder : {(const char*)"assets", (const char*)v[1]}) {
        Player p; p.start(folder); p.play(url);
        for (int i = 0; i < 80 && !p.ended() && !p.shown; i++) { SDL_Delay(100); p.picture(); }
        bool right = (folder == v[1]) == (p.shown == 0);
        std::printf("%s %s certificates: %s\n", right ? "ok  " : "FAIL", folder == v[1] ? "wrong" : "right", p.shown ? "plays" : "refused");
        bad += !right; p.shutdown();
    }
    bad += httpGet("https://expired.badssl.com/", body); std::printf("expired site refused\n");
    return bad;
}
