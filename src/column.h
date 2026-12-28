// The chat column beside the video: how messages are laid out and drawn, scrolling, and choosing one.
#pragma once
#include <SDL2/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "chat.h"
#include "common.h"
#include "emotes.h"
#include "text.h"

struct Piece { std::string text; Colour colour; bool bold; int x; const Emote* emote = nullptr; bool badge = false; };
using Line = std::vector<Piece>;

/** Tells one pinned message from another. Letters and digits only, so it can be kept like the settings. */
inline std::string pinMark(const Message& m) {
    unsigned long long mark = 1469598103934665603ull;
    for (char c : m.nick + "\n" + m.text) mark = (mark ^ uint8_t(c)) * 1099511628211ull;
    char out[40];
    std::snprintf(out, sizeof out, "dgghiddenpinv1%016llx", mark);
    return out;
}

/** The colours of the rainbow, from 0 to 1, as bright as the site has them. */
inline Colour rainbow(double part) {
    auto one = [&](double shift) {
        double at = std::fmod(part * 6 + shift, 6);
        return uint8_t(255 * (0.3 + 0.7 * std::max(0.0, std::min(1.0, std::min(at, 4 - at)))));
    };
    return {one(2), one(0), one(4)};
}

/** The chat beside the video. */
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

    /**
     * Draws the whole column, from [left] to the edge of the screen: the top with the poll or pinned message, then the
     * messages from the newest upwards until the space is full, then the help for a chosen message.
     * If the chosen message isn't wholly in view, it scrolls there and draws once more.
     */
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
            std::string keys[2] = {"", "○ Back"};
            if (one) {
                keys[0] = "✕ Reply   □ Whisper   △ Ignore";
                keys[1] = this->people.count(small(picked->nick)) ? "R1 Stop highlighting   ○ Back" : "R1 Highlight   ○ Back";
            }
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
            } else {
                Colour paint = look.known ? WHITE : QUIET;
                if (look.coloured) paint = {look.r, look.g, look.b};
                else if (m.moderator && !look.known) paint = GOLD;
                else if (m.subscriber && (!look.known || m.features.empty())) paint = ACCENT;
                add(m.nick + after, paint, true);
            }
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
