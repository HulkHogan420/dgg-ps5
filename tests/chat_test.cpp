// Feeds made-up chat lines, good and broken, to the chat code.
#include <cstdio>
#include "../src/chat.h"
#include "../src/json.h"
static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
int main() {
    Chat chat; Chat::View v; unsigned n = 0;
    auto see = [&] { n = 0; chat.changed(n, v); return v; };
    chat.line(R"(NAMES {"users":[{"nick":"Ann"},{"nick":"Bob"}]})");
    check(see().people == 2 && v.connected, "people counted");
    chat.line(R"(JOIN {"nick":"Cy"})"); chat.line(R"(QUIT {"nick":"ann"})");
    check(see().people == 2, "join and leave");
    chat.line(R"(MSG {"nick":"Ann","data":"hi \ud83d\ude00 \u00e9","timestamp":1,"features":["moderator"]})");
    check(see().messages.back()->text == "hi \xF0\x9F\x98\x80 \xC3\xA9" && v.messages.back()->moderator, "text, emoji, moderator");
    chat.line(R"(MSG {"nick":"Ann","data":"hi \ud83d\ude00 \u00e9","timestamp":1})");
    check(see().messages.size() == 1, "repeated history ignored");
    for (int i = 2; i < 5; i++) chat.line("MSG {\"nick\":\"u" + std::to_string(i) + "\",\"data\":\"OMEGALUL\",\"timestamp\":" + std::to_string(i) + "}");
    check(see().messages.size() == 2 && v.messages.back()->combo == 3, "combo");
    chat.line(R"(MSG {"nick":"Bob","data":">green","timestamp":9,"subscription":{"tier":1}})");
    check(see().messages.back()->green && v.messages.back()->subscriber, "green text");
    chat.line(R"(MUTE {"nick":"Bot","data":"bob","duration":600,"timestamp":10})");
    see();
    check(v.messages[2]->text == "<message removed>" && v.messages.back()->text == "bob was muted for 10 minutes by Bot.", "mute hides messages");
    chat.line(R"(DONATION {"user":{"nick":"Ann"},"amount":500,"data":"yo","timestamp":11})");
    check(see().messages.back()->text == "Ann donated $5.00: yo", "donation");
    chat.line(R"(PIN {"nick":"Ann","data":"read this"})"); check(see().pinned != nullptr, "pin");
    chat.line(R"(PIN {"data":""})"); check(see().pinned == nullptr, "unpin");
    size_t before = see().messages.size();
    for (const char* junk : {"", " ", "MSG", "MSG ", "MSG {", "MSG [1,2", "MSG {\"data\":", "HISTORY [\"MSG\",\"\",3,null]", "HISTORY {", "NAMES null", "MSG \"\\u12\"", "MSG nul", "WHAT {}", "PIN x", "\xff\xfe\x00"}) chat.line(junk);
    chat.line("MSG " + std::string(100000, '['));
    chat.line("HISTORY [\"HISTORY [\\\"x\\\"]\"]");
    check(see().messages.size() == before, "broken lines ignored");
    for (int i = 0; i < 2000; i++) chat.line("MSG {\"nick\":\"a\",\"data\":\"m " + std::to_string(i) + "\",\"timestamp\":" + std::to_string(100 + i) + "}");
    check(see().messages.size() == 300, "keeps the newest 300");
    std::printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad;
}
