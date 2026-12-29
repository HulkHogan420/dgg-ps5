// The part of App that draws: the video, what is written over it, and every panel. The controller is in buttons.cpp.
#include "app.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
extern "C" {
#include <libavutil/frame.h>
}
#include "net.h"

static const Colour KEYS[5] = {BAR, RAISED, WHITE, QUIET, ACCENT};

/** Such as "5 min ago", from a time in milliseconds. */
static std::string ago(double when) {
    double now = double(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
    long minutes = long((now - when) / 60000);
    if (when <= 0 || minutes < 1) return "now";
    if (minutes < 60) return std::to_string(minutes) + " min ago";
    if (minutes < 1440) return std::to_string(minutes / 60) + " h ago";
    return std::to_string(minutes / 1440) + " d ago";
}

#ifndef __PROSPERO__
static void save(const Canvas& c, const std::string& path) {
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fprintf(f, "P6 %d %d 255\n", c.w, c.h);
        for (int y = 0; y < c.h; y++) for (int x = 0; x < c.w; x++) std::fwrite(c.dots + y * c.pitch + x * 4, 1, 3, f);
        std::fclose(f);
    }
}
#endif

/** The size at which words fit, at most [size]. */
int App::fitting(const std::string& words, int size, int room) {
    while (size > 18 && text.width(words, size, true) > room) size--;
    return size;
}

void App::draw(Uint32 now) {
    const int side = look.side(), wide = chatOn ? W - side : W, high = H;
    // Everything but chat is drawn on this part of the screen.
    Canvas stage{canvas.dots + (chatOn && look.left ? side * 4 : 0), wide, H, canvas.pitch};
    drawVideo(stage, wide, high);
    if (hadInfo || paused || !show.live) drawInfo(stage, wide);
    if (chatOn) drawColumn(side, now);
    drawPanel(stage, wide, high, now);
    drawNotices(stage, wide);
    SDL_BlitSurface(page, nullptr, screen, nullptr);
    SDL_UpdateWindowSurface(window);
#ifndef __PROSPERO__
    // Tests save the screen here every five seconds.
    static Uint32 saved = 0;
    if (shot && (now - began) / 5000 != saved) {
        saved = (now - began) / 5000;
        save(canvas, std::string(shot) + "-" + std::to_string(saved * 5) + ".ppm");
    }
#else
    (void)shot;
#endif
}

void App::drawVideo(Canvas& stage, int wide, int high) {
    const std::shared_ptr<Picture> picture = last;
    if (picture && !paused) {
        int w = picture->w, h = picture->h, x = std::max(0, (wide - w) / 2), y = std::max(0, (high - h) / 2);
        if (w < wide || h < high) stage.fill(0, 0, wide, high, Colour{0, 0, 0});
        stage.copy(picture->frame->data[0], picture->frame->linesize[0], x, y, std::min(w, wide), std::min(h, high));
    } else {
        stage.fill(0, 0, wide, high, CARD);
    }
    std::string middle = paused ? "Paused" : !show.status.empty() ? show.status : wasWaiting ? "Loading..." : "";
    // Behind a menu only its ends would show.
    if (!middle.empty() && (panel == NOTHING || panel == PICKING || panel == WRITING)) {
        int size = fitting(middle, 40, wide - 120), long_ = text.width(middle, size, true), x = (wide - long_) / 2, y = high / 2 - 30;
        if (picture && !paused) stage.rounded(x - 36, y - 18, long_ + 72, 90, 24, Colour{0, 0, 0, 170});
        text.draw(stage, x, y, middle, size, WHITE, true);
        if (paused) {
            std::string hint = "✕  Go back to live";
            text.draw(stage, (wide - text.width(hint, 26)) / 2, y + 64, hint, 26, QUIET);
        } else if (!show.live && show.status.find("offline") != std::string::npos) {
            std::string hint = "It will start by itself when the stream does.   ◀ ▶  See what chat is watching";
            text.draw(stage, (wide - text.width(hint, 26)) / 2, y + 64, hint, 26, QUIET);
        }
    }
}

