// Whispers, votes and mentions, with a made-up chat. Above all: a whisper must never become a public message.
#include <cstdio>
#include "../src/chat.h"
#include "../src/net.h"
#include "../src/player.h"
#include "../src/streams.h"
#include "../src/thumbs.h"
static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
int main() {
    Chat c;
    Chat::View v;
    std::vector<Talk> talks;
    unsigned n = 0, t = 0;
    auto see = [&] { n = 0; c.changed(n, v); t = 0; c.talks(t, talks); };
    using Out = std::vector<std::string>;
    check(!c.whisper("Bob", "hi").empty() && !c.write("hi").empty() && c.take().empty(), "nothing goes out before logging in");
    c.line(R"(HISTORY ["MSG {\"nick\":\"Al\",\"data\":\"old hi 4um\",\"timestamp\":1}","PRIVMSG {\"nick\":\"Al\",\"data\":\"x\",\"timestamp\":1}","POLLSTART {\"question\":\"old\",\"options\":[\"a\"],\"time\":1000}"])");
    c.line(R"(NAMES {"users":[{"nick":"4um"},{"nick":"Bob"}]})");
    c.line(R"(ME {"nick":"4um"})");
    see();
    check(v.mentions.size() == 1 && v.mentioned == 0 && talks.empty() && !v.poll, "history gives old mentions, but no alerts, whispers or polls");

    // What is written goes where it was meant to.
    check(c.write("hello") == "" && c.take() == Out{R"(MSG {"data":"hello"})"}, "a message goes to chat");
    for (const char* w : {"/w Bob the secret", "/W @Bob the secret", "/whisper  Bob  the secret", "/msg Bob the secret", "/tell Bob the secret", " /w Bob the secret", "   /W Bob the secret", "\t/msg Bob the secret"})
        check(c.write(w) == "" && c.take() == Out{R"(PRIVMSG {"nick":"Bob","data":"the secret"})"}, w);
    for (const char* w : {"/r the secret", "/w", "/w ", "/w Bob", "/w Bob ", "/reply the secret", "/wBob the secret", "/w B\"ob secret", "/w 4UM me", "/ignore", "/ignore ", "/ignore Bob now", "/ignore 4um", "/ignore B\"ob", "/unignore Bob", " /r the secret", " /w Bob", " /ignore 4um", " "})
        check(c.write(w) != "" && c.take().empty(), w);
    check(c.write("/me waves") == "" && c.take() == Out{R"(MSG {"data":"/me waves"})"}, "/me still works");
    c.write("a \"quoted\" \\ thing"); check(c.take() == Out{R"(MSG {"data":"a \"quoted\" \\ thing"})"}, "quotation marks can't change what is sent");

    // Whispers and what comes back.
    for (int i = 0; i < 5; i++) c.line("PRIVMSGSENT {\"data\":\"\"}");
    c.whisper("Bob", "one"); c.take();
    see(); check(talks[0].lines.back().state == Whisper::Sending, "on its way");
    c.line(R"(ERR {"description":"notfound"})");
    see(); check(talks[0].lines.back().state == Whisper::Failed && v.failedTo == "Bob" && v.failedText == "one" && v.said.empty() && !v.trouble.empty(), "a refused whisper is given back to its own place only");
    c.write("public"); c.take(); c.line(R"(ERR {"description":"throttled"})");
    see(); check(v.failedTo.empty() && v.said == "public", "a refused message is given back to chat");
    c.line(R"(PRIVMSG {"nick":"Zed","data":"psst 4um","messageid":"5","timestamp":99})"); c.line(R"(PRIVMSG {"nick":"zed","data":"again","messageid":"6","timestamp":100})");
    see(); check(talks[0].nick == "Zed" && talks[0].lines.size() == 2 && talks[0].unread == 2, "whispers are kept by person");
    bool shown = false; for (const auto& m : v.messages) shown |= m->text.find("psst") != std::string::npos;
    check(!shown && v.mentions.size() == 1, "whispers never show up in chat or the mentions");
    c.read("ZED"); see(); check(talks[0].unread == 0, "read");

    // Mentions.
    c.line(R"(MSG {"nick":"Bob","data":"yo @4UM","timestamp":200})"); c.line(R"(MSG {"nick":"4um","data":"4um is me","timestamp":201})");
    see(); check(v.mentions.size() == 2 && v.mentioned == 1, "others saying our name count, we don't");
    c.line(R"(MUTE {"nick":"Bot","data":"bob","duration":60,"timestamp":202})");
    see(); check(v.mentions.back()->text == "<message removed>", "a removed message is removed there too");

    c.filter(true, false); see(); { const unsigned before = v.mentioned; const size_t shown = v.mentions.size();
    c.line(R"(MSG {"nick":"Bob","data":"4um look nsfw","timestamp":203})"); see();
    check(v.mentioned == before && v.mentions.size() == shown, "a hidden mention isn't counted"); }
    c.filter(false, false);

    // Ignoring.
    {
        Chat c;
        Chat::View v;
        std::vector<Talk> talks;
        std::vector<std::string> names;
        unsigned n = 0, t = 0, g = 0;
        auto see = [&] { n = 0; c.changed(n, v); t = 0; c.talks(t, talks); };
        auto has = [&](const char* words) { see(); for (const auto& m : v.messages) if (m->text.find(words) != std::string::npos) return true; return false; };
        c.line(R"(NAMES {"users":[{"nick":"4um"},{"nick":"Bob"},{"nick":"Al"}]})"); c.line(R"(ME {"nick":"4um"})");
        c.line(R"(MSG {"nick":"Bob","data":"old words 4um","timestamp":1})"); c.line(R"(PRIVMSG {"nick":"Bob","data":"old whisper","timestamp":2})");
        c.line(R"(MSG {"nick":"Al","data":"LUL","timestamp":3})"); c.line(R"(MSG {"nick":"Bob","data":"LUL","timestamp":4})");
        check(has("old words") && v.mentions.size() == 1 && talks.size() == 1, "before ignoring all is there");
        check(c.write("/ignore @bOB") == "" && c.take().empty() && has("You're ignoring bOB"), "/ignore isn't sent to chat, but says what it did");
        check(!has("old words") && v.mentions.empty() && talks.empty() && has("LUL"), "their messages, mentions and whispers go, but not a line shared with others");
        unsigned before = v.mentioned; int people = v.people;
        c.line(R"(MSG {"nick":"BOB","data":"new words 4um","timestamp":5})"); c.line(R"(MSG {"nick":"Bob","data":"LUL","timestamp":6})"); c.line(R"(PRIVMSG {"nick":"Bob","data":"new whisper","timestamp":7})");
        c.line(R"(DONATION {"user":{"nick":"Bob"},"amount":500,"data":"paid words","timestamp":8})"); c.line(R"(MSG {"nick":"Al","data":"hi there","timestamp":9})");
        check(!has("new words") && !has("paid words") && has("hi there") && v.mentioned == before && talks.empty() && v.people == people, "nothing new from them, and no alerts");
        check(c.names("bo", 4).empty() && c.whisper("Bob", "x") != "" && c.take().empty(), "they aren't offered, or whispered to by mistake");
        check(c.ignoring(g, names) && names == Out{"bOB"} && !c.ignoring(g, names), "the list is given once");
        check(c.ignore("bob", true) != "" && c.ignore("4UM", true) != "" && c.ignore("a b", true) != "", "not twice, not yourself, not nonsense");
        check(c.write("/unignore bob") == "" && has("old words") && !has("new words") && talks.size() == 1 && c.ignoring(g, names) && names.empty(), "undone, older messages are back");
    }

    // Votes.
    check(c.vote(0) != "" && c.take().empty(), "no poll, no vote");
    c.line(R"(POLLSTART {"nick":"Al","question":"Best?","options":["Cats","Dogs","Neither"],"time":60000,"start":"2026-12-25T10:00:00+0000","now":"2026-12-25T10:00:20+0000","totals":[1,2,0],"totalvotes":3,"myvote":0,"canvote":true})");
    see(); long long left = v.poll ? v.poll->ends - Chat::clockNow() : 0;
    check(v.poll && left > 38000 && left <= 40000 && v.poll->percent(1) == 67, "a poll with the right time left");
    check(c.vote(9) != "" && c.vote(1) == "" && c.take() == Out{R"(CASTVOTE {"vote":"2"})"}, "voting");
    c.line(R"(VOTECAST {"vote":"2","quantity":1})"); c.line(R"(VOTECOUNTED {"vote":"2"})"); c.line(R"(VOTECAST {"vote":"77","quantity":-5})");
    see(); check(v.poll->mine == 2 && v.poll->votes[1] == 3 && c.vote(0) != "" && c.take().empty(), "counted, and only once");
    c.line(R"(POLLSTOP {"totals":[1,3,0],"totalvotes":4})");
    see(); check(v.poll->ended && v.poll->winner() == 1 && v.messages.back()->text == "Poll ended: Best? \"Dogs\" won with 75%.", "the result");
    for (const char* junk : {"POLLSTART", "POLLSTART {}", "POLLSTART {\"options\":[]}", "POLLSTART {\"options\":[null,3],\"time\":-9,\"totals\":[\"x\"],\"now\":\"x\"}", "VOTECAST {}", "VOTECAST {\"vote\":\"-3\"}", "VOTECOUNTED null", "POLLSTOP []", "POLLSTOP {\"totals\":[1]}", "PRIVMSG {}", "PRIVMSG []", "PRIVMSGSENT"}) c.line(junk);
    check(true, "broken ones survived");

    c.whisper("Bob", "for old eyes"); c.take(); c.login("");
    see(); check(talks.empty() && v.mentions.empty() && v.failedTo.empty(), "logging out leaves no whispers behind");

    Player player;
    Streams s(player);
    s.embeds(R"({"type":"dggApi:streamInfo","data":{"streams":{"twitch":null,"kick":null}}})");
    s.embeds(R"({"type":"dggApi:embeds","data":[{"platform":"kick","id":"few","count":2,"mediaItem":{"metadata":{"displayName":"Few","live":true}}},{"platform":"twitch","id":"many","count":300,"mediaItem":{"metadata":{"displayName":"Many","title":"T","viewers":9,"live":true,"previewUrl":"https://x/y"}}},{"platform":"kick","id":"../bad","count":5},{"platform":"kick","id":"destiny","count":40}]})");
    auto list = s.list();
    check(list.size() == 3 && list[0].name == "Many" && list[0].watchers == 300 && list[0].playable() && list[0].same("twitch", "many") && !list[0].same("kick", "many") && list[1].watchers == 2 && list[2].name == "Destiny" && !list[2].live && list[2].watchers == 40, "the most watched by chat first, Destiny last while offline");
    s.embeds(R"({"type":"dggApi:streamInfo","data":{"streams":{"kick":{"live":true,"viewers":5000,"status_text":"hi"}}}})");
    check(s.list()[0].name == "Destiny" && s.list()[0].viewers == 5000, "Destiny first while live");
    s.embeds(R"({"type":"dggApi:streamInfo","data":{"streams":{"twitch":null,"youtube":{"live":true,"id":"abc","viewers":70,"status_text":"yo"},"kick":{"live":false}}}})");
    check(s.list()[0].name == "Destiny" && s.list()[0].viewers == 70 && s.list()[0].site() == "YouTube" && s.list()[0].same("kick", "destiny"), "and while live on YouTube");
    for (const char* junk : {"", "{", "{\"type\":\"dggApi:embeds\"}", "{\"type\":\"dggApi:embeds\",\"data\":[null,1,{}]}", "{\"type\":\"dggApi:streamInfo\",\"data\":7}"}) s.embeds(junk);
    netStart("assets");
    std::string file;
    int opened = 0, tried = 0;
    if (httpGet("https://i.ytimg.com/vi/tmgtITemIOY/mqdefault.jpg", file)) {
        opened = !!Thumbs::open(file);
        for (size_t cut = 0; cut < file.size(); cut += file.size() / 20 + 1) { Thumbs::open(file.substr(0, cut)); std::string odd = file; for (size_t i = cut; i < odd.size(); i += 61) odd[i] ^= char(0x5A); Thumbs::open(odd); tried += 2; }
    }
    check(opened && tried > 30 && !Thumbs::open("") && !Thumbs::open(std::string(500, 'x')), "stream pictures open, damaged ones don't crash");
    std::printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad;
}
