// Opens every DGG emote, checks odd files don't break it, and draws them all on one sheet.
#include <SDL2/SDL.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include "../src/avif.h"
#include "../src/emotes.h"
#include "../src/net.h"
#include "../src/text.h"
static int bad;
static void check(bool good, const std::string& what) { std::printf("%s  %s\n", good ? "ok " : "BAD", what.c_str()); bad += !good; }
int main(int, char** argv) {
    netStart("assets");
    // The reading rules.
    auto list = Emotes::read(R"([{"prefix":"Strip","image":[{"url":"https://cdn.destiny.gg/a.png","width":400,"height":40}]},
        {"prefix":"Far","image":[{"url":"https://example.com/a.png","width":40,"height":40}]},{"prefix":"None","image":[]},{},null,
        {"prefix":"Zero","image":[{"url":"https://cdn.destiny.gg/a.png","width":0,"height":0}]},
        {"prefix":"Wide","image":[{"url":"https://cdn.destiny.gg/a.png","width":9000,"height":30}]}])",
        ".emote.Two { width: 80px; } .emote.Two { width: 40px; } .emote.Strip { width: 400px; } .emote.Strip:hover { width: 1px; } .emote.Strip { min-width: 9px; width: 40px; animation: x-anim 2s steps(10) forwards; } .emote. { } .emote.Wide {");
    check(list.size() == 2 && list[0].name == "Strip" && list[0].width == 40 && list[0].frames == 10 && list[0].millis == 200 && list[0].rest == 9, "reads a strip of frames");
    check(list.size() == 2 && list[1].width == 150 && list[1].frames == 1, "a very wide picture is kept narrow");
    auto two = Emotes::read(R"([{"prefix":"Two","image":[{"url":"https://cdn.destiny.gg/a.png","width":80,"height":40}]}])", ".emote.Two { width: 80px; } .emote.Two { width: 40px; }");
    check(two.size() == 1 && two[0].width == 40 && two[0].frames == 1 && two[0].rest == 0, "one version of an emote that has two");
    auto hands = Emotes::read(R"([{"prefix":"Hands","image":[{"url":"https://cdn.destiny.gg/a.png","width":320,"height":32}]}])", ".emote.Hands { width: 320px; }\n.text > .emote.Hands { width: 32px; }\n.a .text > .emote.Hands { width: 90px; }\n.text > .emote.B + .emote.Hands { width: 80px; }");
    check(hands.size() == 1 && hands[0].width == 32, "rules for every chat message count, special places don't");
    check(Emotes::read("{", "}").empty() && Emotes::read("[]", ".emote.A {").empty(), "broken lists give nothing");

    auto wave = Emotes::read(R"([{"prefix":"Wave","patreonOnly":true,"image":[{"url":"https://r2cdn.destiny.gg/a.gif","width":500,"height":500}]},
        {"prefix":"Other","image":[{"url":"https://example.com/a.gif","width":30,"height":30}]},{"prefix":"Alike","image":[{"url":"https://r2cdn.destiny.gg.example.com/a.gif","width":30,"height":30}]}])",
        ".emote.Wave { height: 500px; width: 500px; }\n.emote.Wave { --size: 32px; width: var(--size); height: var(--size); }");
    check(wave.size() == 1 && wave[0].podcast && !wave[0].strip && wave[0].w == 46 && wave[0].h == 46, "a very large picture gets a normal size, and only the site's own pictures count");

    Emotes emotes;
    emotes.start();
    for (int i = 0; i < 200 && !emotes.version(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    std::string css;
    std::vector<std::string> all;
    for (const Emote* e : emotes.with("")) all.push_back(e->name);
    check(all.size() > 300, std::to_string(all.size()) + " emotes listed");
    std::string lacking;
    for (const char* name : {"AitherWave", "BlueWave", "CRACKED", "ComfyAYA", "ComfyDog", "Cucked", "DRAMA", "Dancer", "DatGeoff", "DestiSenpaii", "Dravewin", "FeelsAmazingMan", "FeelsDankMan", "FuckMyChungusLife", "KING", "MOPPING", "OhMyDog", "PepegaCredit", "TRUTHED", "VIDEOGAMES", "fishEZ", "lookDown", "monkaVirus", "nathanFeels", "triHarder"})
        if (!emotes.find(name)) lacking += std::string(" ") + name;
    check(lacking.empty(), "the 25 that were missing are here" + lacking);
    auto om = emotes.startingWith("om", 4);
    check(!om.empty() && om[0] == "OMEGALUL" && std::find(om.begin(), om.end(), "omgBruh") != om.end(), "emote suggestions ignore case and follow site order");
    auto pepe = emotes.startingWith("pepeh", 4);
    check(pepe.size() == 1 && pepe[0] == "PepeHands", "typing more narrows the suggestion");
    check(emotes.startingWith("o", 4).empty() && emotes.startingWith("OMEGALUL", 4).empty(), "suggestions need two letters and skip an exact name");
    std::vector<uint8_t> dots(size_t(1900 * 1500 * 4), 30);
    Canvas sheet{dots.data(), 1900, 1500, 1900 * 4};
    auto until = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    size_t here = 0, moving = 0, bytes = 0, most = 0;
    for (const auto& n : all) if (auto e = emotes.find(n)) emotes.picture(e);
    int x = 10, y = 10;
    std::string missing;
    for (const auto& n : all) {
        std::shared_ptr<const EmotePicture> p;
        const Emote* e;
        while ((e = emotes.find(n)) && !(p = emotes.picture(e)) && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        if (!p) { missing += " " + n; continue; }
        here++;
        size_t size = p->frames.size() * p->frames[0].size();
        bytes += size;
        most = std::max(most, size);
        bool goes = false;
        for (uint32_t age : {0u, 100u, 1000u, 5999u, 100000u, 4000000000u}) p->at(age, goes);
        bool after = false;
        p->at(4000000000u, after);
        if (after || p->frames[0].size() != size_t(e->w * e->h * 4)) check(false, n + " never rests or has the wrong size");
        // Chosen, it goes round for good and starts over each time.
        bool on = false;
        const uint32_t round = p->ends.size() > 1 ? uint32_t(p->ends.back()) : 0;
        if (round && (&p->at(round * 7000u, on, true) != &p->frames[0] || &p->at(round * 7000u + uint32_t(p->ends[0]), on, true) != &p->frames[1] || !on)) check(false, n + " doesn't repeat");
        moving += goes;
        if (x + e->w > 1890) { x = 10; y += 56; }
        // Half show their first frame, half where they rest.
        bool m;
        sheet.stamp(p->at(here % 2 ? 0 : 4000000000u, m).data(), x, y, e->w, e->h, 0, 1500);
        x += e->w + 10;
    }
    std::printf("%zu shown, %zu move, %zu MB in all, biggest %zu KB; not shown:%s\n", here, moving, bytes >> 20, most >> 10, missing.c_str());
    check(here == all.size() && missing.empty(), "every emote shows");
    // Every type of picture an emote could be, whatever its name says: a red left half and a see-through or white right half.
    std::string file;
    int tried = 0;
    for (const char* type : {"still.png", "moving.png", "still.gif", "moving.gif", "still.webp", "moving.webp", "still.jpg", "progressive.jpg", "still.bmp", "still.tiff", "still.qoi"}) {
        std::ifstream in(std::string("tests/pictures/") + type, std::ios::binary);
        file.assign(std::istreambuf_iterator<char>(in), {});
        Emote e;
        e.name = type; e.width = 40; e.height = 30; e.w = 40; e.h = 30;
        auto p = Emotes::open(e, file, false);
        const bool moves = !std::strncmp(type, "moving", 6);
        bool good = p && p->frames.size() == (moves ? 3u : 1u);
        if (good) {
            const uint8_t* left = &p->frames[0][size_t(15 * 40 + 8) * 4]; const uint8_t* right = left + 24 * 4;
            good = left[0] > 220 && left[1] < 40 && left[2] < 40 && left[3] > 250 && (right[3] < 5 || (right[0] > 220 && right[1] > 220 && right[2] > 220));
            if (moves) good = good && p->ends == std::vector<int>{100, 200, 300} && p->frames[1] != p->frames[0] && p->frames[2] != p->frames[1];
        }
        check(good, std::string("opens ") + type);
        for (size_t cut = 0; cut < file.size(); cut += file.size() / 12 + 1) { Emotes::open(e, file.substr(0, cut), false); std::string odd = file; for (size_t i = cut; i < odd.size(); i += 37) odd[i] ^= char(0x5A); Emotes::open(e, odd, false); }
    }
    // Names: the site's rules for colours and badges.
    {
        auto flairs = Emotes::readFlairs(R"([{"name":"low","priority":50,"color":"#010203","hidden":false,"image":[{"url":"https://cdn.destiny.gg/a.png","width":18,"height":18}]},{"name":"top","priority":1,"color":"#FF0010","hidden":true,"image":[{"url":"https://cdn.destiny.gg/b.png","width":18,"height":18}]},
            {"name":"plain","priority":2,"color":null,"hidden":false,"image":[{"url":"https://cdn.destiny.gg/c.png","width":18,"height":18}]},{"name":"away","priority":3,"color":"red","image":[{"url":"https://example.com/x.png","width":18,"height":18}]},{"name":"huge","priority":3,"image":[{"url":"https://cdn.destiny.gg/x.png","width":99999,"height":1}]},7,{}])");
        check(flairs.size() == 3 && flairs[0].name == "top" && flairs[0].r == 255 && flairs[0].badge.url.empty() && flairs[1].name == "plain" && !flairs[1].coloured && flairs[2].badge.w > 0, "reads badges, and leaves out odd ones");
        check(Emotes::readFlairs("nonsense").empty() && Emotes::readFlairs("").empty(), "a broken list gives none");
        NameLook look;
        for (int i = 0; i < 100 && !look.known; i++) { SDL_Delay(100); look = emotes.look({"subscriber", "flair13", "flair32"}); }
        check(look.known && look.coloured && look.badges.size() == 1 && !emotes.find(look.badges[0]->name), "a subscriber has a colour and a badge, which nobody can write in chat");
        check(emotes.look({"flair42", "flair33"}).rainbow && emotes.look({}).badges.empty() && !emotes.look({"nothing"}).coloured, "tier 5 is a rainbow, others are plain");
        std::shared_ptr<const EmotePicture> small;
        auto some = emotes.with("LARM");
        for (int i = 0; i < 100 && !some.empty() && !small; i++) { SDL_Delay(100); small = emotes.picture(some[0], true); }
        check(some.size() && some[0]->name == "ALARMA" && small && small->frames.size() == 1 && emotes.with("").size() > 100 && emotes.with("no such emote").empty(), "searching, with still pictures");
    }
    // AVIF keeps its frames and its see-through part in places of their own.
    int broken = 0;
    std::srand(9);
    for (const auto& n : {"BINGQILIN", "RaveDoge", "SHROOMSTINY", "Smadge"}) if (auto e = emotes.find(n)) {
        httpGet(e->url, file);
        if (file.compare(4, 4, "ftyp")) { std::printf("%s isn't AVIF any more\n", n); continue; }
        auto p = Emotes::open(*e, file, false);
        check(p && p->frames[0][3] < 40 && p->frames.size() > (std::strcmp(n, "Smadge") ? 20u : 0u), std::string(n) + " moves if it should and is see-through at its corner");
        // The lists of places and sizes are near the start.
        for (int i = 0; i < 4000; i++) {
            std::string odd = file;
            for (int k = 0; k < 1 + i % 4; k++) odd[size_t(std::rand()) % std::min<size_t>(odd.size(), 1500)] = char(std::rand());
            AvifRun colour, alpha;
            readAvif(odd, 160, colour, alpha);
            if (i % 40 == 0) Emotes::open(*e, odd, true);
            broken++;
        }
    }
    check(true, std::to_string(broken) + " damaged AVIF files survived");
    // Damaged files must only fail.
    for (const auto& n : {all[0], std::string("ALARMA"), std::string("Askers")}) if (auto e = emotes.find(n)) {
        httpGet(e->url, file);
        for (size_t cut = 0; cut < file.size(); cut += file.size() / 12 + 1) { Emotes::open(*e, file.substr(0, cut), false); std::string odd = file; for (size_t i = cut; i < odd.size(); i += 97) odd[i] ^= char(0x5A); Emotes::open(*e, odd, false); tried += 2; }
        Emote wrong = *e; wrong.width = 5000; wrong.frames = 100; wrong.rest = 90; Emotes::open(wrong, file, false);
    }
    check(tried > 60, std::to_string(tried) + " damaged files survived");
    emotes.stop();
    FILE* f = std::fopen(argv[1], "wb");
    std::fprintf(f, "P6 1900 %d 255\n", y + 60);
    for (int i = 0; i < 1900 * (y + 60); i++) std::fwrite(&dots[size_t(i) * 4], 1, 3, f);
    std::fclose(f);
    std::printf("%s\n", bad ? "FAILED" : "all good");
    return bad;
}