/** The name, title and buttons: for a moment, or for as long as there is no video to see. */
void App::drawInfo(Canvas& stage, int wide) {
    int x = 48, y = H - 204, room = wide - 96;
    stage.fill(0, H - 226, wide, 226, Colour{BACK.r, BACK.g, BACK.b, 215});
    int right = x;
    if (show.live) {
        stage.rounded(x, y + 6, 84, 40, 10, LIVE);
        text.draw(stage, x + 16, y + 10, "LIVE", 24, WHITE, true);
        right += 104;
    }
    right = text.draw(stage, right, y, show.name.empty() ? "DGG" : show.name, 38, WHITE, true);
    if (show.live) {
        std::string facts = (show.viewers ? grouped(show.viewers) + " watching on " : std::string("On ")) + Channel::siteName(show.on) + (show.height > 1 ? "   " + std::to_string(show.height) + "p" : "");
        text.draw(stage, right + 28, y + 11, facts, 26, QUIET);
    }
    text.draw(stage, x, y + 62, text.fit(show.title, 30, room), 30, WHITE);
    int news = int(mentionsKnown - mentionsRead) + unread();
    std::string help = std::string(paused ? "✕ Play" : "✕ Pause") + "     L1 Menu" + (news ? " (" + std::to_string(news) + " new)" : "") + "     R1 " + (login == Chat::View::In ? "Write" : "Log in") + "     ◀ ▶ Streams     " +
        (chatOn ? "△ Hide chat" : "△ Show chat") + "     □ Quality" + (show.live && !paused ? "     Touchpad  Hide" : "") + "     Options  Close";
    int letters = 24;
    while (letters > 18 && text.width(help, letters) > room) letters--;
    text.draw(stage, x, y + 132, text.fit(help, letters, room), letters, QUIET);
}

void App::drawColumn(int side, Uint32 now) {
    if (columnAgain) {
        columnDrawn = now;
        columnAgain = false;
#ifdef DIAG
        Uint64 from = SDL_GetPerformanceCounter();
#endif
        Canvas columnPage{columnDots.data(), side, H, side * 4};
        column.draw(columnPage, 0);
#ifdef DIAG
        static double total = 0, most = 0;
        static int count = 0;
        double took = double(SDL_GetPerformanceCounter() - from) * 1000 / double(SDL_GetPerformanceFrequency());
        total += took; most = std::max(most, took);
        if (++count == 100) { logLine("chat drawn 100 times: %.2f ms each, slowest %.2f ms", total / 100, most); total = most = 0; count = 0; }
#endif
    }
    canvas.copy(columnDots.data(), side * 4, look.left ? 0 : W - side, 0, side, H);
}

void App::drawPanel(Canvas& stage, int wide, int high, Uint32 now) {
    if (panel == QUALITY && show.sizes.empty()) showPanel(NOTHING);
    switch (panel) {
        case QUALITY: drawQuality(stage, wide, high); break;
        case MENU: drawMenu(stage, wide, high); break;
        case STREAMS: drawStreams(stage, wide); break;
        case MENTIONS: case TALKS: drawTalks(stage, wide); break;
        case TALK: drawTalk(stage, wide); break;
        case IGNORED: drawIgnored(stage, wide); break;
        case EMOTES: drawEmotes(stage, wide, now); break;
        case PEOPLE: drawPeople(stage, wide); break;
        case PERSON: drawPerson(stage, wide, high); break;
        case LIT: drawLit(stage, wide); break;
        case SETTINGS: drawSettings(stage, wide, high); break;
        case PINNED: if (pinned) drawPinned(stage, wide); break;
        case VOTING: if (poll) drawVoting(stage, wide); break;
        case WRITING: keyboard.draw(stage, text, 0, H - Keyboard::HIGH, wide, whisperTo.empty() ? "Chatting as " + me : "Whisper to " + whisperTo, !whisperTo.empty(), KEYS); break;
        case PHONE: drawPhone(stage, wide); break;
        case REMOTE: drawRemote(stage, wide); break;
        case NOTHING: case PICKING: break;
    }
}

void App::drawQuality(Canvas& stage, int wide, int high) {
    int count = int(show.sizes.size()), tall = 150 + count * 68, x = (wide - 480) / 2, y = std::max(20, (high - tall) / 2);
    choice = std::min(choice, count - 1);
    stage.rounded(x, y, 480, tall, 24, BAR);
    text.draw(stage, x + 36, y + 24, "Picture quality", 34, WHITE, true);
    for (int i = 0; i < count; i++) {
        int at = y + 88 + i * 68;
        bool on = i == choice;
        stage.rounded(x + 24, at, 432, 60, 14, on ? ACCENT : CARD);
        text.draw(stage, x + 48, at + 9, std::to_string(show.sizes[size_t(i)]) + "p", 30, on ? BACK : WHITE, true);
        if (show.sizes[size_t(i)] == show.height) text.draw(stage, x + 432 - text.width("Playing", 24), at + 14, "Playing", 24, on ? BACK : QUIET);
    }
    text.draw(stage, x + 36, y + tall - 48, "✕ Choose     ○ Close", 24, QUIET);
}

