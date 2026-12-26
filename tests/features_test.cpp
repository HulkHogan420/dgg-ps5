// Highlights, filters, the list of people, spotlights and posts on X, with made-up chat lines.
#include <cstdio>
#include "../src/chat.h"
#include "../src/json.h"
static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
int main() {
    Chat chat; Chat::View v; unsigned n = 0;
    auto see = [&] { n = 0; chat.changed(n, v); return v; };
    chat.line(R"(ME {"nick":"Me"})");
    chat.line(R"(NAMES {"users":[{"nick":"Zed","features":[]},{"nick":"Bobby","features":["flair13"],"watching":{"platform":"kick","id":"destiny"}},{"nick":"Robo","features":["admin","bot"]},{"nick":"amy","features":["flair13","moderator"],"watching":null},{"nick":"Me","features":[]}]})");
    auto all = chat.everyone("");
    check(all.size() == 5 && all[0].nick == "amy" && all[1].nick == "Bobby" && all[2].nick == "Me" && all[3].nick == "Zed" && all[4].nick == "Robo", "people in the site's order, bots last");
    check(std::string(Chat::groupName(all[0].group)) == "Moderators" && std::string(Chat::groupName(all[4].group)) == "Bots" && std::string(Chat::groupName(99)) == "Bots", "their groups");
    check(all[1].watching == "kick/destiny" && all[0].watching.empty(), "what they watch");
    check(chat.everyone("OBB").size() == 1 && chat.everyone("nobody").empty(), "finding someone");
    chat.line(R"(USERSDELTA {"users":[{"nick":"New","features":[]}],"removed":[{"nick":"ZED"}]})");
    check(see().people == 5 && chat.everyone("new").size() == 1 && chat.everyone("zed").empty(), "people who come and go in one line");
    chat.line(R"(UPDATEUSER {"nick":"Bobby","features":["vip"],"watching":{"platform":"youtube","id":"x"}})");
    chat.line(R"(UPDATEUSER {"nick":"Stranger","features":[]})");
    check(chat.everyone("bobby")[0].watching == "youtube/x" && see().people == 5, "someone changes, without adding strangers");
    check(chat.names("bob", 4).size() == 1, "names are still offered while writing");

    chat.line(R"(MSG {"id":7,"nick":"Bobby","data":"NSFW look","timestamp":1700000000001})");
    chat.line(R"(MSG {"id":8,"nick":"amy","data":"nsfl: no","timestamp":1700000000002})");
    chat.line(R"(MSG {"id":9,"nick":"Me","data":"my nsfw","timestamp":1700000000003})");
    chat.line(R"(MSG {"id":7,"nick":"Bobby","data":"notnsfwatall","timestamp":1700000000004})");
    check(see().messages.size() == 4, "nothing hidden at first");
    chat.filter(true, false); check(see().messages.size() == 3 && v.messages[0]->nick == "amy", "NSFW hidden, but not mine or part of a word");
    chat.filter(true, true); check(see().messages.size() == 2, "NSFL hidden");
    chat.filter(false, false); check(see().messages.size() == 4, "and all back");
    check(Chat::starred("What the FUCK, shitty \xC3\xA9") == "What the ****, ****ty \xC3\xA9" && Chat::starred("fine") == "fine", "bad words starred");

    chat.line(R"(SPOTLIGHT {"key":"8ab55f48860765052f5891d4c227648f","spotlightedBy":"amy","user":{"nick":"Bobby"}})");
    check(see().messages[0]->spotlight == "amy" && v.messages[1]->spotlight.empty(), "spotlight on the right message");
    chat.line(R"(UNSPOTLIGHT {"key":"8ab55f48860765052f5891d4c227648f"})"); check(see().messages[0]->spotlight.empty(), "and off again");
    chat.line(R"(SPOTLIGHTS [{"key":"7a16400ba4e64df030dbf3700591df25","spotlightedBy":"amy"}])");
    chat.line(R"(MSG {"id":7,"nick":"Bobby","data":"/me waves","timestamp":1700000000005})");
    check(see().messages.back()->spotlight == "amy" && v.messages.back()->text == "waves", "spotlight that came before its message");
    chat.line(R"(BAN {"nick":"amy","data":"Bobby","timestamp":1700000000006})");
    check(see().messages[0]->spotlight.empty() && v.messages[0]->text == "<message removed>", "a removed message has none");
    chat.line(R"(XPOST {"handle":"TheOmniLiberal","text":"live soon","url":"https://x.com/a/status/1","timestamp":1700000000007,"uuid":"p1"})");
    chat.line(R"(XPOST {"handle":"TheOmniLiberal","text":"live soon","url":"https://x.com/a/status/1","timestamp":1700000000007,"uuid":"p1"})");
    check(see().messages.back()->kind == Message::Special && v.messages.back()->text == "@TheOmniLiberal posted on X: live soon https://x.com/a/status/1" && v.messages[v.messages.size() - 2]->kind == Message::Notice, "post on X, once");
    for (const char* odd : {"SPOTLIGHT null", "SPOTLIGHT []", "SPOTLIGHTS {}", "SPOTLIGHTS [1,null]", "XPOST {}", "USERSDELTA null", "USERSDELTA {\"users\":[null,{}]}", "UPDATEUSER 3", "JOIN {\"nick\":5}", "NAMES {}"}) chat.line(odd);
    check(see().people == 0, "odd lines do no harm");
    std::printf(bad ? "%d FAILED\n" : "all good\n", bad);
    {
        Chat other; Chat::View o; unsigned m = 0;
        auto first = [&] { m = 0; other.changed(m, o); return o.messages[0]; };
        other.line(R"(MSG {"id":7,"nick":"Bobby","data":"hello","timestamp":1700000000001})");
        const std::string lit = "SPOTLIGHT {\"key\":\"" + first()->key + "\",\"spotlightedBy\":\"amy\"}";
        other.line(lit); const bool before = first()->spotlight == "amy";
        other.line(R"(MUTE {"nick":"Mod","data":"Bobby"})"); other.line(R"(SPOTLIGHT {"key":"x","spotlightedBy":"amy"})"); other.line(lit);
        check(before && first()->text == "<message removed>" && first()->spotlight.empty(), "a removed message never gets its spotlight back");
    }
    return bad != 0;
}
