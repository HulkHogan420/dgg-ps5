// The phone page's lock, form reading, and what chat says to nobody and to a made-up key.
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cstdio>
#include <chrono>
#include <thread>
#include "../src/chat.h"
#include "../src/net.h"
#include "../src/phone.h"
static int bad;
static void check(bool good, const char* what) { std::printf("%s  %s\n", good ? "ok " : "BAD", what); bad += !good; }
static std::string post(const std::string& path, const std::string& form, const std::string& cookie = "", bool ours = true) {
    return "POST " + path + " HTTP/1.1\r\nHost: x\r\n" + (ours ? "X-DGG: 1\r\n" : "") + (cookie.empty() ? "" : "Cookie: a=b; dgg_tv=" + cookie + "\r\n") + "\r\n" + form;
}
static std::string get(const std::string& path, const std::string& cookie = "") { return "GET " + path + " HTTP/1.1\r\nHost: x\r\n" + (cookie.empty() ? "" : "Cookie: dgg_tv=" + cookie + "\r\n") + "\r\n"; }
static bool has(const std::string& s, const char* w) { return s.find(w) != std::string::npos; }
int main() {
    netStart("assets");
    Phone phone;
    std::string key, how = "out";
    phone.onKey = [&](const std::string& k) { key = k; return k == "bad" ? "No good" : std::string(); };
    phone.onState = [&] { return how; };
    auto cookieOf = [](const std::string& answer) { size_t at = answer.find("dgg_tv="); return at == std::string::npos ? std::string() : answer.substr(at + 7, answer.find(';', at) - at - 7); };
    check(has(phone.answer(post("/pair", "code=")), "403"), "closed panel: an empty code opens nothing");
    phone.panel(Phone::Login);
    std::string code = phone.view().code;
    check(code.size() == 6 && !phone.view().address.empty(), "has an address and a 6 digit code");
    std::string wrong = code == "000000" ? "000001" : "000000";
    check(has(phone.answer(get("/")), "200 OK") && !has(phone.answer(get("/")) + phone.answer(get("/app.js")), code.c_str()), "the page opens and doesn't give the code away");
    check(has(phone.answer(get("/state")), "401") && has(phone.answer(get("/state", std::string(32, 'a'))), "401"), "strangers learn nothing");
    phone.answer(post("/key", "key=abc")); phone.answer(post("/key", "key=abc", std::string(32, 'a')));
    check(key.empty(), "strangers can't log in");
    check(has(phone.answer(post("/pair", "code=" + wrong)), "not the code"), "wrong code is refused");
    check(has(phone.answer(post("/pair", "code=" + code, "", false)), "Not here"), "other websites can't send forms");
    std::string page = phone.answer(post("/pair", "code=" + code)), cookie = cookieOf(page);
    check(has(page, "HttpOnly; SameSite=Strict") && cookie.size() == 32 && phone.view().joined, "right code lets the device in");
    phone.answer(post("/key", "key=+abc123%0A", cookie));
    check(key == "abc123", "key comes through, tidied");
    check(has(phone.answer(post("/key", "key=bad", cookie)), "No good") && has(phone.answer(post("/key", "key=+", cookie)), "nothing written"), "says what is wrong with a key");
    how = "in";
    check(has(phone.answer(get("/state", cookie)), "\r\n\r\nin"), "it hears how the login went");
    key.clear(); phone.answer(post("/key", "key=abc", cookie, false));
    check(key.empty(), "other websites can't log in even from that device");
    for (const char* old : {"/login", "/chat", "/emotes", "/people"}) check(has(phone.answer(get(old, cookie)), "404"), "nothing at other addresses");
    check(has(phone.answer(post("/say", "text=hi", cookie)), "404"), "nothing can be written in chat from there");
    for (int i = 0; i < 5; i++) page = phone.answer(post("/pair", "code=" + wrong));
    check(phone.view().code != code && has(page, "new code"), "five wrong tries change the code");
    for (const char* odd : {"POST / HTTP/1.1", "POST\r\n\r\n%", "", "\r\n\r\n", " \r\n\r\n", "GET /state?\r\n\r\n", "GET /state HTTP/1.1\r\nCookie:\r\n\r\n", "GET /state HTTP/1.1\r\ncookie: dgg_tv=\r\n\r\n", "POST /pair HTTP/1.1\r\nX-DGG: 1\r\n\r\ncode=%&key=%zz&&=&"}) phone.answer(odd);
    check(true, "odd requests don't crash it");
    // For real, over the network.
    auto opens = [&] { int file = socket(AF_INET, SOCK_STREAM, 0); sockaddr_in at{}; at.sin_family = AF_INET; at.sin_port = htons(8420); at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bool good = connect(file, reinterpret_cast<sockaddr*>(&at), sizeof at) == 0; close(file); return good; };
    check(opens(), "the page is there while the panel is open");
    phone.panel(Phone::Closed);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    check(!opens() && phone.view().code.empty() && has(phone.answer(get("/state", cookie)), "401"), "closing the panel closes the page and forgets the device");
    phone.panel(Phone::Login); phone.panel(Phone::Closed); phone.panel(Phone::Login);
    check(opens() && has(phone.answer(get("/state", cookie)), "401"), "it opens again, for new devices only");
    phone.stop();
    check(!Chat::plausible("abc") && !Chat::plausible("aaaaaaaaaaaaaaaaaaaa\r\nX: y") && Chat::plausible(std::string(64, 'a')), "only letters and digits count as a key");

    Chat chat;
    unsigned version = 0;
    Chat::View view;
    auto wait = [&](auto until) { for (int i = 0; i < 120; i++) { chat.changed(version, view); if (until()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(100)); } return false; };
    chat.start();
    check(wait([&] { return view.connected; }) && view.me.empty() && view.login == Chat::View::Out, "real chat, nobody logged in");
    check(!chat.say("must not be sent"), "nothing can be sent when logged out");
    chat.login(std::string(64, 'a'));
    check(wait([&] { return view.login == Chat::View::Refused; }), "real chat turns down a made-up key");
    check(wait([&] { return view.connected; }) && view.me.empty(), "and reading carries on");
    chat.line("ME {\"nick\":\"tester\"}");
    chat.line("ERR {\"description\":\"throttled\"}");
    chat.changed(version, view);
    check(view.trouble.find("Slow down") == 0, "explains why a message was refused");
    chat.stop();
    std::printf("%s\n", bad ? "FAILED" : "all good");
    return bad;
}