void App::drawMenu(Canvas& stage, int wide, int high) {
    keepMenu();
    const auto items = menu();
    // All of them together only fit a little closer to each other.
    int count = int(items.size()), row = std::min(68, (H - 32 - 158) / count), tall = 158 + count * row, x = (wide - 720) / 2, y = std::max(16, (high - tall) / 2);
    choice = std::min(choice, count - 1);
    stage.rounded(x, y, 720, tall, 24, BAR);
    text.draw(stage, x + 36, y + 24, "Menu", 34, WHITE, true);
    for (int i = 0; i < count; i++) {
        int at = y + 88 + i * row;
        stage.rounded(x + 24, at, 672, row - 8, 14, i == choice ? ACCENT : CARD);
        text.draw(stage, x + 48, at + (row - 50) / 2, items[size_t(i)].second, 30, i == choice ? BACK : WHITE, true);
    }
    text.draw(stage, x + 36, y + tall - 52, "✕ Choose     ○ Close", 24, QUIET);
    const std::string newer = updates.newer(), about = newer.empty() ? std::string("DGG ") + VERSION : "DGG " + newer + " is out on GitHub";
    text.draw(stage, x + 720 - 36 - text.width(about, 24, !newer.empty()), y + tall - 52, about, 24, newer.empty() ? QUIET : GOLD, !newer.empty());
}

void App::drawStreams(Canvas& stage, int wide) {
    int count = int(channels.size()), rows = std::min(5, count), wideCard = 1200, tall = 158 + rows * 154, x = (wide - wideCard) / 2, y = std::max(16, (H - tall) / 2);
    choice = std::min(choice, count - 1);
    int from = std::max(0, std::min(choice - rows / 2, count - rows));
    stage.rounded(x, y, wideCard, tall, 24, BAR);
    text.draw(stage, x + 36, y + 24, "What chat is watching", 34, WHITE, true);
    std::string many = count > rows ? std::to_string(choice + 1) + " of " + std::to_string(count) : "";
    text.draw(stage, x + wideCard - 36 - text.width(many, 24), y + 32, many, 24, QUIET);
    for (int i = from; i < from + rows; i++) {
        const Channel& c = channels[size_t(i)];
        bool on = i == choice, playing = c.same(show.platform, show.channel);
        int at = y + 88 + (i - from) * 154, px = x + 34, tx = x + 34 + Thumbs::WIDE + 24, room = x + wideCard - 48 - tx;
        stage.rounded(x + 24, at, wideCard - 48, 146, 14, on ? ACCENT : CARD);
        stage.fill(px, at + 10, Thumbs::WIDE, Thumbs::HIGH, RAISED);
        if (c.live && !c.picture.empty()) if (auto dots = thumbs.get(c.picture)) stage.copy(dots->data(), Thumbs::WIDE * 4, px, at + 10, Thumbs::WIDE, Thumbs::HIGH);
        std::string from = grouped(c.watchers) + " from chat";
        int end = text.width(from, 30, true);
        text.draw(stage, tx + room - end, at + 12, from, 30, on ? BACK : c.watchers ? GOLD : QUIET, true);
        text.draw(stage, tx, at + 12, text.fit(c.name, 32, room - end - 24, true), 32, on ? BACK : c.playable() ? WHITE : QUIET, true);
        text.draw(stage, tx, at + 58, text.fit(c.title, 25, room), 25, on ? BACK : WHITE);
        std::string site = c.site();
        std::string facts = c.platform == "youtube" ? "YouTube video, not live" : "Offline";
        if (c.live) facts = (playing ? "Playing now   " : "") + (c.viewers ? grouped(c.viewers) + " watching on " : std::string()) + site + (c.playable() ? "" : "   (can't play here yet)");
        text.draw(stage, tx, at + 98, facts, 23, on ? BACK : QUIET);
    }
    text.draw(stage, x + 36, y + tall - 54, "✕ Watch     ○ Close", 24, QUIET);
}

