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
    {
        Chat c; Chat::View w; unsigned k = 0;
        c.isEmote = [](const std::string& word) { return word == "OMEGALUL"; };
        auto count = [&] { k = 0; c.changed(k, w); return w.messages.size(); };
        c.line(R"(MSG {"nick":"a","data":"yes","timestamp":1})"); c.line(R"(MSG {"nick":"b","data":"yes","timestamp":2})");
        check(count() == 2, "the same ordinary word by two people stays two messages");
        c.line(R"(MSG {"nick":"a","data":"OMEGALUL","timestamp":3})"); c.line(R"(MSG {"nick":"b","data":"/me OMEGALUL","timestamp":4})");
        check(count() == 4, "an action isn't counted with the emote before it");
        c.line(R"(MSG {"nick":"a","data":"OMEGALUL","timestamp":5})"); c.line(R"(MSG {"nick":"b","data":"OMEGALUL","timestamp":6})");
        check(count() == 5 && w.messages.back()->combo == 2, "emotes are still counted");
        for (const char* when : {"2026-06-30T23:59:50|2026-07-01T00:00:20", "2026-02-28T23:59:50|2026-03-01T00:00:20", "2026-12-31T23:59:50|2027-01-01T00:00:20"}) {
            std::string both = when;
            c.line("POLLSTART {\"question\":\"q\",\"options\":[\"a\",\"b\"],\"time\":60000,\"start\":\"" + both.substr(0, 19) + "\",\"now\":\"" + both.substr(20) + "\"}");
            count();
            long long left = w.poll ? w.poll->ends - Chat::clockNow() : -1;
            check(left > 29000 && left <= 30000, "a poll over the end of a month has the right time left");
        }
    }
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
    {
        Chat c;
        c.line(R"(NAMES {"users":[{"nick":"Bob"},{"nick":"Cy"},{"nick":"BobCat"},{"nick":""},{}]})");
        c.line(R"(JOIN {"nick":"Ann"})"); c.line(R"(QUIT {"nick":"ann"})");
        using Names = std::vector<std::string>;
        check(c.names("bO", 4) == Names{"Bob", "BobCat"} && c.names("Bob", 4) == Names{"BobCat"}, "names keep their capitals, a finished one isn't offered");
        check(c.names("", 9).size() == 3 && c.names("ann", 4).empty() && c.names("b", 1).size() == 1 && c.names("zz", 4).empty(), "only people still in chat");
        c.line(R"(MSG {"nick":"BobCat","data":"hi","timestamp":1})"); c.line(R"(MSG {"nick":"Ann","data":"bye","timestamp":2})");
        check(c.names("bo", 4) == Names{"BobCat", "Bob"} && c.names("", 9) == Names{"BobCat", "Bob", "Cy"}, "whoever spoke last comes first");
        c.line(R"(ME {"nick":"Bob"})");
        check(c.names("bo", 4) == Names{"BobCat"}, "you aren't offered yourself");
        check(Chat::mentions("hey @4UM, look", "4um") && Chat::mentions("4um", "4um") && Chat::mentions("x4um 4um's", "4um"), "finds your name");
        check(!Chat::mentions("14um 4umic 4um_", "4um") && !Chat::mentions("anything", "") && !Chat::mentions("", "4um"), "longer names aren't yours");
    }
    {
        Chat c; Chat::View w; unsigned k = 0;
        c.isEmote = [](const std::string& word) { return word == "OMEGALUL"; };
        auto look = [&] { k = 0; c.changed(k, w); return w.messages; };
        int when = 0;
        auto mute = [&](const char* who, int seconds) { c.line(std::string(R"(MUTE {"nick":"Bot","data":")") + who + R"(","duration":)" + std::to_string(seconds) + R"(,"timestamp":)" + std::to_string(++when) + "}"); return look().back()->text; };
        for (const char* who : {"a", "b", "c"}) c.line(std::string(R"(MSG {"nick":")") + who + R"(","data":"OMEGALUL","timestamp":)" + std::to_string(++when) + "}");
        mute("c", 600);
        check(w.messages[0]->text == "OMEGALUL" && w.messages[0]->combo == 3, "muting one person leaves an emote by several alone");
        c.line(R"(MSG {"nick":"d","data":"OMEGALUL","timestamp":50})"); mute("d", 601);
        check(w.messages[2]->text == "<message removed>", "but their own emote is removed");
        check(mute("x", 3600) == "x was muted for 1 hour by Bot." && mute("x", 7200) == "x was muted for 2 hours by Bot." && mute("x", 86400) == "x was muted for 1 day by Bot." && mute("x", 60) == "x was muted for 1 minute by Bot." && mute("x", 1) == "x was muted for 1 second by Bot.", "one hour, but two hours");
        auto gift = [&](int many) { c.line(R"(MASSGIFT {"user":{"nick":"G"},"quantity":)" + std::to_string(many) + R"(,"timestamp":)" + std::to_string(100 + many) + "}"); return look().back()->text; };
        check(gift(1) == "G gifted 1 sub to the community" && gift(5) == "G gifted 5 subs to the community", "one sub, but five subs");
        c.line(R"(ME {"nick":"tester"})"); c.line(R"(MSG {"nick":"a","data":"hi tester","timestamp":200})");
        look(); check(w.mentioned == 1 && w.mentions.size() == 1, "a message with our name is counted");
        c.login(""); look(); check(w.mentioned == 0 && w.mentions.empty(), "and the count goes with the login");
    }
    std::printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad;
}
