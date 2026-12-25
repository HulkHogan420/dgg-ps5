// The phone page's lock, form reading, and what chat says to nobody and to a made-up key.
#include <cstdio>
#include <chrono>
#include <thread>
#include "../src/chat.h"
#include "../src/net.h"
#include "../src/phone.h"
static int bad;
static void check(bool good, const char* what) { std::printf("%s  %s\n", good ? "ok " : "BAD", what); bad += !good; }
static std::string post(const std::string& form) { return "POST / HTTP/1.1\r\nHost: x\r\n\r\n" + form; }
int main() {
    netStart("assets");
    Phone phone;
    std::string key, said;
    phone.onKey = [&](const std::string& k) { key = k; return std::string("KEYNOTE"); };
    phone.onSay = [&](const std::string& t) { said = t; return std::string("SAYNOTE"); };
    check(phone.answer(post("code=&key=abc")).find("KEYNOTE") == std::string::npos && key.empty(), "closed panel: an empty code opens nothing");
    phone.open();
    std::string code = phone.view().code;
    check(code.size() == 6 && !phone.view().address.empty(), "has an address and a 6 digit code");
    std::string wrong = code == "000000" ? "000001" : "000000";
    std::string page = phone.answer("GET / HTTP/1.1\r\n\r\n");
    check(page.find("200 OK") != std::string::npos && page.find(code) == std::string::npos, "front page doesn't give the code away");
    check(phone.answer("GET /login HTTP/1.1\r\n\r\n").find("404") != std::string::npos, "nothing at other addresses");
    page = phone.answer(post("code=" + wrong + "&key=abc&text=hi"));
    check(key.empty() && said.empty() && page.find("not the code") != std::string::npos, "wrong code does nothing");
    phone.answer(post("code=" + code + "&key=+abc123%0A"));
    check(key == "abc123", "right code passes the key, tidied");
    phone.answer(post("code=" + code + "&text=caf%C3%A9+%26+%22x%22+100%25"));
    check(said == "caf\xC3\xA9 & \"x\" 100%", "message comes through exactly");
    for (int i = 0; i < 5; i++) page = phone.answer(post("code=" + wrong));
    check(phone.view().code != code && page.find("new code") != std::string::npos, "five wrong tries change the code");
    for (const char* odd : {"POST / HTTP/1.1", "POST / \r\n\r\n%", "", "\r\n\r\n", "POST / HTTP/1.1\r\n\r\ncode=%&key=%zz&&=&"}) phone.answer(odd);
    check(true, "odd requests don't crash it");
    phone.close();
    check(!phone.isOpen() && phone.view().code.empty(), "closing clears the code");
    phone.open(); phone.close(); phone.open();
    check(!phone.view().address.empty(), "opens again");
    phone.close();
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
