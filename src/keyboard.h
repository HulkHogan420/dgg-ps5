#pragma once
#include <algorithm>
#include <string>
#include <utility>
#include <vector>
#include "text.h"

/** Letters on the screen, picked with the controller. Holds what has been written so far. */
class Keyboard {
public:
    enum Act { Write, Shift, Signs, Space, Delete, Send, LogOut, Emotes };
    std::string words;
    bool sure = false;
    /** Only for finding something: no sending, and nothing about the login. */
    bool finding = false;
    /** What to write, what happens with it, and what △ goes back to, while [finding]. */
    std::string hint = "Any part of the name", about = "The emotes above change as you type", back = "the emotes";

    /** Words to offer while one is being typed. The last [names] of them are people, the rest emotes. */
    void offer(std::vector<std::string> next, size_t names = 0) {
        // The chosen one stays chosen even if it moved.
        std::string kept = chosen >= 0 ? suggestions[size_t(chosen)] : "";
        suggestions = std::move(next);
        people = std::min(names, suggestions.size());
        auto found = std::find(suggestions.begin(), suggestions.end(), kept);
        chosen = chosen < 0 || found == suggestions.end() ? -1 : int(found - suggestions.begin());
    }
    /** Uses the chosen suggestion, or the first one if none was chosen. */
    void accept() {
        if (suggestions.empty()) return;
        if (chosen < 0) chosen = 0;
        size_t at = words.find_last_of(' ');
        std::string next = (at == std::string::npos ? std::string() : words.substr(0, at + 1)) + suggestions[size_t(chosen)] + " ";
        if (next.size() <= 512) words = next;
        // They were for the old word: a quick second press must not add another.
        suggestions.clear();
        chosen = -1;
        sure = false;
    }

    void move(int across, int down) {
        sure = false;
        if (chosen >= 0) {
            if (across) chosen = (chosen + across + int(suggestions.size())) % int(suggestions.size());
            else if (down > 0) chosen = -1;
            return;
        }
        if (down < 0 && row == 0 && !suggestions.empty()) { chosen = 0; return; }
        const auto keys = rows();
        if (down) {
            // The key nearest to straight above or below, whatever its width.
            float middle = 0, at = 0;
            for (int i = 0; i <= column; i++) { middle = at + keys[size_t(row)][size_t(i)].wide / 2; at += keys[size_t(row)][size_t(i)].wide; }
            row = (row + down + int(keys.size())) % int(keys.size());
            at = 0;
            column = 0;
            for (const Key& key : keys[size_t(row)]) {
                at += key.wide;
                if (at > middle || column + 1 == int(keys[size_t(row)].size())) break;
                column++;
            }
        }
        int count = int(keys[size_t(row)].size());
        column = (column + across + count) % count;
    }
    /** Presses the chosen key. Only [Send], [LogOut] and [Emotes] need something from the app. */
    Act press() {
        if (chosen >= 0) { accept(); return Write; }
        Key key = rows()[size_t(row)][size_t(column)];
        if (key.act != LogOut) sure = false;
        switch (key.act) {
            case Write: write(key.label); shift = false; break;
            case Shift: shift = !shift; signs = false; break;
            case Signs: signs = !signs; shift = false; break;
            case Space: write(" "); break;
            case Delete: remove(); break;
            default: break;
        }
        return key.act;
    }
    void write(const std::string& more) { chosen = -1; if (words.size() + more.size() <= 512) words += more; }
    void remove() {
        chosen = -1;
        while (!words.empty() && (words.back() & 0xC0) == 0x80) words.pop_back();
        if (!words.empty()) words.pop_back();
    }
    void capital() { chosen = -1; shift = !shift; }

