// DGG for PS5: Destiny's stream and others from Kick, Twitch, YouTube, linkers.ooo and AngelThump, with the live chat beside it.
#include <SDL2/SDL.h>
#include <SDL2/SDL_main.h>
#include <sys/stat.h>
#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <cmath>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include "chat.h"
#include "emotes.h"
#include "json.h"
#include "keyboard.h"
#include "net.h"
#include "phone.h"
#include "player.h"
#include "streams.h"
#include "text.h"
#include "thumbs.h"
extern "C" {
#include <libavutil/frame.h>
}

#ifdef __PROSPERO__
extern "C" int sceSystemServicePowerTick(void);
extern "C" int sceSystemServiceLoadExec(const char*, const char**);
#endif

// A test copy can be built to close by itself after this many seconds.
#ifndef DGG_LIMIT
#define DGG_LIMIT 0
#endif
// A test copy can also press buttons by itself, the same way as DGG_KEYS.
#ifndef DGG_SCRIPT
#define DGG_SCRIPT nullptr
#endif
#ifndef DGG_CHANNEL
#define DGG_CHANNEL "destiny"
#endif

static const int W = 1920, H = 1080, MOST_SIDE = 576;
static const Colour BACK{0x0B, 0x0D, 0x12}, BAR{0x11, 0x14, 0x1C}, CARD{0x17, 0x1B, 0x25}, RAISED{0x22, 0x28, 0x36}, WHITE{0xE9, 0xED, 0xF5},
    QUIET{0x98, 0xA2, 0xB6}, ACCENT{0x5C, 0xB0, 0xFF}, LIVE{0xE5, 0x38, 0x3B}, MINE{0x1B, 0x2A, 0x3D}, GREEN{0x8B, 0xC3, 0x4A}, GOLD{0xF2, 0xC1, 0x4E};

static std::string small(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}

static std::string grouped(int number) {
    std::string s = std::to_string(number);
    for (int i = int(s.size()) - 3; i > 0; i -= 3) s.insert(size_t(i), ",");
    return s;
}

// ---- The chat column ------------------------------------------------------------------------

struct Piece { std::string text; Colour colour; bool bold; int x; const Emote* emote = nullptr; bool badge = false; };
using Line = std::vector<Piece>;

/** Tells one pinned message from another. Letters and digits only, so it can be kept like the settings. */
static std::string pinMark(const Message& m) {
    unsigned long long mark = 1469598103934665603ull;
    for (char c : m.nick + "\n" + m.text) mark = (mark ^ uint8_t(c)) * 1099511628211ull;
    char out[40];
    std::snprintf(out, sizeof out, "dgghiddenpinv1%016llx", mark);
    return out;
}

/** The colours of the rainbow, from 0 to 1, as bright as the site has them. */
static Colour rainbow(double part) {
    auto one = [&](double shift) {
        double at = std::fmod(part * 6 + shift, 6);
        return uint8_t(255 * (0.3 + 0.7 * std::max(0.0, std::min(1.0, std::min(at, 4 - at)))));
    };
    return {one(2), one(0), one(4)};
}

class ChatColumn {
public:
    ChatColumn(Text& text, Emotes& emotes) : text(text), emotes(emotes) {}
    /** Whether an emote on screen is still playing. */
    bool moving = false;
    /** How big the letters are. */
    int size = 25;
    /** Whether every emote keeps playing, not only those in the chosen message. */
    bool always = false;
    /** The pinned message that isn't shown, as pinMark gives it. */
    std::string hidden;
    /** Whether rude words are shown as stars. */
    bool censor = false;
    /** Words that make a message stand out, and people, in small letters. */
    std::vector<std::string> words;
    std::unordered_set<std::string> people;
    /** Whether a message stands out: it has our name or one of those words, or is by one of those people. */
    bool lit(const Message& m) const {
        if (m.kind != Message::Said || m.nick == me) return false;
        if (Chat::mentions(m.text, me) || (m.combo == 1 && people.count(small(m.nick)))) return true;
        return std::any_of(words.begin(), words.end(), [&](const std::string& word) { return Chat::mentions(m.text, word); });
    }
    /** The running poll, shown instead of the pinned message. */
    std::shared_ptr<const Poll> poll;

    void update(Chat::View&& fresh) {
        // While chat reconnects it doesn't say who we are, but that hasn't changed.
        if (!fresh.me.empty() || fresh.login == Chat::View::Out || fresh.login == Chat::View::Refused) me = fresh.me;
        // While reading back, the messages stay put and new ones wait.
        if (scroll > 0 || picked) {
            waiting = std::move(fresh);
            hasWaiting = true;
        } else view = std::move(fresh);
    }
    void move(int by) {
        scroll = std::max(0, std::min(scroll + by, longest));
        if (scroll == 0 && !picked) newest();
    }

    /** Chooses a message to answer: the newest at first, then further up or down. False if there is none. */
    bool pick(int by) {
        const auto& all = view.messages;
        int at = int(all.size());
        if (picked) for (size_t i = 0; i < all.size(); i++) if (all[i]->id == picked->id) at = int(i);
        for (int i = at + by; i >= 0 && i < int(all.size()); i += by) if (all[size_t(i)]->kind == Message::Said && !all[size_t(i)]->nick.empty()) {
            if (!picked || picked->id != all[size_t(i)]->id) pickedAt = SDL_GetTicks();
            picked = all[size_t(i)];
            follow = true;
            return true;
        }
        return picked != nullptr;
    }
    std::shared_ptr<const Message> choice() const { return picked; }

    /** One message anywhere on the screen, at most [most] lines of it. Gives how tall it is. */
    int block(Canvas& to, const Message& message, int x, int y, int room, size_t most, int letters, bool paint = true) {
        std::vector<Line> lines;
        lay(message, letters, room, lines);
        if (lines.size() > most) lines.resize(most);
        if (paint) { int at = y; for (const Line& line : lines) { put(to, x, at, line, letters, 0, to.h, 1u << 30); at += height(line, letters); } }
        return height(lines, letters);
    }
    void newest() {
        scroll = 0;
        picked = nullptr;
        follow = false;
        if (hasWaiting) view = std::move(waiting);
        hasWaiting = false;
    }
    bool back() const { return scroll > 0; }