/** The list of whispers, or of messages with our name. */
void App::drawTalks(Canvas& stage, int wide) {
    bool names = panel == MENTIONS;
    int count = int(names ? mentions.size() : talks.size()), wideCard = 1100, tall = 940, x = (wide - wideCard) / 2, y = 70, end = y + tall - 72;
    choice = std::max(0, std::min(choice, count - 1));
    stage.rounded(x, y, wideCard, tall, 24, BAR);
    text.draw(stage, x + 36, y + 24, names ? "Messages with your name" : "Whispers", 34, WHITE, true);
    if (!count) {
        std::string none = login != Chat::View::In ? "Log in first: press ○, then R1." : names ? "Nobody has said your name yet." : "No whispers since DGG opened.";
        text.draw(stage, x + 36, y + 110, none, 30, QUIET);
        if (login == Chat::View::In && !names) text.draw(stage, x + 36, y + 156, "Older ones are on destiny.gg. To write one, choose a message in chat and press □.", 26, QUIET);
    }
    auto item = [&](int i) {
        if (names) return *mentions[mentions.size() - 1 - size_t(i)];
        const Talk& t = talks[size_t(i)];
        Message m;
        m.nick = t.nick;
        m.subscriber = t.unread > 0;
        m.text = t.lines.empty() ? "" : (t.lines.back().mine ? "You: " : "") + t.lines.back().text;
        return m;
    };
    auto tallOf = [&](int i) { return column.block(stage, item(i), 0, 0, wideCard - 110, 3, 27, false) + 60; };
    // Starts far enough down that the chosen one fits.
    int first = choice, used = count ? tallOf(choice) + 10 : 0;
    while (first > 0 && used + tallOf(first - 1) + 10 <= end - y - 92) used += tallOf(--first) + 10;
    for (int i = first, at = y + 92; i < count; i++) {
        int one = tallOf(i);
        if (at + one > end) break;
        stage.rounded(x + 24, at, wideCard - 48, one, 14, i == choice ? MINE : CARD);
        if (i == choice) stage.rounded(x + 24, at, 8, one, 4, ACCENT);
        std::string note;
        if (names) note = ago(mentions[mentions.size() - 1 - size_t(i)]->when);
        else {
            const Talk& t = talks[size_t(i)];
            note = ago(t.lines.empty() ? 0 : t.lines.back().when) + (t.unread ? "     " + std::to_string(t.unread) + " new" : "");
        }
        text.draw(stage, x + 52, at + 10, note, 20, !names && talks[size_t(i)].unread ? GOLD : QUIET);
        column.block(stage, item(i), x + 52, at + 40, wideCard - 110, 3, 27);
        at += one + 10;
    }
    text.draw(stage, x + 36, y + tall - 54, std::string(count ? (names ? "✕ Reply     " : "✕ Open     ") : "") + "○ Close", 24, QUIET);
}

/** The whispers with one person. */
void App::drawTalk(Canvas& stage, int wide) {
    int wideCard = 1100, tall = 940, x = (wide - wideCard) / 2, y = 70, room = 760;
    stage.rounded(x, y, wideCard, tall, 24, BAR);
    text.draw(stage, x + 36, y + 24, "Whispers with " + talkWith, 34, WHITE, true);
    const Talk* with = nullptr;
    for (const Talk& t : talks) if (small(t.nick) == small(talkWith)) with = &t;
    int at = y + tall - 80;
    for (size_t i = with ? with->lines.size() : 0; i-- > 0;) {
        const Whisper& w = with->lines[i];
        Message m;
        m.text = w.text;
        std::string under = w.state == Whisper::Failed ? "Not sent" : w.state == Whisper::Sending ? "Sending..." : ago(w.when);
        int one = column.block(stage, m, 0, 0, room, 12, 28, false) + 54;
        at -= one + 10;
        if (at < y + 84) break;
        int left = w.mine ? x + wideCard - 36 - room - 40 : x + 36;
        stage.rounded(left, at, room + 40, one, 16, w.mine ? MINE : CARD);
        column.block(stage, m, left + 20, at + 12, room, 12, 28);
        text.draw(stage, left + 20, at + one - 34, under, 19, w.state == Whisper::Failed ? LIVE : QUIET);
    }
    text.draw(stage, x + 36, y + tall - 54, "✕ Write     △ Ignore     ○ Back", 24, QUIET);
}

void App::drawIgnored(Canvas& stage, int wide) {
    int count = int(ignored.size()), rows = std::min(10, count), wideCard = 820, tall = 158 + rows * 68, x = (wide - wideCard) / 2, y = std::max(16, (H - tall) / 2);
    choice = std::max(0, std::min(choice, count - 1));
    int from = std::max(0, std::min(choice - rows / 2, count - rows));
    stage.rounded(x, y, wideCard, tall, 24, BAR);
    text.draw(stage, x + 36, y + 24, "Ignored people", 34, WHITE, true);
    std::string many = count > rows ? std::to_string(choice + 1) + " of " + std::to_string(count) : "";
    text.draw(stage, x + wideCard - 36 - text.width(many, 24), y + 32, many, 24, QUIET);
    for (int i = from; i < from + rows; i++) {
        int at = y + 88 + (i - from) * 68;
        stage.rounded(x + 24, at, wideCard - 48, 60, 14, i == choice ? ACCENT : CARD);
        text.draw(stage, x + 48, at + 9, text.fit(ignored[size_t(i)], 30, wideCard - 96, true), 30, i == choice ? BACK : WHITE, true);
    }
    text.draw(stage, x + 36, y + tall - 52, "✕ Stop ignoring     ○ Close", 24, QUIET);
}

