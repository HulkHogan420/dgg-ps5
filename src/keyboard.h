#pragma once
#include <string>
#include <vector>
#include "text.h"

/** Letters on the screen, picked with the controller. Holds what has been written so far. */
class Keyboard {
public:
    enum Act { Write, Shift, Signs, Space, Delete, Send, UsePhone, LogOut };
    std::string words;
    bool sure = false;

    void move(int across, int down) {
        sure = false;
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
    /** Presses the chosen key. Only [Send], [UsePhone] and [LogOut] need something from the app. */
    Act press() {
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
    void write(const std::string& more) { if (words.size() + more.size() <= 512) words += more; }
    void remove() {
        while (!words.empty() && (words.back() & 0xC0) == 0x80) words.pop_back();
        if (!words.empty()) words.pop_back();
    }
    void capital() { shift = !shift; }

    void draw(Canvas& to, Text& text, int left, int top, int wide, const std::string& who, const Colour (&c)[5]) {
        const Colour &back = c[0], &key = c[1], &white = c[2], &quiet = c[3], &accent = c[4];
        const int pad = 28, unit = (wide - pad * 2) / 10, high = 58;
        to.fill(left, top, wide, to.h - top, back);
        text.draw(to, left + pad, top + 14, "Chatting as " + who, 24, quiet);
        std::string help = "✕ Type   □ Delete   △ Space   L1 Capital   ○ Close";
        text.draw(to, left + wide - pad - text.width(help, 22), top + 16, help, 22, quiet);
        to.rounded(left + pad, top + 52, wide - pad * 2, 60, 12, key);
        // The end of what's written is what matters while writing.
        size_t from = 0;
        while (from < words.size() && text.width(words.substr(from), 30) > wide - pad * 2 - 60) Text::next(words, from);
        int x = left + pad + 20;
        if (words.empty()) text.draw(to, x + 10, top + 61, "Write a message", 30, quiet);
        else x = text.draw(to, x, top + 61, words.substr(from), 30, white);
        to.fill(x + 2, top + 64, 3, 36, accent);
        const auto keys = rows();
        for (size_t r = 0; r < keys.size(); r++) {
            float at = 0;
            for (size_t i = 0; i < keys[r].size(); i++) {
                const Key& k = keys[r][i];
                bool on = int(r) == row && int(i) == column, lit = (k.act == Shift && shift) || (k.act == Signs && signs);
                int kx = left + pad + int(at * float(unit)), ky = top + 126 + int(r) * (high + 8), kw = int(k.wide * float(unit)) - 8;
                to.rounded(kx, ky, kw, high, 12, on ? accent : key);
                std::string label = k.act == LogOut && sure ? "Press again to log out" : k.label;
                int size = k.act == Write ? 30 : 25;
                text.draw(to, kx + (kw - text.width(label, size, true)) / 2, ky + (high - Text::line(size)) / 2, label, size, on ? back : lit ? accent : white, true);
                at += k.wide;
            }
        }
    }
    static const int HIGH = 126 + 6 * 66 + 12;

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
        all.push_back({{"Shift", Shift, 1.5f}, {signs ? "abc" : "#+=", Signs, 1.5f}, {"Space", Space, 3.5f}, {"Delete", Delete, 1.5f}, {"Send", Send, 2}});
        all.push_back({{"Chat on my phone or laptop", UsePhone, 5}, {"Log out", LogOut, 5}});
        return all;
    }
    int row = 1, column = 0;
    bool shift = false, signs = false;
};