    void draw(Canvas& to, int left) {
        const int pad = 22, room = to.w - left - pad * 2;
        to.fill(left, 0, to.w - left, to.h, BAR);
        moving = false;
        const Uint32 now = SDL_GetTicks();
        // Forget the messages that are gone, but not those on screen: their emotes would start again.
        if (since.size() > 700 && !view.messages.empty()) {
            unsigned oldest = view.messages.front()->id;
            for (const auto& m : view.messages) oldest = std::min(oldest, m->id);
            for (auto at = since.begin(); at != since.end();) at = at->first < oldest ? since.erase(at) : std::next(at);
        }
        const Chat::View& latest = hasWaiting ? waiting : view;
        text.draw(to, left + pad, 24, "Chat", 30, WHITE, true);
        std::string people = latest.connected ? grouped(latest.people) + " people" : "Connecting...";
        text.draw(to, to.w - pad - text.width(people, 23), 30, people, 23, QUIET);
        int top = 80, bottom = to.h - (picked ? 124 : 24);
        to.fill(left, top - 2, to.w - left, 2, RAISED);
        if (poll) top += pollCard(to, left + 12, top + 12, to.w - left - 24) + 20;
        else if (latest.pinned && pinMark(*latest.pinned) != hidden) {
            std::vector<Line> lines;
            lay(*latest.pinned, size, room - 24, lines);
            const bool more = lines.size() > 4;
            if (more) lines.resize(4);
            int tall = height(lines, size) + 46 + (more ? 20 : 0);
            to.rounded(left + 12, top + 12, to.w - left - 24, tall, 12, RAISED);
            text.draw(to, left + pad + 4, top + 18, "PINNED", 17, GOLD, true);
            int y = top + 42;
            for (const Line& line : lines) { put(to, left + pad + 4, y, line, size, 0, to.h, 1u << 30); y += height(line, size); }
            if (more) text.draw(to, left + pad + 4, y - 8, "...", 24, QUIET, true);
            top += tall + 20;
        }
        if (view.messages.empty()) {
            text.draw(to, left + pad, top + 20, latest.connected ? "No messages yet" : "Joining chat...", size, QUIET);
            return;
        }
        // From the newest upwards, as far as the screen goes.
        const int gap = 9;
        int y = bottom + scroll;
        bool reachedTop = true;
        int pickTop = 0, pickTall = 0;
        std::vector<Line> lines;
        for (size_t i = view.messages.size(); i-- > 0;) {
            if (y < top && (!follow || pickTall)) { reachedTop = false; break; }
            lines.clear();
            const Message& message = *view.messages[i];
            lay(message, size, message.kind == Message::Special ? room - 16 : room, lines);
            const int label = message.spotlight.empty() ? 0 : 26;
            int tall = height(lines, size) + label;
            y -= tall;
            int x = left + pad;
            if (message.kind == Message::Special) {
                int a = std::max(top, y - 4), b = std::min(bottom, y + tall + 4);
                if (b > a) { to.fill(left + 12, a, to.w - left - 24, b - a, RAISED); to.fill(left + 12, a, 4, b - a, GOLD); }
                x += 8;
            } else if (picked && message.id == picked->id) {
                pickTop = y;
                pickTall = tall;
                int a = std::max(top, y - 4), b = std::min(bottom, y + tall + 4);
                if (b > a) { to.fill(left, a, to.w - left, b - a, RAISED); to.fill(left, a, 5, b - a, WHITE); }
            } else if (label) {
                int a = std::max(top, y - 4), b = std::min(bottom, y + tall + 4);
                if (b > a) { to.fill(left, a, to.w - left, b - a, RAISED); to.fill(left, a, 5, b - a, GOLD); }
            } else if (lit(message)) {
                int a = std::max(top, y - 4), b = std::min(bottom, y + tall + 4);
                if (b > a) { to.fill(left, a, to.w - left, b - a, MINE); to.fill(left, a, 5, b - a, ACCENT); }
            }
            // Emotes play from when the message came, and again when it changes.
            auto& seen = since[message.id];
            if (seen.first != message.change) seen = {message.change, now};
            int at = y + label;
            if (label) text.draw(to, x, y - 2, text.fit("Spotlighted by " + message.spotlight, 18, room, true), 18, GOLD, true, top, bottom);
            // The chosen message's emotes play from the start, for as long as it's chosen.
            const bool chosen = picked && message.id == picked->id;
            for (const Line& line : lines) { put(to, x, at, line, size, top, bottom, now - (chosen ? pickedAt : seen.second), chosen || always); at += height(line, size); }
            y -= gap;
        }
        longest = reachedTop ? std::max(0, scroll - (y + gap - top)) : scroll + 4000;
        if (scroll > longest) scroll = longest;
        if (follow) {
            follow = false;
            int off = pickTop < top + 8 ? top + 8 - pickTop : pickTop + pickTall > bottom - 8 ? bottom - 8 - pickTop - pickTall : 0;
            int next = std::max(0, std::min(scroll + off, longest));
            if (pickTall && next != scroll) { scroll = next; draw(to, left); return; }
        }
        if (picked) {
            to.fill(left, to.h - 108, to.w - left, 108, BAR);
            to.fill(left, to.h - 108, to.w - left, 2, RAISED);
            const bool one = picked->combo == 1;
            const std::string keys[2] = {one ? "✕ Reply   □ Whisper   △ Ignore" : "", one ? (this->people.count(small(picked->nick)) ? "R1 Stop highlighting   ○ Back" : "R1 Highlight   ○ Back") : "○ Back"};
            for (int i = 0; i < 2; i++) {
                int letters = 24;
                while (letters > 15 && text.width(keys[i], letters) > room) letters--;
                text.draw(to, left + (to.w - left - text.width(keys[i], letters)) / 2, to.h - 94 + i * 42 + (24 - letters) / 2, keys[i], letters, WHITE);
            }
            return;
        }
        if (scroll > 0) {
            std::string label = hasWaiting ? "New messages  ○" : "Newest  ○";
            int wide = text.width(label, 22, true) + 40, x = left + (to.w - left - wide) / 2;
            to.rounded(x, to.h - 76, wide, 48, 22, ACCENT);
            text.draw(to, x + 20, to.h - 67, label, 22, BACK, true);
        }
    }

private:
    /** Draws the poll and gives how tall it is. */
    int pollCard(Canvas& to, int x, int y, int wide) {
        const Poll& p = *poll;
        const int room = wide - 32, row = 50;
        Message asked;
        asked.kind = Message::Special;
        asked.text = p.question;
        int question = block(to, asked, x, y, room, 3, 24, false);
        size_t shown = std::min<size_t>(p.options.size(), 6);
        int tall = 48 + question + int(shown) * row + 48;
        to.rounded(x, y, wide, tall, 12, RAISED);
        text.draw(to, x + 16, y + 12, p.ended ? "POLL ENDED" : "POLL", 17, GOLD, true);
        long long left = std::max(0LL, (p.ends - Chat::clockNow() + 999) / 1000);
        std::string time = p.ended ? "" : std::to_string(left / 60) + ":" + (left % 60 < 10 ? "0" : "") + std::to_string(left % 60);
        text.draw(to, x + wide - 16 - text.width(time, 20, true), y + 10, time, 20, WHITE, true);
        block(to, asked, x + 16, y + 40, room, 3, 24);
        for (size_t i = 0; i < shown; i++) pollRow(to, p, i, x + 16, y + 48 + question + int(i) * row, room, row - 6, 22, false);
        std::string foot = grouped(p.total) + (p.total == 1 ? " vote" : " votes") + (p.ended ? "" : p.mine ? "   You voted" : p.canVote ? "   L1  Vote" : "");
        if (p.options.size() > shown) foot += "   +" + std::to_string(p.options.size() - shown) + " more";
        text.draw(to, x + 16, y + tall - 38, foot, 20, QUIET);
        return tall;
    }

public:
    /** One option of a poll with its share of the votes. */
    void pollRow(Canvas& to, const Poll& p, size_t i, int x, int y, int wide, int tall, int letters, bool on) {
        int part = p.hidden ? 0 : p.percent(i);
        to.rounded(x, y, wide, tall, 10, on ? ACCENT : BAR);
        if (part && !on) to.rounded(x, y, std::max(20, wide * part / 100), tall, 10, p.ended && int(i) == p.winner() ? Colour{0x4E, 0x6E, 0x32} : Colour{0x2C, 0x4A, 0x6E});
        std::string share = p.hidden ? "" : std::to_string(part) + "%";
        int at = y + (tall - Text::line(letters)) / 2, end = text.width(share, letters, true);
        text.draw(to, x + wide - 14 - end, at, share, letters, on ? BACK : WHITE, true);
        text.draw(to, x + 14, at, text.fit((p.mine == int(i) + 1 ? "✓ " : "") + p.options[i], letters, wide - end - 44), letters, on ? BACK : WHITE);
    }

private:
    static int height(const Line& line, int letters) {
        int most = Text::line(letters);
        for (const Piece& piece : line) if (piece.emote) most = std::max(most, piece.emote->h + (piece.badge ? 0 : 4));
        return most;
    }
    static int height(const std::vector<Line>& lines, int letters) {
        int total = 0;
        for (const Line& line : lines) total += height(line, letters);
        return total;
    }

    void put(Canvas& to, int x, int y, const Line& line, int size, int top, int bottom, Uint32 age, bool again = false) {
        int tall = height(line, size);
        for (const Piece& piece : line) {
            if (!piece.emote) { text.draw(to, x + piece.x, y + (tall - Text::line(size)) / 2, piece.text, size, piece.colour, piece.bold, top, bottom); continue; }
            int at = y + (tall - piece.emote->h) / 2;
            // Only what can be seen is fetched and played.
            if (at + piece.emote->h <= top || at >= bottom) continue;
            if (auto picture = emotes.picture(piece.emote)) to.stamp(picture->at(age, moving, again).data(), x + piece.x, at, piece.emote->w, piece.emote->h, top, bottom);
        }
    }

    /** Splits a message into lines that fit. */
    void lay(const Message& m, int size, int room, std::vector<Line>& lines) {
        int x = 0;
        lines.emplace_back();
        auto add = [&](const std::string& words, Colour colour, bool bold, bool pictures = false) {
            size_t at = 0;
            while (at < words.size()) {
                size_t end = words.find(' ', at);
                bool space = end != std::string::npos;
                std::string word = words.substr(at, space ? end - at + 1 : std::string::npos);
                at = space ? end + 1 : words.size();
                if (const Emote* emote = pictures ? emotes.find(space ? word.substr(0, word.size() - 1) : word) : nullptr) {
                    if (x > 0 && x + emote->w > room) { lines.emplace_back(); x = 0; }
                    lines.back().push_back({"", colour, bold, x, emote});
                    x += emote->w + text.width(" ", size);
                    continue;
                }
                if (censor && pictures) word = Chat::starred(word);
                int wide = text.width(space ? word.substr(0, word.size() - 1) : word, size, bold);
                if (x > 0 && x + wide > room) { lines.emplace_back(); x = 0; }
                // A word longer than a whole line, such as a link.
                while (x + wide > room) {
                    size_t cut = 0, next = 0;
                    int sofar = 0;
                    while (next < word.size()) {
                        size_t from = next;
                        Text::next(word, next);
                        sofar += text.width(word.substr(from, next - from), size, bold);
                        if (x + sofar > room) break;
                        cut = next;
                    }
                    if (!cut) cut = next;
                    if (cut >= word.size()) break;
                    lines.back().push_back({word.substr(0, cut), colour, bold, x});
                    word.erase(0, cut);
                    lines.emplace_back();
                    x = 0;
                    wide = text.width(word, size, bold);
                }
                int full = text.width(word, size, bold);
                Line& line = lines.back();
                bool joined = !line.empty() && !line.back().emote && line.back().bold == bold && !std::memcmp(&line.back().colour, &colour, sizeof colour);
                if (joined) line.back().text += word;
                else line.push_back({word, colour, bold, x});
                x += full;
            }
        };
        if (m.kind == Message::Notice) add(m.text, QUIET, false, true);
        else if (m.kind == Message::Special) add(m.text, WHITE, true, true);
        else if (m.nick.empty()) add(m.text, WHITE, false, true);
        else if (m.combo > 1) {
            add(m.text + " ", WHITE, false, true);
            add("x" + std::to_string(m.combo), GOLD, true);
        } else {
            const NameLook look = emotes.look(m.features);
            for (const Emote* badge : look.badges) {
                if (x > 0 && x + badge->w > room) { lines.emplace_back(); x = 0; }
                lines.back().push_back({"", WHITE, false, x, badge, true});
                x += badge->w + 5;
            }
            const std::string after = m.action ? " " : ": ";
            const int long_ = text.width(m.nick, size, true);
            if (look.rainbow && long_ <= room) {
                if (x > 0 && x + long_ > room) { lines.emplace_back(); x = 0; }
                const int from = x;
                for (size_t at = 0; at < m.nick.size();) {
                    size_t begin = at;
                    Text::next(m.nick, at);
                    std::string letter = m.nick.substr(begin, at - begin);
                    lines.back().push_back({letter, rainbow(double(x - from) / long_), true, x});
                    x += text.width(letter, size, true);
                }
                add(after, WHITE, true);
            } else add(m.nick + after, look.coloured ? Colour{look.r, look.g, look.b} : m.moderator && !look.known ? GOLD : m.subscriber && (!look.known || m.features.empty()) ? ACCENT : look.known ? WHITE : QUIET, true);
            add(m.text, m.text == "<message removed>" ? QUIET : m.green ? GREEN : WHITE, false, true);
        }
    }

