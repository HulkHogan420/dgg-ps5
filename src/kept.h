#pragma once
#include <string>
#include <vector>
#include "common.h"

// What is remembered after DGG closes, in small files of ours in [folder] or in the storage a tile app gets.

/** What was kept as [name], such as "login" with the login key, or nothing. */
std::string recall(const std::string& folder, const char* name);
/** Nothing to keep means forgetting it. */
bool keep(const std::string& folder, const char* name, const std::string& value);
/** A list of ours, one on each line: "ignored" and "people" with names, "words", "favorites" with emotes, and "update". */
std::vector<std::string> recallList(const std::string& folder, const char* list);
bool keepList(const std::string& folder, const char* list, const std::vector<std::string>& names);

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
