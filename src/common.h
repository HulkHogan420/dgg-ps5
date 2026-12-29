#pragma once
#include <string>
#include "text.h"

// What the parts of the screen share: sizes, colours, buttons and small helpers.

/** Raised with every release. GitHub's newest is compared with it. */
static const char* const VERSION = "1.14";

static const int W = 1920, H = 1080, MOST_SIDE = 576;
static const Colour BACK{0x0B, 0x0D, 0x12}, BAR{0x11, 0x14, 0x1C}, CARD{0x17, 0x1B, 0x25}, RAISED{0x22, 0x28, 0x36}, WHITE{0xE9, 0xED, 0xF5},
    QUIET{0x98, 0xA2, 0xB6}, ACCENT{0x5C, 0xB0, 0xFF}, LIVE{0xE5, 0x38, 0x3B}, MINE{0x1B, 0x2A, 0x3D}, GREEN{0x8B, 0xC3, 0x4A}, GOLD{0xF2, 0xC1, 0x4E};

enum Button { NONE = -1, CROSS = 0, CIRCLE = 1, SQUARE = 2, TRIANGLE = 3, TOUCH = 4, OPTIONS = 6, L1 = 9, R1 = 10, UP = 11, DOWN = 12, LEFT = 13, RIGHT = 14 };

inline std::string small(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}

inline std::string grouped(int number) {
    std::string s = std::to_string(number);
    for (int i = int(s.size()) - 3; i > 0; i -= 3) s.insert(size_t(i), ",");
    return s;
}