    Text& text;
    Emotes& emotes;
    std::unordered_map<unsigned, std::pair<unsigned, Uint32>> since;
    Chat::View view, waiting;
    std::string me;
    std::shared_ptr<const Message> picked;
    Uint32 pickedAt = 0;
    bool hasWaiting = false, follow = false;
    int scroll = 0, longest = 0;
};

// ---- What the buttons do --------------------------------------------------------------------

enum Button { NONE = -1, CROSS = 0, CIRCLE = 1, SQUARE = 2, TRIANGLE = 3, TOUCH = 4, OPTIONS = 6, L1 = 9, R1 = 10, UP = 11, DOWN = 12, LEFT = 13, RIGHT = 14 };

/** A USB keyboard or the TV's own remote. */
static int fromKey(SDL_Keycode key) {
    switch (key) {
        case SDLK_RETURN: case SDLK_SPACE: case SDLK_AUDIOPLAY: return CROSS;
        case SDLK_BACKSPACE: case SDLK_AC_BACK: return CIRCLE;
        case SDLK_q: return SQUARE;
        case SDLK_c: case SDLK_TAB: return TRIANGLE;
        case SDLK_i: return TOUCH;
        case SDLK_w: return R1;
        case SDLK_m: return L1;
        case SDLK_ESCAPE: return OPTIONS;
        case SDLK_UP: return UP;
        case SDLK_DOWN: return DOWN;
        case SDLK_LEFT: return LEFT;
        case SDLK_RIGHT: return RIGHT;
        default: return NONE;
    }
}

static bool there(const std::string& path) {
    struct stat about;
    return stat(path.c_str(), &about) == 0;
}

// ---- What is remembered ---------------------------------------------------------------------

/** Where a small file of ours is kept, such as "login" with the login key. */
static std::vector<std::string> places(const std::string& folder, const char* name) {
#ifdef TILE
    return {std::string("/download0/") + name, folder + "/" + name};
#else
    return {folder + "/" + name};
#endif
}

static std::string recall(const std::string& folder, const char* name) {
    for (const std::string& place : places(folder, name)) if (FILE* f = std::fopen(place.c_str(), "r")) {
        char text[200] = "";
        size_t got = std::fread(text, 1, sizeof text - 1, f);
        std::fclose(f);
        if (Chat::plausible(std::string(text, got))) return std::string(text, got);
    }
    return "";
}

/** Nothing to keep means forgetting it. */
static bool keep(const std::string& folder, const char* name, const std::string& value) {
    for (const std::string& place : places(folder, name)) std::remove(place.c_str());
    if (value.empty()) return true;
    for (const std::string& place : places(folder, name)) {
        FILE* f = std::fopen(place.c_str(), "w");
        if (!f) continue;
        chmod(place.c_str(), 0600);
        bool good = std::fwrite(value.data(), 1, value.size(), f) == value.size();
        good = std::fclose(f) == 0 && good;
        if (good && recall(folder, name) == value) return true;
        std::remove(place.c_str());
    }
    return false;
}

/** A list of ours, one on each line: "ignored" and "people" with names, "words", and "favorites" with emotes. */
static std::vector<std::string> recallList(const std::string& folder, const char* list) {
    const bool names = !std::strcmp(list, "ignored") || !std::strcmp(list, "people");
    std::vector<std::string> found;
    for (const std::string& place : places(folder, list)) {
        std::ifstream in(place);
        for (std::string line; found.size() < 1000 && std::getline(in, line);) if (names ? Chat::isName(line) : !line.empty() && line.size() <= 100) found.push_back(line);
        if (!found.empty()) break;
    }
    return found;
}

static bool keepList(const std::string& folder, const char* list, const std::vector<std::string>& names) {
    std::string all;
    for (const std::string& name : names) all += name + "\n";
    for (const std::string& place : places(folder, list)) {
        // The old list stays until the new one is whole.
        const std::string fresh = place + ".new";
        FILE* f = std::fopen(fresh.c_str(), "w");
        if (!f) continue;
        bool good = std::fwrite(all.data(), 1, all.size(), f) == all.size();
        good = std::fclose(f) == 0 && good;
        if (good && std::rename(fresh.c_str(), place.c_str()) == 0) return true;
        std::remove(fresh.c_str());
    }
    return false;
}

/** How the user likes the screen. */
struct Look {
    int left = 0, width = 1, size = 1, popups = 1, always = 0, nsfw = 0, nsfl = 0, censor = 0;
    int side() const { return width == 0 ? 384 : width == 2 ? MOST_SIDE : 480; }
    int letters() const { return size == 0 ? 21 : size == 2 ? 31 : size == 3 ? 38 : 25; }
    /** Kept in the same way as the login, which allows only letters and digits. */
    std::string packed() const { return "dggsettingsv1" + std::to_string(left) + std::to_string(width) + std::to_string(size) + std::to_string(popups) + std::to_string(always) + std::to_string(nsfw) + std::to_string(nsfl) + std::to_string(censor); }
    static Look from(const std::string& kept) {
        Look look;
        // Older versions had fewer settings.
        if (kept.size() < 17 || kept.size() > 21 || kept.compare(0, 13, "dggsettingsv1")) return look;
        auto digit = [&](size_t i, int most, int usual) { int v = 13 + i < kept.size() ? kept[13 + i] - '0' : -1; return v >= 0 && v <= most ? v : usual; };
        look.left = digit(0, 1, 0); look.width = digit(1, 2, 1); look.size = digit(2, 3, 1); look.popups = digit(3, 1, 1); look.always = digit(4, 1, 0);
        look.nsfw = digit(5, 1, 0); look.nsfl = digit(6, 1, 0); look.censor = digit(7, 1, 0);
        return look;
    }
};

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

#ifdef DIAG
// A test copy that reports each start-up step, and where a crash happened.
#include <atomic>
#include <csetjmp>
#include <pthread.h>
extern "C" void diagImports(void);
extern "C" size_t memory_taken(void);
extern "C" int sceKernelAvailableFlexibleMemorySize(size_t*);
static void memoryLine() {
    size_t left = 0;
    sceKernelAvailableFlexibleMemorySize(&left);
    logLine("memory: %zu MB taken, %zu MB left", memory_taken() >> 20, left >> 20);
}
extern "C" void diagLine(const char* name, const void* linked, const void* looked) {
    logLine("import %s %p %p", name, linked, looked);
}
int main(int, char**);
static void crashed(int kind, siginfo_t* about, void* context) {
    auto base = reinterpret_cast<uintptr_t>(&main);
    logLine("CRASH signal %d at address %p, main is at %#lx", kind, about ? about->si_addr : nullptr, base);
    auto* words = static_cast<uintptr_t*>(context);
    for (int i = 0; context && i < 64; i++) if (words[i]) logLine("  context %d: %#lx", i, words[i]);
    _Exit(1);
}
extern pthread_t diagThread;
extern std::atomic<bool> diagInside;
/** Runs on a stuck thread: lists where it is and which calls led there. */
static void whereabouts(int, siginfo_t*, void* context) {
    auto* words = static_cast<uintptr_t*>(context);
    logLine("STUCK at %#lx, main is at %#lx", words[28], reinterpret_cast<uintptr_t>(&main));
    uintptr_t frame = words[17];
    for (int i = 0; i < 24 && frame > 0x10000 && frame % 8 == 0; i++) {
        auto* here = reinterpret_cast<uintptr_t*>(frame);
        if (!here[1]) break;
        logLine("  from %#lx", here[1]);
        if (here[0] <= frame || here[0] - frame > 0x100000) break;
        frame = here[0];
    }
}
#define STEP(name) (logLine("step: %s", name), memoryLine())
#else
#define STEP(name)
#endif

int main(int argc, char** argv) {
    // The app's own folder: given by the launcher, where we were started, or the usual place.
    // Some launchers put it first in the list and others second.
    std::string folder = ".";
    auto complete = [&] { return there(folder + "/assets/NotoSans-Regular.ttf"); };
    for (int i = 0; i < argc && i < 2 && !complete(); i++) {
        folder = argv[i] ? argv[i] : ".";
        size_t slash = folder.rfind('/');
        if (!complete() && slash != std::string::npos) folder.erase(slash);
    }
    for (const char* usual : {".", "/app0", "/data/homebrew/DGG", "/mnt/usb0/homebrew/DGG", "/mnt/usb1/homebrew/DGG"})
        if (!complete()) folder = usual;
    // A tile app may not be allowed to write in its own folder.
    if (!logOpen(folder + "/dgg.log")) logOpen("/download0/dgg.log");
    logLine("DGG 1.10 starting");
    std::string assets = folder + "/assets";
    logLine("Running from %s", folder.c_str());
#ifdef DIAG
    diagImports();
    logLine("imports listed");
    struct sigaction watch{};
    watch.sa_sigaction = crashed;
    watch.sa_flags = SA_SIGINFO;
    for (int kind : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGSYS, SIGABRT}) sigaction(kind, &watch, nullptr);
    watch.sa_sigaction = whereabouts;
    sigaction(SIGUSR1, &watch, nullptr);
    STEP("crash report on");