/** The panel with all emotes in a grid, with the chosen row near the middle. While searching, the keyboard takes the lower part. */
void App::drawEmotes(Canvas& stage, int wide, Uint32 now) {
    gridDrawn = now;
    listMoving = false;
    const int wideCard = std::min(wide - 48, 1500), x = (wide - wideCard) / 2, y = 16, end = seeking ? H - Keyboard::HIGH - 12 : H - 16, foot = seeking ? 16 : 104, cellHigh = 100;
    gridColumns = std::max(1, (wideCard - 48) / 215);
    const int cellWide = (wideCard - 48) / gridColumns;
    const int fits = std::max(1, (end - y - 84 - foot) / cellHigh);
    if (!seeking) gridRows = fits;
    stage.rounded(x, y, wideCard, end - y, 24, BAR);
    text.draw(stage, x + 36, y + 22, "Emotes", 34, WHITE, true);
    std::string many = std::to_string(grid.size()) + (grid.size() == 1 ? " emote" : " emotes") + (finder.words.empty() ? "" : " with \"" + finder.words + "\"");
    text.draw(stage, x + wideCard - 36 - text.width(many, 24), y + 30, many, 24, QUIET);
    if (grid.empty()) text.draw(stage, x + 36, y + 100, finder.words.empty() ? "The emotes haven't arrived yet..." : "No emote has that in its name.", 30, QUIET);
    const int allRows = (int(grid.size()) + gridColumns - 1) / gridColumns, firstRow = std::max(0, std::min(choice / gridColumns - fits / 2, allRows - fits));
    for (int i = firstRow * gridColumns; i < std::min(int(grid.size()), (firstRow + fits) * gridColumns); i++) {
        const Emote& e = *grid[size_t(i)];
        const int cx = x + 24 + i % gridColumns * cellWide, cy = y + 80 + (i / gridColumns - firstRow) * cellHigh;
        const bool on = i == choice && !seeking;
        stage.rounded(cx + 4, cy + 4, cellWide - 8, cellHigh - 8, 12, on ? ACCENT : CARD);
        // The chosen one moves, the rest are still.
        auto still = emotes.picture(&e, true), whole = on ? emotes.picture(&e) : nullptr;
        if (auto picture = whole ? whole : still) {
            bool moves = false;
            const std::vector<uint8_t>& dots = picture->at(now, moves, true);
            listMoving |= moves;
            // A very wide one is shown smaller.
            const int by = (e.w + cellWide - 25) / (cellWide - 24), w = e.w / by, h = e.h / by;
            if (by == 1) stage.stamp(dots.data(), cx + (cellWide - w) / 2, cy + 36 - h / 2, w, h, 0, H);
            else {
                std::vector<uint8_t> small(size_t(w * h * 4));
                for (int r = 0; r < h; r++) for (int c = 0; c < w; c++) for (int k = 0; k < 4; k++) {
                    int sum = 0;
                    for (int a = 0; a < by; a++) for (int b = 0; b < by; b++) sum += dots[size_t(((r * by + a) * e.w + c * by + b) * 4 + k)];
                    small[size_t((r * w + c) * 4 + k)] = uint8_t(sum / (by * by));
                }
                stage.stamp(small.data(), cx + (cellWide - w) / 2, cy + 36 - h / 2, w, h, 0, H);
            }
        }
        const bool star = std::find(favorites.begin(), favorites.end(), e.name) != favorites.end();
        const std::string name = text.fit((star ? "★ " : "") + e.name, 18, cellWide - 24);
        text.draw(stage, cx + (cellWide - text.width(name, 18)) / 2, cy + 66, name, 18, on ? BACK : star ? GOLD : QUIET);
    }
    if (!seeking) {
        if (size_t(choice) < grid.size()) {
            const Emote& e = *grid[size_t(choice)];
            const std::string needs = e.podcast ? "Only for Blue Wave Podcast subscribers" : e.tier > 0 ? "Only for tier " + std::to_string(e.tier) + " subscribers" : "";
            const int room = needs.empty() ? 0 : text.width(needs, 22) + 24;
            text.draw(stage, x + 36, end - 94, text.fit(e.name, 26, wideCard - 72 - room, true), 26, WHITE, true);
            text.draw(stage, x + wideCard - 36 - text.width(needs, 22), end - 91, needs, 22, GOLD);
        }
        text.draw(stage, x + 36, end - 50, "✕ Use it     □ Star     △ Search     L1 R1 Page     ○ Close", 24, QUIET);
    } else {
        finder.draw(stage, text, 0, H - Keyboard::HIGH, wide, "Search the emotes", false, KEYS);
    }
}