    /**
     * Draws the keyboard: what it's for, what was written, suggestions and the keys. [who] says where the words go, and
     * [secret] makes that stand out for a whisper. [c] is the colours, in the order of the line below.
     */
    void draw(Canvas& to, Text& text, int left, int top, int wide, const std::string& who, bool secret, const Colour (&c)[5]) {
        const Colour &behind = c[0], &key = c[1], &white = c[2], &quiet = c[3], &accent = c[4];
        const int pad = 28, unit = (wide - pad * 2) / 10, high = 58;
        to.fill(left, top, wide, to.h - top, behind);
        text.draw(to, left + pad, top + 14, who, 24, secret ? Colour{0xF2, 0xC1, 0x4E} : quiet, secret);
        std::string help = "✕ Type   □ Delete   △ Space   L1 Capital";
        if (!suggestions.empty()) help += "   D-pad up  Suggestions   R1 Use";
        help += "   ○ Close";
        if (finding) help = "✕ Type   □ Delete   △ Back to " + back;
        text.draw(to, left + wide - pad - text.width(help, 22), top + 16, help, 22, quiet);
        to.rounded(left + pad, top + 52, wide - pad * 2, 60, 12, key);
        // The end of what's written is what matters while writing.
        size_t from = 0;
        while (from < words.size() && text.width(words.substr(from), 30) > wide - pad * 2 - 60) Text::next(words, from);
        int x = left + pad + 20;
        if (words.empty()) text.draw(to, x + 10, top + 61, finding ? hint.c_str() : secret ? "Write a whisper. Only they will see it" : "Write a message", 30, quiet);
        else x = text.draw(to, x, top + 61, words.substr(from), 30, white);
        to.fill(x + 2, top + 64, 3, 36, accent);
        const int bar = top + 120;
        to.rounded(left + pad, bar, wide - pad * 2, 52, 12, key);
        if (suggestions.empty()) {
            text.draw(to, left + pad + 18, bar + (52 - Text::line(22)) / 2, finding ? about.c_str() : "Type two letters of an emote or a name, or @ for names only", 22, quiet);
        } else {
            int at = left + pad + 12;
            for (size_t i = 0; i < suggestions.size(); i++) {
                bool on = int(i) == chosen;
                bool person = i >= suggestions.size() - people;
                std::string label = text.fit((person ? "@" : "") + suggestions[i], 24, (wide - pad * 2 - 24) / 4 - 40, true);
                int width = text.width(label, 24, true) + 28;
                to.rounded(at, bar + 4, width, 44, 10, on ? accent : behind);
                text.draw(to, at + 14, bar + (52 - Text::line(24)) / 2, label, 24, on ? behind : person ? accent : white, true);
                at += width + 10;
            }
        }
        const auto keys = rows();
        for (size_t r = 0; r < keys.size(); r++) {
            float at = 0;
            for (size_t i = 0; i < keys[r].size(); i++) {
                const Key& k = keys[r][i];
                bool on = chosen < 0 && int(r) == row && int(i) == column, lit = (k.act == Shift && shift) || (k.act == Signs && signs);
                int kx = left + pad + int(at * float(unit)), ky = top + 182 + int(r) * (high + 8), kw = int(k.wide * float(unit)) - 8;
                to.rounded(kx, ky, kw, high, 12, on ? accent : key);
                std::string label = k.act == LogOut && sure ? "Press again to log out" : k.label;
                int size = k.act == Write ? 30 : 25;
                text.draw(to, kx + (kw - text.width(label, size, true)) / 2, ky + (high - Text::line(size)) / 2, label, size, on ? behind : lit ? accent : white, true);
                at += k.wide;
            }
        }
    }
    static const int HIGH = 126 + 56 + 6 * 66 + 12;

private:
    struct Key { std::string label; Act act; float wide; };
    std::vector<std::vector<Key>> rows() const {
        std::vector<std::vector<Key>> all;
        for (const char* row : signs ? std::vector<const char*>{"1234567890", "!@#$%^&*()", "-_=+/\\|:;\"", "<>[]{}~`'?"}
                             : shift ? std::vector<const char*>{"1234567890", "QWERTYUIOP", "ASDFGHJKL!", "ZXCVBNM,.?"}
                                     : std::vector<const char*>{"1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm,.?"}) {
            all.emplace_back();
            for (const char* p = row; *p; p++) all.back().push_back({std::string(1, *p), Write, 1});
        }
        all.push_back({{"Shift", Shift, 1.5f}, {signs ? "abc" : "#+=", Signs, 1.5f}, {"Space", Space, 3.5f}, {"Delete", Delete, 1.5f}, {finding ? "Done" : "Send", Send, 2}});
        if (!finding) all.push_back({{"Emotes", Emotes, 5}, {"Log out", LogOut, 5}});
        return all;
    }
    int row = 1, column = 0, chosen = -1;
    bool shift = false, signs = false;
    std::vector<std::string> suggestions;
    size_t people = 0;
};