#endif
    // A dropped connection must not close the app.
    std::signal(SIGPIPE, SIG_IGN);

    STEP("hints");
    SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0");
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    STEP("screen");
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        logLine("No screen: %s", SDL_GetError());
        return 1;
    }
    STEP("sound");
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) logLine("No sound: %s", SDL_GetError());
    STEP("controller");
    if (SDL_InitSubSystem(SDL_INIT_JOYSTICK) != 0) logLine("No controller: %s", SDL_GetError());
    STEP("window");
    SDL_Window* window = SDL_CreateWindow("DGG", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, W, H, 0);
    SDL_Surface* screen = window ? SDL_GetWindowSurface(window) : nullptr;
    SDL_Surface* page = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_ABGR8888);
    if (!screen || !page) {
        logLine("No screen: %s", SDL_GetError());
        return 1;
    }
    SDL_SetSurfaceBlendMode(page, SDL_BLENDMODE_NONE);
    SDL_ShowCursor(SDL_DISABLE);
    logLine("Screen %dx%d", screen->w, screen->h);
    Canvas canvas{static_cast<uint8_t*>(page->pixels), W, H, page->pitch};
    std::vector<uint8_t> columnDots(size_t(MOST_SIDE) * H * 4);

    STEP("fonts");
    Text text;
    if (!text.start(assets)) {
        logLine("The assets folder is missing beside the app");
        return 1;
    }
    STEP("network");
    netStart(assets);
    Player player;
    Streams streams(player);
    Chat chat;
    const char* channel = std::getenv("DGG_CHANNEL");
    const char* shot = std::getenv("DGG_SHOT");
    const char* script = std::getenv("DGG_KEYS");
    if (!script) script = DGG_SCRIPT;
    unsigned seconds = std::getenv("DGG_SECONDS") ? unsigned(std::atoi(std::getenv("DGG_SECONDS"))) : DGG_LIMIT;
    STEP("player");
    player.start(assets);
    STEP("chat");
    Emotes emotes;
    // Until the list of emotes arrives, any single word counts.
    chat.isEmote = [&](const std::string& word) { return !emotes.version() || emotes.find(word); };
    for (const std::string& name : recallList(folder, "ignored")) chat.ignore(name, true);
    std::string savedKey = recall(folder, "login");
    if (!savedKey.empty()) chat.login(savedKey);
#ifndef __PROSPERO__
    // Tests can use a made-up chat from a file, with the second and then the line. The real chat is then left alone.
    std::vector<std::pair<int, std::string>> made;
    if (const char* file = std::getenv("DGG_LINES")) {
        std::ifstream in(file);
        for (std::string line; std::getline(in, line);) made.push_back({std::atoi(line.c_str()), line.substr(line.find(' ') + 1)});
    } else