/** The list of who is in chat, with badges, group and what they watch. While searching, the keyboard takes the lower part. */
void App::drawPeople(Canvas& stage, int wide) {
    const int count = int(crowd.size()), wideCard = std::min(wide - 48, 1000), x = (wide - wideCard) / 2, y = 16, end = seeking ? H - Keyboard::HIGH - 12 : H - 16, rowHigh = 58;
    const int rows = std::max(1, (end - y - 84 - (seeking ? 16 : 64)) / rowHigh);
    if (!seeking) crowdRows = rows;
    stage.rounded(x, y, wideCard, end - y, 24, BAR);
    text.draw(stage, x + 36, y + 22, "Who's in chat", 34, WHITE, true);
    const std::string many = grouped(count) + (count == 1 ? " person" : " people") + (finder.words.empty() ? "" : " with \"" + finder.words + "\"");
    text.draw(stage, x + wideCard - 36 - text.width(many, 24), y + 30, many, 24, QUIET);
    if (!count) text.draw(stage, x + 36, y + 100, finder.words.empty() ? "Chat isn't connected yet..." : "Nobody in chat has that in their name.", 30, QUIET);
    const int first = std::max(0, std::min(choice - rows / 2, count - rows));
    for (int i = first; i < std::min(count, first + rows); i++) {
        const Present& one = crowd[size_t(i)];
        const bool on = i == choice && !seeking;
        const int at = y + 80 + (i - first) * rowHigh;
        stage.rounded(x + 24, at, wideCard - 48, rowHigh - 6, 12, on ? ACCENT : CARD);
        const std::string group = Chat::groupName(one.group);
        const int right = x + wideCard - 44 - text.width(group, 20);
        text.draw(stage, right, at + 13, group, 20, on ? BACK : QUIET);
        const NameLook look = emotes.look(one.features);
        int tx = x + 44;
        for (const Emote* badge : look.badges) if (auto picture = emotes.picture(badge)) {
            bool moves = false;
            stage.stamp(picture->at(0, moves).data(), tx, at + (rowHigh - 6 - badge->h) / 2, badge->w, badge->h, 0, H);
            tx += badge->w + 6;
        }
        tx = text.draw(stage, tx, at + 7, text.fit(one.nick, 26, std::max(60, right - tx - 40), true), 26, on ? BACK : look.coloured ? Colour{look.r, look.g, look.b} : WHITE, true);
        const size_t slash = one.watching.find('/');
        if (slash != std::string::npos && right - tx > 160) text.draw(stage, tx + 20, at + 13, text.fit("watching " + one.watching.substr(slash + 1), 20, right - tx - 40), 20, on ? BACK : QUIET);
    }
    if (!seeking) text.draw(stage, x + 36, end - 50, "✕ Choose     △ Search     L1 R1 Page     ○ Close", 24, QUIET);
    else {
        finder.draw(stage, text, 0, H - Keyboard::HIGH, wide, "Find someone in chat", false, KEYS);
    }
}

void App::drawPerson(Canvas& stage, int wide, int high) {
    const auto all = deeds();
    const int count = int(all.size()), tall = 200 + count * 68, x = (wide - 720) / 2, y = std::max(16, (high - tall) / 2);
    choice = std::min(choice, count - 1);
    stage.rounded(x, y, 720, tall, 24, BAR);
    text.draw(stage, x + 36, y + 24, text.fit(person.nick, 34, 648, true), 34, WHITE, true);
    const size_t slash = person.watching.find('/');
    const std::string about = Chat::groupName(person.group) + (slash == std::string::npos ? "" : "     watching " + person.watching.substr(slash + 1));
    text.draw(stage, x + 36, y + 74, text.fit(about, 24, 648), 24, QUIET);
    for (int i = 0; i < count; i++) {
        const int at = y + 128 + i * 68;
        stage.rounded(x + 24, at, 672, 60, 14, i == choice ? ACCENT : CARD);
        text.draw(stage, x + 48, at + 9, all[size_t(i)].second, 30, i == choice ? BACK : WHITE, true);
    }
    text.draw(stage, x + 36, y + tall - 52, "✕ Choose     ○ Back", 24, QUIET);
}

void App::drawLit(Canvas& stage, int wide) {
    const int count = 1 + int(words.size() + litPeople.size()), rows = std::min(seeking ? 5 : 10, count), wideCard = 820, tall = 158 + rows * 68 + 36;
    const int x = (wide - wideCard) / 2, y = seeking ? 16 : std::max(16, (H - tall) / 2);
    choice = std::max(0, std::min(choice, count - 1));
    const int from = std::max(0, std::min(choice - rows / 2, count - rows));
    stage.rounded(x, y, wideCard, tall, 24, BAR);
    text.draw(stage, x + 36, y + 24, "Highlighted words and people", 34, WHITE, true);
    for (int i = from; i < from + rows; i++) {
        const int at = y + 88 + (i - from) * 68;
        const bool on = i == choice && !seeking;
        stage.rounded(x + 24, at, wideCard - 48, 60, 14, on ? ACCENT : CARD);
        const size_t n = size_t(i);
        const std::string label = !i ? "+ Add a word" : n <= words.size() ? words[n - 1] : "@" + litPeople[n - 1 - words.size()];
        text.draw(stage, x + 48, at + 9, text.fit(label, 30, wideCard - 260, true), 30, on ? BACK : !i ? ACCENT : WHITE, true);
        if (i && on) text.draw(stage, x + wideCard - 48 - text.width("Take off", 24), at + 14, "Take off", 24, BACK);
    }
    text.draw(stage, x + 36, y + 88 + rows * 68 + 6, "For a person, choose their message with D-pad up and press R1.", 23, QUIET);
    text.draw(stage, x + 36, y + tall - 50, "✕ Choose     ○ Close", 24, QUIET);
    if (seeking) {
        finder.draw(stage, text, 0, H - Keyboard::HIGH, wide, "Highlight a word", false, KEYS);
    }
}

