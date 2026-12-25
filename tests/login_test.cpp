// The phone page's lock, form reading, and what chat says to nobody and to a made-up key.
#include <cstdio>
#include <chrono>
#include <thread>
#include "../src/chat.h"
#include "../src/json.h"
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
    std::string key, said, kept = "unset";
    phone.onKey = [&](const std::string& k) { key = k; return std::string(); };
    phone.onSay = [&](const std::string& t) { said = t; return std::string(); };
    phone.onChat = [&](const std::string&, unsigned after) { return "CHAT" + std::to_string(after); };
    phone.onEmotes = [&] { return std::string("EMOTES"); };
    phone.onPeople = [&] { return std::string("PEOPLE"); };
    phone.onSecret = [&](const std::string& s) { kept = s; };
    phone.start("");
    check(has(phone.answer(post("/pair", "code=")), "403") && kept == "unset", "closed panel: an empty code opens nothing");
    phone.panel(true);
    std::string code = phone.view().code;
    check(code.size() == 6 && !phone.view().address.empty(), "has an address and a 6 digit code");
    std::string wrong = code == "000000" ? "000001" : "000000";
    check(has(phone.answer(get("/")), "200 OK") && !has(phone.answer(get("/")) + phone.answer(get("/app.js")), code.c_str()), "the page opens and doesn't give the code away");
    for (const char* p : {"/chat?after=0", "/emotes", "/people"}) check(has(phone.answer(get(p)), "401") && has(phone.answer(get(p, std::string(32, 'a'))), "401"), "strangers can't read");
    phone.answer(post("/say", "text=hi")); phone.answer(post("/key", "key=abc")); phone.answer(post("/say", "text=hi", std::string(32, 'a')));
    check(said.empty() && key.empty(), "strangers can't write or log in");
    check(has(phone.answer(post("/pair", "code=" + wrong)), "not the code") && kept == "unset", "wrong code is refused");
    check(has(phone.answer(post("/pair", "code=" + code, "", false)), "Not here"), "other websites can't send forms");
    std::string page = phone.answer(post("/pair", "code=" + code));
    check(has(page, "HttpOnly; SameSite=Strict") && kept.size() == 32 && has(page, kept.c_str()) && phone.view().joined, "right code lets the device in");
    std::string cookie = kept;
    check(has(phone.answer(get("/chat?after=17&run=5", cookie)), "CHAT17") && has(phone.answer(get("/emotes", cookie)), "EMOTES") && has(phone.answer(get("/people", cookie)), "PEOPLE"), "it reads chat from where it was");
    phone.answer(post("/say", "text=caf%C3%A9+%26+%22x%22+100%25+", cookie));
    check(said == "caf\xC3\xA9 & \"x\" 100%", "message comes through exactly");
    phone.answer(post("/key", "key=+abc123%0A", cookie));
    check(key == "abc123", "key comes through, tidied");
    said.clear(); phone.answer(post("/say", "text=hi", cookie, false));
    check(said.empty(), "other websites can't write even from that device");
    check(has(phone.answer(get("/login", cookie)), "404"), "nothing at other addresses");
    for (int i = 0; i < 5; i++) page = phone.answer(post("/pair", "code=" + wrong));
    check(phone.view().code != code && has(page, "new code"), "five wrong tries change the code");
    for (const char* odd : {"POST / HTTP/1.1", "POST\r\n\r\n%", "", "\r\n\r\n", " \r\n\r\n", "GET /chat?\r\n\r\n", "GET /chat HTTP/1.1\r\nCookie:\r\n\r\n", "GET /chat HTTP/1.1\r\ncookie: dgg_tv=\r\n\r\n", "POST /pair HTTP/1.1\r\nX-DGG: 1\r\n\r\ncode=%&key=%zz&&=&"}) phone.answer(odd);
    check(true, "odd requests don't crash it");
    phone.panel(false);
    check(phone.view().code.empty() && has(phone.answer(get("/chat", cookie)), "CHAT"), "closing the panel ends the code, not the chat");
    phone.stop(); phone.start(cookie);
    check(has(phone.answer(get("/chat", cookie)), "CHAT"), "remembered after a restart");
    phone.forget();
    check(kept.empty() && has(phone.answer(get("/chat", cookie)), "401"), "logging out forgets every device");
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
    // What the page is given.
    Chat c;
    auto say = [&](const char* nick, const char* text, int t) { c.line(std::string("MSG {\"nick\":\"") + nick + "\",\"data\":\"" + text + "\",\"timestamp\":" + std::to_string(t) + ",\"features\":[\"flair1\"]}"); };
    say("Ann", "hello \\\"there\\\" <b>", 1); say("Bob", "LUL", 2);
    Json one = Json::parse(c.since("", 0));
    std::string run = one["run"].str();
    check(one["messages"].list.size() == 2 && one["messages"].list[0]["t"].str() == "hello \"there\" <b>" && one["messages"].list[0]["f"].list[0].str() == "flair1", "page gets messages exactly");
    unsigned rev = unsigned(one["rev"].num());
    check(Json::parse(c.since(run, rev))["messages"].list.empty(), "nothing twice");
    say("Cy", "LUL", 3);
    Json two = Json::parse(c.since(run, rev));
    check(two["messages"].list.size() == 1 && two["messages"].list[0]["c"].num() == 2 && two["messages"].list[0]["id"].num() == one["messages"].list[1]["id"].num(), "a combo changes the same line");
    rev = unsigned(two["rev"].num());
    c.line("MUTE {\"nick\":\"Bot\",\"data\":\"ann\",\"duration\":600,\"timestamp\":4}");
    Json three = Json::parse(c.since(run, rev));
    check(three["messages"].list.size() == 2 && three["messages"].list[0]["t"].str() == "<message removed>", "a removed message is removed on the page");
    check(Json::parse(c.since("other", rev))["messages"].list.size() == 3, "after a restart the page gets everything");
    std::printf("%s\n", bad ? "FAILED" : "all good");
    return bad;
}
