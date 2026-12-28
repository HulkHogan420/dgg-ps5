// A phone choosing what plays, Destiny going live, and messages lost with the connection. All made up.
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <chrono>
#include <cstdio>
#include <thread>
#include "../src/chat.h"
#include "../src/net.h"
#include "../src/phone.h"
#include "../src/player.h"
#include "../src/streams.h"
static int bad;
static void check(bool good, const char* what) { std::printf("%s  %s\n", good ? "ok " : "BAD", what); bad += !good; }
static std::string post(const std::string& path, const std::string& form, bool ours = true) { return "POST " + path + " HTTP/1.1\r\nHost: x\r\n" + (ours ? "X-DGG: 1\r\n" : "") + "\r\n" + form; }
static bool has(const std::string& s, const std::string& w) { return s.find(w) != std::string::npos; }
static bool opens() {
    int file = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_port = htons(8420);
    at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const bool good = connect(file, reinterpret_cast<sockaddr*>(&at), sizeof at) == 0;
    close(file);
    return good;
}
int main() {
    netStart("assets");
    Phone phone;
    std::string kept, played, key;
    phone.onPaired = [&](const std::string& s) { kept = s; };
    phone.onPlay = [&](const std::string& site, const std::string& name) { played = site + "/" + name; return std::string(name == "no" ? "Can't" : ""); };
    phone.onKey = [&](const std::string& k) { key = k; return std::string(); };
    check(has(phone.answer(post("/remote/pair", "code=")), "403") && has(phone.answer(post("/remote/play", "secret=&site=kick&name=x")), "401") && played.empty(), "with nobody connected, an empty secret opens nothing");
    phone.panel(Phone::Login);
    check(has(phone.answer(post("/remote/pair", "code=" + phone.view().code)), "403") && kept.empty(), "the code for logging in connects no phone");
    phone.panel(Phone::Remote);
    std::string code = phone.view().code;
    check(has(phone.answer(post("/pair", "code=" + code)), "403"), "and the code for a phone doesn't open the login page");
    check(has(phone.answer("GET / HTTP/1.1\r\n\r\n"), "401"), "which isn't there either");
    check(has(phone.answer(post("/remote/pair", "code=" + code, false)), "Not here"), "other websites can't connect");
    check(has(phone.answer(post("/remote/pair", "code=" + std::string(code == "000000" ? "000001" : "000000"))), "not the code"), "a wrong code is refused");
    check(has(phone.answer(post("/remote/pair", "code=" + code)), kept) && kept.size() == 32 && phone.view().joined, "the right one connects");
    for (int i = 0; i < 5; i++) phone.answer(post("/remote/pair", "code=x"));
    check(phone.view().code != code, "five wrong tries change the code");
    const std::string first = kept;
    phone.answer(post("/remote/pair", "code=" + phone.view().code));
    check(kept == first, "a second phone doesn't push out the first");
    phone.panel(Phone::Closed);
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    check(opens(), "a connected phone can still reach it");
    check(has(phone.answer(post("/remote/play", "secret=" + kept + "&site=twitch&name=a_b")), "200") && played == "twitch/a_b", "and choose what plays");
    check(has(phone.answer(post("/remote/play", "secret=" + kept + "&site=kick&name=no")), "409"), "it hears what went wrong");
    played.clear();
    std::string off = kept; off[31] = off[31] == 'a' ? 'b' : 'a';
    for (const std::string& s : {off, kept.substr(1), kept + "a", std::string()}) phone.answer(post("/remote/play", "secret=" + s + "&site=kick&name=x"));
    phone.answer(post("/remote/play", "secret=" + kept + "&site=kick&name=x", false));
    check(played.empty(), "nobody else can");
    phone.answer("POST /key HTTP/1.1\r\nX-DGG: 1\r\nCookie: dgg_tv=" + kept + "\r\n\r\nkey=abc");
    check(key.empty() && has(phone.answer("GET / HTTP/1.1\r\n\r\n"), "401"), "its secret is no good for the login");
    phone.remember("");
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    check(!opens() && has(phone.answer(post("/remote/play", "secret=" + kept + "&site=kick&name=x")), "401"), "once forgotten, the door is closed");
    phone.remember(kept);
    check(opens() && has(phone.answer(post("/remote/play", "secret=" + kept + "&site=kick&name=x")), "200"), "after a restart it is remembered");
    phone.stop();

    Player player;
    auto live = [](bool on) { return std::string(R"({"type":"dggApi:streamInfo","data":{"streams":{"kick":{"live":)") + (on ? "true" : "false") + R"(,"status_text":"t"}}}})"; };
    { Streams s(player); s.embeds(live(true)); s.embeds(live(true)); check(s.arrivals() == 0, "already live when the app opens is no news"); s.embeds(live(false)); s.embeds(live(true)); check(s.arrivals() == 0, "nor is a short break"); }
    { Streams s(player); s.embeds(live(false)); check(s.arrivals() == 0, "offline"); s.embeds(live(true)); check(s.arrivals() == 1, "going live is"); s.embeds(live(true)); check(s.arrivals() == 1, "but only once"); }

    auto fresh = [](Chat& c) { c.line(R"(NAMES {"users":[{"nick":"4um"}]})"); c.line(R"(ME {"nick":"4um"})"); };
    Chat::View v;
    { Chat c; fresh(c); c.write("hello"); c.take(); c.lost(); unsigned n = 0; c.changed(n, v); check(has(v.trouble, "may not") && v.said == "hello" && v.troubles == 1, "a message lost on its way is given back"); c.lost(); n = 0; c.changed(n, v); check(v.troubles == 1, "once"); }
    { Chat c; fresh(c); c.write("hello"); c.lost(); unsigned n = 0; c.changed(n, v); check(has(v.trouble, "wasn't sent") && c.take().empty(), "one that never left isn't sent later"); }
    { Chat c; fresh(c); c.write("hello"); c.take(); c.line(R"(MSG {"nick":"4um","data":"hello","timestamp":5})"); c.lost(); unsigned n = 0; c.changed(n, v); check(v.troubles == 0, "one that arrived is fine"); }
    std::printf(bad ? "%d BAD\n" : "all good\n", bad);
    return bad;
}