#endif
    chat.start();
    Thumbs thumbs;
    thumbs.start();
    emotes.start();
    Phone phone;
    std::mutex freshLock;
    std::string freshKey;
    std::atomic<int> loginNow{Chat::View::Out};
    phone.onKey = [&](const std::string& key) -> std::string {
        if (!Chat::plausible(key)) return "That doesn't look like a login key. Copy the whole key and nothing else.";
        std::lock_guard<std::mutex> hold(freshLock);
        freshKey = key;
        chat.login(key);
        loginNow = Chat::View::Checking;
        return "";
    };
    phone.onState = [&]() -> std::string {
        const int now = loginNow;
        return now == Chat::View::In ? "in" : now == Chat::View::Checking ? "checking" : now == Chat::View::Refused ? "refused" : "out";
    };
    // Version 1.6 and before kept a secret for devices that could chat.
    keep(folder, "phone", "");
    STEP("streams");
    streams.start(channel ? channel : DGG_CHANNEL);

    STEP("loop");
    ChatColumn column(text, emotes);
    Look look = Look::from(recall(folder, "settings"));
    column.size = look.letters();
    column.always = look.always;
    column.censor = look.censor;
    chat.filter(look.nsfw, look.nsfl);
    // What was starred and what should stand out.
    std::vector<std::string> favorites = recallList(folder, "favorites"), words = recallList(folder, "words"), litPeople = recallList(folder, "people"), stars;
    auto relight = [&] {
        column.words = words;
        column.people.clear();
        for (const std::string& nick : litPeople) column.people.insert(small(nick));
    };
    relight();
    column.hidden = recall(folder, "hidden");
    Streams::View show;
    unsigned chatVersion = 0, showVersion = 0;
    bool chatOn = true, paused = false, running = true, again = true, columnAgain = true, wasWaiting = false;
    Uint32 infoUntil = SDL_GetTicks() + 8000, quitUntil = 0, held = 0, tick = 0, report = SDL_GetTicks(), scrolledAt = 0;
    int direction = 0, stick = 0, lean = 0;
    std::shared_ptr<Picture> last;
    enum Panel { NOTHING, QUALITY, WRITING, PHONE, MENU, STREAMS, PICKING, MENTIONS, TALKS, TALK, SETTINGS, VOTING, PINNED, IGNORED, EMOTES, PEOPLE, PERSON, LIT } panel = NOTHING;
    int choice = 0;
    Panel menuOn = NOTHING;
    Keyboard keyboard;
    std::string sentLast, notice, me;
    bool chatReady = false;
    Chat::View::Login login = Chat::View::Out;
    Uint32 noticeUntil = 0, columnDrawn = 0;
    unsigned emotesDrawn = 0, offeredEmotes = 0;
    std::string offeredFor;
    // Whispers: who the keyboard is writing to, or empty for chat, and what was begun for each.
    std::string whisperTo, talkWith, chatDraft;
    std::map<std::string, std::string> whisperDrafts;
    std::vector<Talk> talks;
    unsigned talksVersion = 0, thumbsDrawn = 0, listDrawn = 0, mentionsKnown = 0, mentionsRead = 0, troublesKnown = 0, whispersKnown = 0;
    std::vector<std::shared_ptr<const Message>> mentions;
    std::vector<Channel> channels;
    std::shared_ptr<const Poll> poll;
    std::shared_ptr<const Message> pinned;
    long long pollSecond = -1;
    Uint32 loginSeen = 0;
    // Ignoring takes two presses.
    std::vector<std::string> ignored;
    std::string sureOf;
    Uint32 sureUntil = 0;
    unsigned ignoredKnown = 0;
    chat.ignoring(ignoredKnown, ignored);
    // The list of emotes: what is searched for, and where a chosen one goes.
    Keyboard finder;
    finder.finding = true;
    std::vector<const Emote*> grid;
    std::string gridFor, listFor;
    bool seeking = false, listFromKeys = false, listMoving = false;
    unsigned gridEmotes = 0;
    int gridColumns = 6, gridRows = 6;
    Uint32 gridDrawn = 0;
    // Who is in chat, and the one that was chosen.
    std::vector<Present> crowd;
    std::string crowdFor;
    Uint32 crowdAt = 0;
    Present person;
    int crowdRows = 10;
    // A small card in the corner.
    struct { std::string title; std::shared_ptr<const Message> message; Uint32 until = 0; } popup;
    const Uint32 began = SDL_GetTicks();

    auto tell = [&](const std::string& words) { notice = words; noticeUntil = SDL_GetTicks() + 5000; again = true; };
    auto spread = [&] {
        player.space(chatOn ? W - look.side() : W, chatOn ? (W - look.side()) * 9 / 16 : H);
        again = columnAgain = true;
    };
    auto showPanel = [&](Panel next) {
        if ((next == PHONE) != (panel == PHONE)) phone.panel(next == PHONE);
        if (panel == WRITING && next != WRITING && !whisperTo.empty()) {
            // What was meant for one person must never be left where chat's words go.
            whisperDrafts[whisperTo] = keyboard.words;
            keyboard.words = chatDraft;
            chatDraft.clear();
            whisperTo.clear();
        }
        if (panel == PICKING && next != PICKING) { column.newest(); columnAgain = true; }
        if (next != panel) { choice = 0; menuOn = NOTHING; seeking = false; }
        panel = next;
        if (next == WRITING) offeredFor = "\x01";
        else if (!offeredFor.empty()) { offeredFor.clear(); keyboard.offer({}); }
        if ((next == WRITING || next == PICKING) && !chatOn) { chatOn = true; spread(); }
        if (next == MENTIONS) mentionsRead = mentionsKnown;
        if (next == TALK) chat.read(talkWith);
        if (next == STREAMS) channels = streams.list();
        again = true;
    };
    // Opens the keyboard for a whisper.
    auto whisper = [&](const std::string& nick) {
        if (login != Chat::View::In) { showPanel(PHONE); return; }
        showPanel(WRITING);
        chatDraft = keyboard.words;
        keyboard.words = whisperDrafts[nick];
        whisperTo = nick;
    };
    // Opens the keyboard with someone's name in it.
    auto answer = [&](const std::string& nick) {
        if (login != Chat::View::In) { showPanel(PHONE); return; }
        showPanel(WRITING);
        if (keyboard.words.compare(0, nick.size() + 1, nick + " ")) keyboard.words = nick + " " + keyboard.words;
    };
    auto unread = [&] { int n = 0; for (const Talk& t : talks) n += t.unread; return n; };
    // The size at which words fit, at most [size].
    auto fitting = [&](const std::string& words, int size, int room) {
        while (size > 18 && text.width(words, size, true) > room) size--;
        return size;
    };
    // What the menu offers right now.
    auto menu = [&] {
        std::vector<std::pair<Panel, std::string>> all;
        auto fresh = [](unsigned n) { return n ? "   " + std::to_string(n) + " new" : std::string(); };
        if (poll && !poll->ended) all.push_back({VOTING, "Vote in the poll"});
        if (pinned) all.push_back({PINNED, "Read or hide the pinned message"});
        all.push_back({STREAMS, "What chat is watching"});
        all.push_back({PICKING, "Reply to a message"});
        all.push_back({MENTIONS, "Messages with your name" + fresh(mentionsKnown - mentionsRead)});
        all.push_back({TALKS, "Whispers" + fresh(unsigned(unread()))});
        all.push_back({EMOTES, "Emotes"});
        all.push_back({PEOPLE, "Who's in chat"});
        all.push_back({LIT, "Highlighted words and people"});
        if (!ignored.empty()) all.push_back({IGNORED, "Ignored people   " + std::to_string(ignored.size())});
        all.push_back({SETTINGS, "Chat settings"});
        all.push_back({QUALITY, "Picture quality"});
        if (login != Chat::View::In) all.push_back({PHONE, "Log in"});
        return all;
    };
    // The chosen item stays chosen when a poll or a pinned message adds one above it.
    auto keepMenu = [&] {
        const auto items = menu();
        for (size_t i = 0; i < items.size(); i++) if (items[i].first == menuOn) { choice = int(i); return; }
        choice = std::min(choice, int(items.size()) - 1);
        menuOn = items[size_t(choice)].first;
    };
    auto openQuality = [&] {
        if (paused || !show.live || show.sizes.empty()) { showPanel(NOTHING); tell("There's nothing playing to change the quality of"); return; }
        showPanel(QUALITY);
        choice = int(std::find(show.sizes.begin(), show.sizes.end(), show.height) - show.sizes.begin()) % int(show.sizes.size());
    };
    auto openStreams = [&] {
        showPanel(STREAMS);
        for (size_t i = 0; i < channels.size(); i++) if (channels[i].same(show.platform, show.channel)) choice = int(i);
    };
    auto openPicking = [&] {
        showPanel(PICKING);
        if (!column.pick(-1)) { showPanel(NOTHING); tell("There are no messages to answer yet"); }
        columnAgain = true;
    };

    auto openEmotes = [&](bool fromKeys) {
        // A whisper's words must come back to the whisper, and chat's to chat.
        listFor = fromKeys ? whisperTo : "";
        listFromKeys = fromKeys;
        showPanel(EMOTES);
        finder.words.clear();
        finder.hint = "Any part of the name";
        finder.about = "The emotes above change as you type";
        finder.back = "the emotes";
        gridFor = "\x01";
    };
    // Starts at the top, or at [on] when coming back from them.
    auto openPeople = [&](const std::string& on) {
        const std::string search = on.empty() ? "" : finder.words;
        showPanel(PEOPLE);
        finder.words = crowdFor = search;
        finder.hint = "Any part of a name";
        finder.about = "The names above change as you type";
        finder.back = "the names";
        crowd = chat.everyone(search);
        crowdAt = SDL_GetTicks();
        for (size_t i = 0; i < crowd.size(); i++) if (crowd[i].nick == on) choice = int(i);
    };
    // Makes someone's messages stand out, or stops it.
    auto highlight = [&](const std::string& nick) {
        auto found = std::find_if(litPeople.begin(), litPeople.end(), [&](const std::string& one) { return small(one) == small(nick); });
        const bool on = found == litPeople.end();
        if (on && litPeople.size() >= 500) { tell("That's too many people. Take someone off first."); return; }
        if (on) litPeople.push_back(nick); else litPeople.erase(found);
        relight();
        columnAgain = true;
        const bool kept = keepList(folder, "people", litPeople);
        tell((on ? "Highlighting " : "No longer highlighting ") + nick + (kept ? "" : ", but only until DGG closes"));
    };
    auto addWord = [&] {
        std::string word = finder.words;
        word.erase(0, std::min(word.find_first_not_of(' '), word.size()));
        while (!word.empty() && word.back() == ' ') word.pop_back();
        finder.words.clear();
        seeking = false;
        if (word.empty()) return;
        if (word.size() > 60 || words.size() >= 100) { tell(word.size() > 60 ? "That's too long to highlight" : "That's too many words. Take one off first."); return; }
        if (std::any_of(words.begin(), words.end(), [&](const std::string& one) { return small(one) == small(word); })) { tell("That one is already highlighted"); return; }
        words.push_back(word);
        relight();
        columnAgain = true;
        const bool kept = keepList(folder, "words", words);
        tell("Highlighting \"" + word + "\"" + (kept ? "" : ", but only until DGG closes"));
    };
    // What can be done with the chosen person.
    enum Deed { MENTION, WHISPER_THEM, LIGHT, IGNORE };
    auto deeds = [&] {
        std::vector<std::pair<Deed, std::string>> all{{MENTION, "Mention in chat"}};
        if (small(person.nick) == small(me)) return all;
        all.push_back({WHISPER_THEM, "Write a whisper"});
        all.push_back({LIGHT, column.people.count(small(person.nick)) ? "Stop highlighting" : "Highlight their messages"});
        const bool off = std::any_of(ignored.begin(), ignored.end(), [&](const std::string& one) { return small(one) == small(person.nick); });
        if (off || std::string(Chat::groupName(person.group)) != "Bots") all.push_back({IGNORE, off ? "Stop ignoring" : "Ignore"});
        return all;
    };
    // Back to where the words are, with [name] added if there is one.
    auto closeEmotes = [&](const std::string& name) {
        if (name.empty() && !listFromKeys) { showPanel(NOTHING); return; }
        if (login != Chat::View::In) { showPanel(PHONE); return; }
        if (listFor.empty()) showPanel(WRITING); else whisper(listFor);
        if (name.empty()) return;
        const std::string more = (keyboard.words.empty() || keyboard.words.back() == ' ' ? "" : " ") + name + " ";
        if (keyboard.words.size() + more.size() > 512) tell("Your message is too long for that emote");
        else keyboard.write(more);
    };
    auto ignoreThem = [&](const std::string& nick) {
        const Uint32 now = SDL_GetTicks();
        if (sureOf != nick || now >= sureUntil) {
            sureOf = nick;
            sureUntil = now + 5000;
            tell("Press △ again to ignore " + nick);
            return;
        }
        sureOf.clear();
        const std::string wrong = chat.ignore(nick, true);
        showPanel(NOTHING);
        tell(wrong.empty() ? "You're ignoring " + nick + ". The menu can undo it." : wrong);
    };

    // The buttons while a menu, the keyboard or the phone panel is open.
    auto pressPanel = [&](int button) {
        if ((panel == EMOTES || panel == PEOPLE || panel == LIT) && button != OPTIONS && (seeking || panel != LIT)) {
            if (seeking) switch (button) {
                case UP: finder.move(0, -1); break;
                case DOWN: finder.move(0, 1); break;
                case LEFT: finder.move(-1, 0); break;
                case RIGHT: finder.move(1, 0); break;
                case SQUARE: finder.remove(); break;
                case L1: finder.capital(); break;
                case CROSS: if (finder.press() != Keyboard::Send) break; if (panel == LIT) addWord(); seeking = false; break;
                case CIRCLE: case TRIANGLE: seeking = false; if (panel == LIT) finder.words.clear(); break;
            }
            else if (panel == PEOPLE) {
                const int count = int(crowd.size());
                auto to = [&](int next) { choice = std::max(0, std::min(next, count - 1)); };
                switch (button) {
                    case UP: to(choice - 1); break;
                    case DOWN: to(choice + 1); break;
                    case L1: to(choice - crowdRows); break;
                    case R1: to(choice + crowdRows); break;
                    case TRIANGLE: seeking = true; break;
                    case CROSS: if (choice < count) { person = crowd[size_t(choice)]; showPanel(PERSON); } break;
                    case CIRCLE: showPanel(NOTHING); break;
                }
            }
            else {
                const int count = int(grid.size()), page = gridColumns * gridRows;
                auto to = [&](int next) { if (next >= 0 && next < count) choice = next; };
                switch (button) {
                    case LEFT: to(choice - 1); break;
                    case RIGHT: to(choice + 1); break;
                    case UP: to(choice - gridColumns); break;
                    // The last row may be short.
                    case DOWN: if (count && choice / gridColumns < (count - 1) / gridColumns) to(std::min(choice + gridColumns, count - 1)); break;
                    case L1: to(std::max(0, choice - page)); break;
                    case R1: to(std::min(count - 1, choice + page)); break;
                    case TRIANGLE: seeking = true; break;
                    case SQUARE:
                        if (choice < count) {
                            const std::string& name = grid[size_t(choice)]->name;
                            auto found = std::find(favorites.begin(), favorites.end(), name);
                            if (found == favorites.end()) favorites.push_back(name); else favorites.erase(found);
                            if (!keepList(folder, "favorites", favorites)) tell("Your favorites are remembered only until DGG closes");
                        }
                        break;
                    case CROSS: if (choice < count) closeEmotes(grid[size_t(choice)]->name); break;
                    case CIRCLE: closeEmotes(""); break;
                }
            }
            return;
        }
        if (panel == PERSON && button == CIRCLE) { openPeople(person.nick); return; }
        if (button == CIRCLE || button == OPTIONS) {
            showPanel(button == CIRCLE && panel == TALK ? TALKS : button == CIRCLE && panel == WRITING && !whisperTo.empty() && talkWith == whisperTo ? TALK : NOTHING);
            return;
        }
        auto turn = [&](int count) { if (count && (button == UP || button == DOWN)) choice = (choice + (button == UP ? -1 : 1) + count) % count; };
        if (panel == MENU) {
            keepMenu();
            const auto items = menu();
            turn(int(items.size()));
            menuOn = items[size_t(choice) % items.size()].first;
            if (button == L1) showPanel(NOTHING);
            else if (button == CROSS) switch (Panel to = items[size_t(choice) % items.size()].first; to) {
                case QUALITY: openQuality(); break;
                case STREAMS: openStreams(); break;
                case PICKING: openPicking(); break;
                case EMOTES: openEmotes(false); break;
                case PEOPLE: openPeople(""); break;
                default: showPanel(to);
            }
            return;
        }
        if (panel == STREAMS) {
            turn(int(channels.size()));
            if (button == LEFT || button == RIGHT || button == L1) showPanel(NOTHING);
            else if (button == CROSS && size_t(choice) < channels.size()) {
                const Channel to = channels[size_t(choice)];
                if (!to.playable()) { tell("DGG can't play " + Channel::siteName(to.platform) + " streams yet"); return; }
                paused = false;
                streams.choose(to);
                infoUntil = SDL_GetTicks() + 6000;
                showPanel(NOTHING);
            }
            return;
        }
        if (panel == PICKING) {
            auto who = column.choice();
            if (button == UP || button == DOWN) { column.pick(button == UP ? -1 : 1); columnAgain = true; }
            else if (button == CROSS && who && who->combo == 1) answer(who->nick);
            else if (button == SQUARE && who && who->combo == 1) { talkWith.clear(); whisper(who->nick); }
            else if (button == TRIANGLE && who && who->combo == 1) ignoreThem(who->nick);
            else if (button == R1 && who && who->combo == 1) highlight(who->nick);
            return;
        }
        if (panel == PERSON) {
            const auto all = deeds();
            turn(int(all.size()));
            if (button == L1) showPanel(NOTHING);
            else if (button == CROSS) switch (all[size_t(choice) % all.size()].first) {
                case MENTION: answer(person.nick); break;
                case WHISPER_THEM: talkWith.clear(); whisper(person.nick); break;
                case LIGHT: highlight(person.nick); break;
                case IGNORE: {
                    const bool on = all[size_t(choice)].second == "Ignore";
                    const std::string wrong = chat.ignore(person.nick, on);
                    tell(!wrong.empty() ? wrong : (on ? "You're ignoring " : "You're no longer ignoring ") + person.nick);
                }
            }
            return;
        }
        if (panel == LIT) {
            const int all = 1 + int(words.size() + litPeople.size());
            turn(all);
            if (button == L1) showPanel(NOTHING);
            else if (button == CROSS && choice == 0) {
                finder.words.clear();
                finder.hint = "A word, or a few";
                finder.about = "Messages with it will stand out in chat";
                finder.back = "the list";
                seeking = true;
            } else if (button == CROSS && choice < all) {
                const size_t at = size_t(choice) - 1;
                if (at >= words.size()) highlight(std::string(litPeople[at - words.size()]));
                else {
                    const std::string word = words[at];
                    words.erase(words.begin() + long(at));
                    relight();
                    columnAgain = true;
                    const bool kept = keepList(folder, "words", words);
                    tell("No longer highlighting \"" + word + "\"" + (kept ? "" : ", but only until DGG closes"));
                }
                choice = std::min(choice, int(words.size() + litPeople.size()));
            }
            return;
        }
        if (panel == IGNORED) {
            turn(int(ignored.size()));
            if (button == L1) showPanel(NOTHING);
            else if (button == CROSS && size_t(choice) < ignored.size()) {
                const std::string nick = ignored[size_t(choice)], wrong = chat.ignore(nick, false);
                tell(wrong.empty() ? "You're no longer ignoring " + nick : wrong);
            }
            return;
        }
        if (panel == MENTIONS) {
            turn(int(mentions.size()));
            if (button == L1) showPanel(NOTHING);
            else if (button == CROSS && size_t(choice) < mentions.size()) answer(mentions[mentions.size() - 1 - size_t(choice)]->nick);
            return;
        }
        if (panel == TALKS) {
            turn(int(talks.size()));
            if (button == L1) showPanel(NOTHING);
            else if (button == CROSS && size_t(choice) < talks.size()) { talkWith = talks[size_t(choice)].nick; showPanel(TALK); }
            return;
        }
        if (panel == PINNED) {
            if (button == CROSS && pinned) {
                const bool hide = pinMark(*pinned) != column.hidden;
                column.hidden = hide ? pinMark(*pinned) : "";
                const bool kept = keep(folder, "hidden", column.hidden);
                tell(!hide ? "The pinned message is back in chat" : kept ? "Hidden until a new message is pinned" : "Hidden until DGG closes");
                columnAgain = true;
            }
            if (button == L1 || button == CROSS) showPanel(NOTHING);
            return;
        }
        if (panel == TALK) {
            if (button == CROSS || button == R1) whisper(talkWith);
            else if (button == TRIANGLE) ignoreThem(talkWith);
            else if (button == L1) showPanel(NOTHING);
            return;
        }
        if (panel == VOTING) {
            if (!poll || poll->ended) { showPanel(NOTHING); return; }
            turn(int(poll->options.size()));
            if (button == L1) showPanel(NOTHING);
            else if (button == CROSS) {
                if (login != Chat::View::In) { showPanel(PHONE); return; }
                std::string wrong = chat.vote(size_t(choice));
                if (!wrong.empty()) tell(wrong);
            }
            return;
        }
        if (panel == SETTINGS) {
            turn(8);
            if (button == L1) { showPanel(NOTHING); return; }
            if (button != LEFT && button != RIGHT && button != CROSS) return;
            int* what[8] = {&look.left, &look.width, &look.size, &look.always, &look.nsfw, &look.nsfl, &look.censor, &look.popups};
            const int count[8] = {2, 3, 4, 2, 2, 2, 2, 2};
            int row = choice % 8;
            *what[row] = (*what[row] + (button == LEFT ? count[row] - 1 : 1)) % count[row];
            column.size = look.letters();
            column.always = look.always;
            column.censor = look.censor;
            chat.filter(look.nsfw, look.nsfl);
            if (!chatOn && row < 7) chatOn = true;
            spread();
            if (!keep(folder, "settings", look.packed())) tell("These settings last only until DGG closes");
            return;
        }
        if (panel == QUALITY) {
            int count = int(show.sizes.size());
            if (button == SQUARE) showPanel(NOTHING);
            else if (count && (button == UP || button == DOWN)) choice = (choice + (button == UP ? -1 : 1) + count) % count;
            else if (count && button == CROSS) {
                streams.quality(show.sizes[size_t(std::min(choice, count - 1))]);
                showPanel(NOTHING);
            }
        } else if (panel == WRITING) {
            switch (button) {
                case UP: keyboard.move(0, -1); break;
                case DOWN: keyboard.move(0, 1); break;
                case LEFT: keyboard.move(-1, 0); break;
                case RIGHT: keyboard.move(1, 0); break;
                case SQUARE: keyboard.remove(); break;
                case TRIANGLE: keyboard.write(" "); break;
                case L1: keyboard.capital(); break;
                case R1: keyboard.accept(); break;
                case CROSS:
                    switch (keyboard.press()) {
                        case Keyboard::Send:
                            if (keyboard.words.find_first_not_of(' ') == std::string::npos) break;
                            if (std::string wrong = whisperTo.empty() ? chat.write(keyboard.words) : chat.whisper(whisperTo, keyboard.words); !wrong.empty()) { tell(wrong); break; }
                            if (whisperTo.empty()) sentLast = keyboard.words;
                            keyboard.words.clear();
                            if (!whisperTo.empty()) { talkWith = whisperTo; showPanel(TALK); break; }
                            column.newest();
                            columnAgain = true;
                            showPanel(NOTHING);
                            break;
                        case Keyboard::Emotes: openEmotes(true); break;
                        case Keyboard::LogOut:
                            if (!keyboard.sure) { keyboard.sure = true; break; }
                            keyboard.sure = false;
                            keyboard.words.clear();
                            sentLast.clear();
                            chatDraft.clear();
                            whisperTo.clear();
                            whisperDrafts.clear();
                            talkWith.clear();
                            popup.until = 0;
                            keep(folder, "login", "");
                            chat.login("");
                            showPanel(NOTHING);
                            tell("Logged out");
                            break;
                        default: break;
                    }
                    break;
            }
        }
    };

    auto press = [&](int button) {
        Uint32 now = SDL_GetTicks();
        again = true;
        if (panel != NOTHING) { pressPanel(button); return; }
        if (button != OPTIONS) quitUntil = 0;
        switch (button) {
            case CROSS:
                paused = !paused;
                // Live video can't wait for us, so going on means going to the live moment.
                if (paused) streams.pause(); else streams.restart();
                infoUntil = now + 4000;
                break;
            case CIRCLE: column.newest(); columnAgain = true; infoUntil = now; break;
            case SQUARE: openQuality(); break;
            case L1: showPanel(MENU); break;
            case R1: showPanel(login == Chat::View::In ? WRITING : PHONE); break;
            case TRIANGLE:
                chatOn = !chatOn;
                spread();
                infoUntil = now + 4000;
                break;
            case TOUCH: infoUntil = infoUntil > now ? now : now + 8000; break;
            case OPTIONS:
                if (quitUntil > now) running = false;
                quitUntil = now + 4000;
                break;
            case UP: if (chatOn) openPicking(); break;
            case LEFT: case RIGHT: openStreams(); break;
        }
    };

    while (running) {
        Uint32 now = SDL_GetTicks();
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
                case SDL_QUIT: running = false; break;
                case SDL_JOYDEVICEADDED: SDL_JoystickOpen(event.jdevice.which); logLine("Controller connected"); break;
                case SDL_JOYDEVICEREMOVED:
                    if (SDL_Joystick* gone = SDL_JoystickFromInstanceID(event.jdevice.which)) SDL_JoystickClose(gone);
                    direction = stick = lean = 0;
                    break;
                case SDL_JOYBUTTONDOWN:
                    press(event.jbutton.button);
                    if (event.jbutton.button == UP || event.jbutton.button == DOWN || ((panel == WRITING || panel == EMOTES) && (event.jbutton.button == LEFT || event.jbutton.button == RIGHT || event.jbutton.button == SQUARE))) { direction = event.jbutton.button; held = now + 350; }
                    break;
                case SDL_JOYBUTTONUP: if (event.jbutton.button == direction) direction = 0; break;
                case SDL_JOYAXISMOTION:
                    // The left stick works like the arrows, in menus and on the keyboard.
                    if (event.jaxis.axis < 2 && panel != NOTHING) {
                        bool across = event.jaxis.axis == 0;
                        int value = event.jaxis.value, to = value < 0 ? (across ? LEFT : UP) : (across ? RIGHT : DOWN);
                        if (std::abs(value) > 20000 && !lean) { lean = to; press(to); direction = to; held = now + 350; }
                        else if (std::abs(value) < 12000 && lean && (across ? lean == LEFT || lean == RIGHT : lean == UP || lean == DOWN)) { if (direction == lean) direction = 0; lean = 0; }
                    } else if (event.jaxis.axis < 2 && std::abs(event.jaxis.value) < 12000) lean = 0;
                    if (event.jaxis.axis == 3) stick = std::abs(event.jaxis.value) > 9000 ? event.jaxis.value : 0;
                    break;
                case SDL_KEYDOWN: press(fromKey(event.key.keysym.sym)); break;
            }
        }
        // Held left, right and delete only repeat on the keyboard: elsewhere they'd skip channels.
        if (direction != UP && direction != DOWN && panel != WRITING && panel != EMOTES && !seeking) direction = 0;
        if (direction && SDL_TICKS_PASSED(now, held)) { press(direction); held = now + (panel == NOTHING ? 60 : 110); }
        if (stick && chatOn && now - scrolledAt >= 16) {
            column.move(-stick * 30 / 32768);
            scrolledAt = now;
            again = columnAgain = true;
        }
        // Tests press buttons with DGG_KEYS, such as "20:3 25:6": the second, then the button.
        if (script && *script) {
            int when = 0, button = 0, used = 0;
            if (std::sscanf(script, "%d:%d%n%*[ ,]%n", &when, &button, &used, &used) >= 2 && now - began >= Uint32(when) * 1000) { press(button); script += used; }
        }
        if (seconds && now - began > seconds * 1000) running = false;