void App::drawSettings(Canvas& stage, int wide, int high) {
    const char* names[8] = {"Chat is on the", "Chat width", "Text size", "Emotes move", "Messages marked NSFW", "Messages marked NSFL", "Bad words", "Pop-ups"};
    const char* moves[] = {"For a moment", "All the time"};
    const char* sides[] = {"Right", "Left"};
    const char* widths[] = {"Narrow", "Normal", "Wide"};
    const char* sizesOf[] = {"Small", "Normal", "Large", "Very large"};
    const char* pops[] = {"Off", "On"};
    const char* hides[] = {"Shown", "Hidden"};
    const char* rude[] = {"Shown", "Starred out"};
    const char* values[8] = {sides[look.left], widths[look.width], sizesOf[look.size], moves[look.always], hides[look.nsfw], hides[look.nsfl], rude[look.censor], pops[look.popups]};
    int tall = 158 + 8 * 76 + 36, x = (wide - 820) / 2, y = std::max(16, (high - tall) / 2);
    stage.rounded(x, y, 820, tall, 24, BAR);
    text.draw(stage, x + 36, y + 24, "Chat settings", 34, WHITE, true);
    for (int i = 0; i < 8; i++) {
        bool on = i == choice % 8;
        int at = y + 88 + i * 76;
        stage.rounded(x + 24, at, 772, 68, 14, on ? ACCENT : CARD);
        text.draw(stage, x + 48, at + 13, names[i], 30, on ? BACK : WHITE, true);
        std::string value = on ? std::string("◀  ") + values[i] + "  ▶" : values[i];
        text.draw(stage, x + 772 - text.width(value, 30), at + 13, value, 30, on ? BACK : QUIET);
    }
    text.draw(stage, x + 36, y + 88 + 8 * 76 + 6, "Pop-ups: whispers, Destiny going live, and your name if chat is hidden.", 23, QUIET);
    text.draw(stage, x + 36, y + tall - 50, "◀ ▶ Change     ○ Close", 24, QUIET);
}

void App::drawPinned(Canvas& stage, int wide) {
    // As big as fits, however long it is.
    const int wideCard = 1200, room = wideCard - 72;
    int letters = 36;
    while (letters > 20 && column.block(stage, *pinned, 0, 0, room, 1000, letters, false) > H - 200) letters -= 2;
    int body = std::min(column.block(stage, *pinned, 0, 0, room, 1000, letters, false), H - 200), tall = body + 160, x = (wide - wideCard) / 2, y = std::max(16, (H - tall) / 2);
    stage.rounded(x, y, wideCard, tall, 24, BAR);
    text.draw(stage, x + 36, y + 28, "PINNED", 22, GOLD, true);
    column.block(stage, *pinned, x + 36, y + 72, room, 1000, letters);
    text.draw(stage, x + 36, y + tall - 54, pinMark(*pinned) == column.hidden ? "✕ Show it in chat     ○ Close" : "✕ Hide it from chat     ○ Close", 24, QUIET);
}

void App::drawVoting(Canvas& stage, int wide) {
    int count = int(poll->options.size()), wideCard = 1000, step = std::min(76, 700 / count);
    choice = std::min(choice, count - 1);
    Message asked;
    asked.kind = Message::Special;
    asked.text = poll->question;
    int question = column.block(stage, asked, 0, 0, wideCard - 72, 3, 32, false);
    int tall = 90 + question + count * step + 70, x = (wide - wideCard) / 2, y = std::max(16, (H - tall) / 2);
    stage.rounded(x, y, wideCard, tall, 24, BAR);
    text.draw(stage, x + 36, y + 24, poll->ended ? "POLL ENDED" : "POLL", 22, GOLD, true);
    column.block(stage, asked, x + 36, y + 62, wideCard - 72, 3, 32);
    for (int i = 0; i < count; i++) column.pollRow(stage, *poll, size_t(i), x + 24, y + 78 + question + i * step, wideCard - 48, step - 8, 28, i == choice && !poll->ended && !poll->mine);
    const std::string help = std::string(poll->ended || poll->mine || !poll->canVote ? "" : "✕ Vote     ") + "○ Close     " +
        grouped(poll->total) + (poll->total == 1 ? " vote" : " votes") + (poll->hidden ? "     Results come at the end" : "");
    text.draw(stage, x + 36, y + tall - 50, help, 24, QUIET);
}

