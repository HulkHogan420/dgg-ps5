// Reads and writes the small files that kept.h describes.
#include "kept.h"
#include <sys/stat.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include "chat.h"

/** Where a small file of ours is kept, such as "login" with the login key. */
static std::vector<std::string> places(const std::string& folder, const char* name) {
#ifdef TILE
    return {std::string("/download0/") + name, folder + "/" + name};
#else
    return {folder + "/" + name};
#endif
}

std::string recall(const std::string& folder, const char* name) {
    for (const std::string& place : places(folder, name)) if (FILE* f = std::fopen(place.c_str(), "r")) {
        char text[200] = "";
        size_t got = std::fread(text, 1, sizeof text - 1, f);
        std::fclose(f);
        if (Chat::plausible(std::string(text, got))) return std::string(text, got);
    }
    return "";
}

bool keep(const std::string& folder, const char* name, const std::string& value) {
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

std::vector<std::string> recallList(const std::string& folder, const char* list) {
    const bool names = !std::strcmp(list, "ignored") || !std::strcmp(list, "people");
    std::vector<std::string> found;
    for (const std::string& place : places(folder, list)) {
        std::ifstream in(place);
        for (std::string line; found.size() < 1000 && std::getline(in, line);) if (names ? Chat::isName(line) : !line.empty() && line.size() <= 100) found.push_back(line);
        if (!found.empty()) break;
    }
    return found;
}

bool keepList(const std::string& folder, const char* list, const std::vector<std::string>& names) {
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