#ifdef __PROSPERO__
        // Stops the console from dimming the screen while the video plays.
        if (!paused && show.live && now - tick > 20000) { sceSystemServicePowerTick(); tick = now; }
#else
        (void)tick;
#endif

#ifndef __PROSPERO__
        while (!made.empty() && now - began >= Uint32(made[0].first) * 1000) { chat.line(made[0].second); made.erase(made.begin()); }
        if (std::getenv("DGG_LINES")) for (const std::string& out : chat.take()) logLine("TEST would send %s", out.c_str());
#endif
        Chat::View freshChat;
        if (chat.changed(chatVersion, freshChat)) {
#ifndef __PROSPERO__
            // Shows the keyboard in tests. Nothing can be sent this way: chat itself stays logged out.
            if (const char* as = std::getenv("DGG_PRETEND")) { freshChat.login = Chat::View::In; freshChat.me = std::strcmp(as, "1") ? as : "tester"; }
#endif
            if (freshChat.troubles != troublesKnown) {
                troublesKnown = freshChat.troubles;
                tell(freshChat.trouble);
                // Gives the words back, so they needn't be written again. A whisper goes back only to its own place.
                if (!freshChat.failedTo.empty()) {
                    if (whisperTo == freshChat.failedTo) { if (keyboard.words.empty()) keyboard.words = freshChat.failedText; }
                    else if (whisperDrafts[freshChat.failedTo].empty()) whisperDrafts[freshChat.failedTo] = freshChat.failedText;
                } else if (!sentLast.empty() && sentLast == freshChat.said) {
                    std::string& draft = whisperTo.empty() ? keyboard.words : chatDraft;
                    if (draft.empty()) draft = sentLast;
                }
            }
            mentions = freshChat.mentions;
            if (freshChat.mentioned != mentionsKnown) {
                const int newer = int(freshChat.mentioned - mentionsKnown);
                mentionsKnown = freshChat.mentioned;
                if (panel == MENTIONS) { mentionsRead = mentionsKnown; if (choice) choice = std::min(choice + newer, int(mentions.size()) - 1); }
                // With chat on screen it is highlighted there already.
                if (look.popups && !chatOn && !mentions.empty()) { popup.title = "Your name in chat"; popup.message = mentions.back(); popup.until = now + 8000; }
            }
            if (freshChat.poll && !freshChat.poll->ended && (!poll || poll->question != freshChat.poll->question || poll->ended) && look.popups && !chatOn) {
                auto about = std::make_shared<Message>();
                about->kind = Message::Notice;
                about->text = freshChat.poll->question;
                popup.title = "New poll   L1  Vote";
                popup.message = about;
                popup.until = now + 10000;
            }
            poll = column.poll = freshChat.poll;
            if (panel == VOTING && !poll) showPanel(NOTHING);
            pinned = freshChat.pinned;
            if (panel == PINNED && !pinned) showPanel(NOTHING);
            me = freshChat.me;
            chatReady = freshChat.connected;
            loginNow = freshChat.login;
            if (freshChat.login != login) {
                login = freshChat.login;
                std::string key;
                if (login == Chat::View::In || login == Chat::View::Refused) { std::lock_guard<std::mutex> hold(freshLock); key.swap(freshKey); }
                if (login == Chat::View::In) {
                    logLine("Logged in to chat");
                    // Long enough for the phone to hear of it too.
                    if (panel == PHONE) loginSeen = now + 4000;
                    bool kept = key.empty() || keep(folder, "login", key);
                    tell("Logged in as " + me + (kept ? "" : ", but only until DGG closes: the key couldn't be saved"));
                } else if (login == Chat::View::Refused) {
                    logLine("Chat didn't accept the login key");
                    tell(key.empty() ? "DGG no longer accepts your saved login key. Press R1 to log in again." : "DGG didn't accept that login key");
                }
                if (login != Chat::View::In) { listFor.clear(); listFromKeys = false; }
                if ((panel == WRITING || panel == TALKS || panel == TALK || panel == MENTIONS) && login != Chat::View::In) showPanel(NOTHING);
            }
            column.update(std::move(freshChat)); again = columnAgain = true; }
        const std::string talkOn = panel == TALKS && size_t(choice) < talks.size() ? talks[size_t(choice)].nick : "";
        if (chat.talks(talksVersion, talks)) {
            // The chosen one stays chosen when a new whisper moves another to the top.
            if (!talkOn.empty()) for (size_t i = 0; i < talks.size(); i++) if (talks[i].nick == talkOn) choice = int(i);
            if (panel == TALK) chat.read(talkWith);
            unsigned waitingNow = unsigned(unread());
            if (waitingNow > whispersKnown && !talks.empty() && panel != TALKS && !(panel == TALK && talks[0].nick == talkWith) && look.popups) {
                // Others in the room can see the TV, so only the name is shown.
                popup.title = "Whisper from " + talks[0].nick;
                popup.message = nullptr;
                popup.until = now + 8000;
            }
            whispersKnown = waitingNow;
            again = true;
        }
        if (chat.ignoring(ignoredKnown, ignored)) {
            if (!keepList(folder, "ignored", ignored)) tell("The ignored people are remembered only until DGG closes");
            if (panel == IGNORED && ignored.empty()) showPanel(NOTHING);
            // What they just wrote may still be in the corner.
            popup.until = 0;
            popup.message = nullptr;
            again = true;
        }
        if (panel == EMOTES && (finder.words != gridFor || emotes.version() != gridEmotes)) {
            const bool changed = finder.words != gridFor;
            const Emote* on = size_t(choice) < grid.size() ? grid[size_t(choice)] : nullptr;
            gridFor = finder.words;
            gridEmotes = emotes.version();
            grid = emotes.with(gridFor);
            // Starred ones come first. Starring one leaves it where it is until the list is opened again.
            if (changed) stars = favorites;
            std::stable_partition(grid.begin(), grid.end(), [&](const Emote* e) { return std::find(stars.begin(), stars.end(), e->name) != stars.end(); });
            // The chosen one stays chosen if one that can't be shown drops out.
            auto found = changed ? grid.end() : std::find(grid.begin(), grid.end(), on);
            choice = changed ? 0 : found != grid.end() ? int(found - grid.begin()) : std::max(0, std::min(choice, int(grid.size()) - 1));
            again = true;
        }
        if (panel == PEOPLE && (finder.words != crowdFor || now - crowdAt > 5000)) {
            // The chosen one stays chosen while others come and go.
            const std::string on = finder.words == crowdFor && size_t(choice) < crowd.size() ? crowd[size_t(choice)].nick : "";
            crowdFor = finder.words;
            crowdAt = now;
            crowd = chat.everyone(crowdFor);
            choice = on.empty() ? 0 : std::max(0, std::min(choice, int(crowd.size()) - 1));
            for (size_t i = 0; i < crowd.size(); i++) if (crowd[i].nick == on) choice = int(i);
            again = true;
        }
        if (panel == EMOTES && listMoving && now - gridDrawn >= 50) again = true;
        if (loginSeen && now >= loginSeen) {
            loginSeen = 0;
            if (panel == PHONE && login == Chat::View::In) showPanel(NOTHING);
        }
        if (popup.until && now >= popup.until) { popup.until = 0; popup.message = nullptr; again = true; }
        if (streams.listVersion() != listDrawn) {
            listDrawn = streams.listVersion();
            if (panel == STREAMS) {
                // The chosen one stays chosen when the order changes.
                Channel on = size_t(choice) < channels.size() ? channels[size_t(choice)] : Channel();
                channels = streams.list();
                choice = std::min(choice, int(channels.size()) - 1);
                for (size_t i = 0; i < channels.size(); i++) if (channels[i].same(on.platform, on.id)) choice = int(i);
                again = true;
            }
        }
        if (thumbs.version() != thumbsDrawn) { thumbsDrawn = thumbs.version(); if (panel == STREAMS) again = true; }
        if (poll && !poll->ended && Chat::clockNow() / 1000 != pollSecond) { pollSecond = Chat::clockNow() / 1000; again = columnAgain = true; }
        if (const bool was = show.live; streams.changed(showVersion, show)) {
            again = true;
            // It may have taken a while to load, so the title starts its time now.
            if (show.live && !was) infoUntil = std::max(infoUntil, now + 8000);
        }
        if (emotes.version() != emotesDrawn) { emotesDrawn = emotes.version(); again = columnAgain = true; }
        if (panel == WRITING) {
            if (keyboard.words != offeredFor || emotes.version() != offeredEmotes) {
                offeredFor = keyboard.words;
                offeredEmotes = emotes.version();
                size_t at = keyboard.words.find_last_of(' ');
                std::string word = at == std::string::npos ? keyboard.words : keyboard.words.substr(at + 1);
                // Four fit. Half are for names, unless there aren't enough of one kind.
                bool only = word[0] == '@';
                std::vector<std::string> offers = emotes.startingWith(word, 4), names;
                if (only || word.size() > 1) names = chat.names(only ? word.substr(1) : word, 4);
                offers.resize(std::min(offers.size(), 4 - std::min<size_t>(names.size(), 2)));
                names.resize(std::min(names.size(), 4 - offers.size()));
                offers.insert(offers.end(), names.begin(), names.end());
                keyboard.offer(std::move(offers), names.size());
                again = true;
            }
        } else if (!offeredFor.empty()) {
            offeredFor.clear();
            keyboard.offer({});
        }
        // Moving emotes: 20 times a second is plenty for them.
        if (chatOn && column.moving && now - columnDrawn >= 50) again = columnAgain = true;
        bool waiting = player.waiting();
        if (waiting != wasWaiting) again = true;
        wasWaiting = waiting;
        std::shared_ptr<Picture> picture = player.picture();
        if (picture != last) again = true;
        last = picture;
        bool info = infoUntil > now, asking = quitUntil > now;
        static bool hadInfo = false, hadAsking = false;
        if (info != hadInfo || asking != hadAsking) again = true;
        hadInfo = info;
        hadAsking = asking;
        if (!notice.empty() && now >= noticeUntil) { notice.clear(); again = true; }
        if (now - report > 60000) {
            report = now;
            if (show.live && !paused) logLine("Last minute: %d pictures shown, %d skipped", player.shown.exchange(0), player.dropped.exchange(0));
        }