void App::drawPhone(Canvas& stage, int wide) {
    Phone::View page = phone.view();
    bool in = login == Chat::View::In;
    int x = (wide - 1080) / 2, y = 150;
    stage.rounded(x, y, 1080, 640, 24, BAR);
    text.draw(stage, x + 48, y + 36, "Log in to chat", 42, WHITE, true);
    if (page.address.empty()) text.draw(stage, x + 48, y + 130, "The page for your phone couldn't start. Close this and try again.", 28, WHITE);
    else {
        text.draw(stage, x + 48, y + 116, "1   On a phone or laptop on the same Wi-Fi, open this in the browser:", 28, QUIET);
        text.draw(stage, x + 92, y + 158, "http://" + page.address, 44, ACCENT, true);
        text.draw(stage, x + 48, y + 242, "2   Type this code there:", 28, QUIET);
        text.draw(stage, x + 92, y + 284, page.code.substr(0, 3) + " " + page.code.substr(3), 52, GOLD, true);
        text.draw(stage, x + 48, y + 376, "3   On destiny.gg, open your profile, then Developer, and make a login key.", 28, QUIET);
        text.draw(stage, x + 92, y + 416, "Paste it into the page that opened.", 28, QUIET);
    }
    std::string state = in ? "Logged in as " + me + "." : login == Chat::View::Checking ? "Checking the key..." : login == Chat::View::Refused ? "DGG didn't accept that key. Try again." :
        chatReady ? (page.joined ? "Connected. Waiting for your key..." : "Waiting for your phone or laptop...") : "Connecting to chat...";
    text.draw(stage, x + 48, y + 500, state, 30, in ? GREEN : WHITE, true);
    text.draw(stage, x + 48, y + 572, "○ Close", 24, QUIET);
}

/** Lets in DGG on a phone, so that it can choose what plays here. */
void App::drawRemote(Canvas& stage, int wide) {
    Phone::View page = phone.view();
    int x = (wide - 1080) / 2, y = 150;
    stage.rounded(x, y, 1080, 640, 24, BAR);
    text.draw(stage, x + 48, y + 36, "Play from your phone", 42, WHITE, true);
    if (page.address.empty()) text.draw(stage, x + 48, y + 130, "The PS5 couldn't get ready for your phone. Close this and try again.", 28, WHITE);
    else {
        text.draw(stage, x + 48, y + 116, "1   In DGG for Android on the same Wi-Fi, open You, then Play on PS5.", 28, QUIET);
        text.draw(stage, x + 48, y + 176, "2   Type this address there:", 28, QUIET);
        text.draw(stage, x + 92, y + 216, page.address.substr(0, page.address.find(':')), 48, ACCENT, true);
        text.draw(stage, x + 48, y + 300, "3   And this code:", 28, QUIET);
        text.draw(stage, x + 92, y + 340, page.code.substr(0, 3) + " " + page.code.substr(3), 52, GOLD, true);
    }
    const bool any = phone.paired();
    text.draw(stage, x + 48, y + 440, page.joined ? "Connected. Now choose something on your phone." : any ? "A phone is connected already. You can add another." : "Waiting for your phone...", 30, page.joined ? GREEN : WHITE, true);
    text.draw(stage, x + 48, y + 500, "It can only choose what plays, and only while DGG is open here.", 26, QUIET);
    text.draw(stage, x + 48, y + 572, any ? "○ Close     △ Forget all phones" : "○ Close", 24, QUIET);
}

/** A small card in the corner, a notice, and the question to close. */
void App::drawNotices(Canvas& stage, int wide) {
    int under = 48;
    if (popup.until) {
        const int room = 560;
        int body = popup.message ? column.block(stage, *popup.message, 0, 0, room, 4, 27, false) + 10 : 0, tall = 64 + body, x = wide - room - 48 - 32, y = 32;
        stage.rounded(x, y, room + 48, tall, 18, RAISED);
        stage.rounded(x, y, 8, tall, 4, ACCENT);
        text.draw(stage, x + 24, y + 14, text.fit(popup.title, 24, room, true), 24, GOLD, true);
        if (popup.message) column.block(stage, *popup.message, x + 24, y + 54, room, 4, 27);
        // A notice goes below it.
        under = y + tall + 16;
    }
    if (!notice.empty() && !hadAsking) {
        const int size = fitting(notice, 30, wide - 112), long_ = text.width(notice, size, true), x = (wide - long_) / 2, y = under;
        stage.rounded(x - 32, y, long_ + 64, 76, 22, RAISED);
        text.draw(stage, x, y + 16 + (30 - size) / 2, notice, size, WHITE, true);
    }
    if (hadAsking) {
        std::string ask = "Press Options again to close DGG";
        int long_ = text.width(ask, 34, true), x = (W - long_) / 2;
        canvas.rounded(x - 40, 60, long_ + 80, 88, 24, RAISED);
        text.draw(canvas, x, 80, ask, 34, WHITE, true);
    }
}
