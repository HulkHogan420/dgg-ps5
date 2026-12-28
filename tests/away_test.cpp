// The network going away: emotes must come back afterwards. Also picks picture sizes from odd lists.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include "../src/emotes.h"
#include "../src/net.h"
#include "../src/sites.h"
static int bad;
static void check(bool good, const char* what) { std::printf("%s  %s\n", good ? "ok " : "BAD", what); bad += !good; }
static void wait(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
int main() {
    netStart("assets");
    const std::string base = "https://a.b/c/list.m3u8?x=1";
    auto some = sizes("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1,RESOLUTION=640x360\nlow\n#EXT-X-STREAM-INF:BANDWIDTH=1\nsound\n#EXT-X-STREAM-INF:BANDWIDTH=1,RESOLUTION=1280x720\nhigh\n", base);
    check(some.size() == 2 && some[0].height == 720 && some[1].height == 360 && some[1].url == "https://a.b/c/low", "sound without a picture is never chosen");
    auto one = sizes("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1\nonly\n", base);
    check(one.size() == 1 && one[0].url == "https://a.b/c/only", "a list with one unnamed size still plays");

    Emotes emotes;
    emotes.start();
    for (int i = 0; i < 150 && emotes.version() < 2; i++) wait(100);
    const Emote* e = emotes.find("OMEGALUL");
    check(e, "the list arrived");
    if (!e) return 1;
    setenv("https_proxy", "http://127.0.0.1:9", 1);
    emotes.picture(e);
    wait(1500);
    check(emotes.find("OMEGALUL") && !emotes.picture(e), "an emote isn't given up on while the network is away");
    unsetenv("https_proxy");
    bool here = false;
    for (int i = 0; i < 150 && !here; i++) { wait(100); here = emotes.picture(e) != nullptr; }
    check(here, "it arrives once the network is back");
    auto began = std::chrono::steady_clock::now();
    auto all = emotes.with("");
    all.resize(std::min<size_t>(all.size(), 90));
    for (auto* one : all) emotes.picture(one, true);
    size_t got = 0;
    for (int i = 0; i < 600 && got < all.size(); i++) { wait(50); got = 0; for (auto* one : all) got += emotes.picture(one, true) != nullptr; }
    std::printf("%zu of %zu pictures in %.1f s\n", got, all.size(), std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
    emotes.stop();
    std::printf(bad ? "%d BAD\n" : "All good\n", bad);
    return bad != 0;
}