#ifdef DIAG
        static Uint32 told = 0;
        if (now - told > 5000) {
            told = now;
            memoryLine();
            static int stuck = 0;
            stuck = diagInside ? stuck + 1 : 0;
            if (stuck == 2 || stuck == 4) pthread_kill(diagThread, SIGUSR1);
            logLine("so far: %d pictures shown, %d skipped, sound level %.2f, %d controllers", player.shown.load(), player.dropped.load(), player.soundLevel(), SDL_NumJoysticks());
        }
#endif
        if (!again) { SDL_Delay(4); continue; }
        again = false;

        const int side = look.side(), wide = chatOn ? W - side : W, high = H;
        // Everything but chat is drawn on this part of the screen.
        Canvas stage{canvas.dots + (chatOn && look.left ? side * 4 : 0), wide, H, canvas.pitch};
        if (picture && !paused) {
            int w = picture->w, h = picture->h, x = std::max(0, (wide - w) / 2), y = std::max(0, (high - h) / 2);
            if (w < wide || h < high) stage.fill(0, 0, wide, high, Colour{0, 0, 0});
            stage.copy(picture->frame->data[0], picture->frame->linesize[0], x, y, std::min(w, wide), std::min(h, high));
        } else {
            stage.fill(0, 0, wide, high, CARD);
        }
        std::string middle = paused ? "Paused" : !show.status.empty() ? show.status : waiting ? "Loading..." : "";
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

        // The name, title and buttons: for a moment, or for as long as there is no video to see.
        if (info || paused || !show.live) {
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
        if (chatOn) {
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
        if (panel == QUALITY && show.sizes.empty()) showPanel(NOTHING);
        if (panel == QUALITY) {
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
        } else if (panel == MENU) {
            keepMenu();
            const auto items = menu();
            int count = int(items.size()), tall = 158 + count * 68, x = (wide - 720) / 2, y = std::max(16, (high - tall) / 2);
            choice = std::min(choice, count - 1);
            stage.rounded(x, y, 720, tall, 24, BAR);
            text.draw(stage, x + 36, y + 24, "Menu", 34, WHITE, true);
            for (int i = 0; i < count; i++) {
                int at = y + 88 + i * 68;
                stage.rounded(x + 24, at, 672, 60, 14, i == choice ? ACCENT : CARD);
                text.draw(stage, x + 48, at + 9, items[size_t(i)].second, 30, i == choice ? BACK : WHITE, true);
            }
            text.draw(stage, x + 36, y + tall - 52, "✕ Choose     ○ Close", 24, QUIET);
        } else if (panel == STREAMS) {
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
                std::string facts = !c.live ? (c.platform == "youtube" ? "YouTube video, not live" : "Offline") : (playing ? "Playing now   " : "") + (c.viewers ? grouped(c.viewers) + " watching on " : std::string()) + site + (c.playable() ? "" : "   (can't play here yet)");
                text.draw(stage, tx, at + 98, facts, 23, on ? BACK : QUIET);
            }
            text.draw(stage, x + 36, y + tall - 54, "✕ Watch     ○ Close", 24, QUIET);
        } else if (panel == MENTIONS || panel == TALKS) {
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
                std::string note = names ? ago(mentions[mentions.size() - 1 - size_t(i)]->when) : ago(talks[size_t(i)].lines.empty() ? 0 : talks[size_t(i)].lines.back().when) + (talks[size_t(i)].unread ? "     " + std::to_string(talks[size_t(i)].unread) + " new" : "");
                text.draw(stage, x + 52, at + 10, note, 20, !names && talks[size_t(i)].unread ? GOLD : QUIET);
                column.block(stage, item(i), x + 52, at + 40, wideCard - 110, 3, 27);
                at += one + 10;
            }
            text.draw(stage, x + 36, y + tall - 54, std::string(count ? (names ? "✕ Reply     " : "✕ Open     ") : "") + "○ Close", 24, QUIET);
        } else if (panel == TALK) {
            int wideCard = 1100, tall = 940, x = (wide - wideCard) / 2, y = 70, room = 760;
            stage.rounded(x, y, wideCard, tall, 24, BAR);
            text.draw(stage, x + 36, y + 24, "Whispers with " + talkWith, 34, WHITE, true);
            const Talk* with = nullptr;
            for (const Talk& t : talks) if (t.nick == talkWith) with = &t;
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
        } else if (panel == IGNORED) {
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
        } else if (panel == EMOTES) {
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
                const Colour colours[5] = {BAR, RAISED, WHITE, QUIET, ACCENT};
                finder.draw(stage, text, 0, H - Keyboard::HIGH, wide, "Search the emotes", false, colours);
            }
        } else if (panel == PEOPLE) {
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
                const Colour colours[5] = {BAR, RAISED, WHITE, QUIET, ACCENT};
                finder.draw(stage, text, 0, H - Keyboard::HIGH, wide, "Find someone in chat", false, colours);
            }
        } else if (panel == PERSON) {
            const auto all = deeds();
            const int count = int(all.size()), tall = 200 + count * 68, x = (wide - 720) / 2, y = std::max(16, (high - tall) / 2);
            choice = std::min(choice, count - 1);
            stage.rounded(x, y, 720, tall, 24, BAR);
            text.draw(stage, x + 36, y + 24, text.fit(person.nick, 34, 648, true), 34, WHITE, true);
            const size_t slash = person.watching.find('/');
            text.draw(stage, x + 36, y + 74, text.fit(std::string(Chat::groupName(person.group)) + (slash == std::string::npos ? "" : "     watching " + person.watching.substr(slash + 1)), 24, 648), 24, QUIET);
            for (int i = 0; i < count; i++) {
                const int at = y + 128 + i * 68;
                stage.rounded(x + 24, at, 672, 60, 14, i == choice ? ACCENT : CARD);
                text.draw(stage, x + 48, at + 9, all[size_t(i)].second, 30, i == choice ? BACK : WHITE, true);
            }
            text.draw(stage, x + 36, y + tall - 52, "✕ Choose     ○ Back", 24, QUIET);
        } else if (panel == LIT) {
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
                const Colour colours[5] = {BAR, RAISED, WHITE, QUIET, ACCENT};
                finder.draw(stage, text, 0, H - Keyboard::HIGH, wide, "Highlight a word", false, colours);
            }
        } else if (panel == SETTINGS) {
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
            text.draw(stage, x + 36, y + 88 + 8 * 76 + 6, "Pop-ups show new whispers, and your name while chat is hidden.", 23, QUIET);
            text.draw(stage, x + 36, y + tall - 50, "◀ ▶ Change     ○ Close", 24, QUIET);
        } else if (panel == PINNED && pinned) {
            // As big as fits, however long it is.
            const int wideCard = 1200, room = wideCard - 72;
            int letters = 36;
            while (letters > 20 && column.block(stage, *pinned, 0, 0, room, 1000, letters, false) > H - 200) letters -= 2;
            int body = std::min(column.block(stage, *pinned, 0, 0, room, 1000, letters, false), H - 200), tall = body + 160, x = (wide - wideCard) / 2, y = std::max(16, (H - tall) / 2);
            stage.rounded(x, y, wideCard, tall, 24, BAR);
            text.draw(stage, x + 36, y + 28, "PINNED", 22, GOLD, true);
            column.block(stage, *pinned, x + 36, y + 72, room, 1000, letters);
            text.draw(stage, x + 36, y + tall - 54, pinMark(*pinned) == column.hidden ? "✕ Show it in chat     ○ Close" : "✕ Hide it from chat     ○ Close", 24, QUIET);
        } else if (panel == VOTING && poll) {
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
            text.draw(stage, x + 36, y + tall - 50, std::string(poll->ended || poll->mine || !poll->canVote ? "" : "✕ Vote     ") + "○ Close     " + grouped(poll->total) + (poll->total == 1 ? " vote" : " votes") + (poll->hidden ? "     Results come at the end" : ""), 24, QUIET);
        } else if (panel == WRITING) {
            const Colour colours[5] = {BAR, RAISED, WHITE, QUIET, ACCENT};
            keyboard.draw(stage, text, 0, H - Keyboard::HIGH, wide, whisperTo.empty() ? "Chatting as " + me : "Whisper to " + whisperTo, !whisperTo.empty(), colours);
        } else if (panel == PHONE) {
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
        if (!notice.empty() && !asking) {
            const int size = fitting(notice, 30, wide - 112), long_ = text.width(notice, size, true), x = (wide - long_) / 2, y = under;
            stage.rounded(x - 32, y, long_ + 64, 76, 22, RAISED);
            text.draw(stage, x, y + 16 + (30 - size) / 2, notice, size, WHITE, true);
        }
        if (asking) {
            std::string ask = "Press Options again to close DGG";
            int long_ = text.width(ask, 34, true), x = (W - long_) / 2;
            canvas.rounded(x - 40, 60, long_ + 80, 88, 24, RAISED);
            text.draw(canvas, x, 80, ask, 34, WHITE, true);
        }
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
    logLine("Closing: %d pictures shown, %d skipped, sound level %.2f", player.shown.load(), player.dropped.load(), player.soundLevel());
    phone.stop();
    emotes.stop();
    thumbs.stop();
    streams.stop();
    chat.stop();
    last = nullptr;
    player.shutdown();
    SDL_Quit();
    logLine("Closed");
#ifdef TILE
    sceSystemServiceLoadExec("exit", nullptr);
#endif
    return 0;
}
