// Which version is newer, odd answers from GitHub, and announcing each version only once. Uses made-up answers.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <thread>
#include "../src/kept.h"
#include "../src/update.h"
static int bad;
static void check(bool good, const char* what) { std::printf("%s  %s\n", good ? "ok " : "BAD", what); bad += !good; }
static bool soon(Updates& u, const std::string& wanted) {
    for (int i = 0; i < 140; i++) { if (u.newer() == wanted) return true; std::this_thread::sleep_for(std::chrono::milliseconds(100)); }
    return false;
}
int main() {
    check(Updates::later("1.10", "1.9"), "1.10 comes after 1.9");
    check(Updates::later("2", "1.99") && Updates::later("1.14.1", "1.14"), "also with more or fewer parts");
    check(!Updates::later("1.14", "1.14") && !Updates::later("1.14.0", "1.14") && !Updates::later("1.13", "1.14"), "the same or an older one isn't newer");
    check(!Updates::later("", "1.14") && !Updates::later("1.x", "1.14") && !Updates::later("1.15.", "1.14") && !Updates::later("1.2.3.4.5", "1.0"), "nor is something odd");
    check(Updates::read("{\"tag_name\":\"v1.15\"}") == "1.15" && Updates::read("{\"tag_name\":\"1.15\"}") == "1.15", "reads GitHub's answer");
    for (const char* odd : {"", "<html>", "{}", "[]", "{\"tag_name\":5}", "{\"tag_name\":\"v\"}", "{\"tag_name\":\"beta\"}", "{\"tag_name\":\"v1.15\\n9\"}", "{\"tag_name\":\"v999999999999\"}", "{\"message\":\"rate limit\"}"})
        check(Updates::read(odd).empty(), odd);

    char name[] = "/tmp/dgg-update-XXXXXX";
    if (!mkdtemp(name)) return 1;
    const std::string folder = name, file = folder + "/answer";
    setenv("DGG_STANDIN", ("https://api.github.com/=" + file).c_str(), 1);
    std::ofstream(file) << "{\"tag_name\":\"v1.15\"}";
    {
        Updates u;
        u.start(folder, "1.14");
        check(u.newer().empty(), "says nothing before it has asked");
        check(soon(u, "1.15") && u.untold() == "1.15", "then a newer version is announced");
        u.told();
        check(u.untold().empty() && u.newer() == "1.15", "once, while the menu goes on saying it");
        auto began = std::chrono::steady_clock::now();
        u.stop();
        check(std::chrono::steady_clock::now() - began < std::chrono::seconds(1), "closing doesn't wait for it");
    }
    {
        Updates u;
        u.start(folder, "1.14");
        check(u.untold().empty() && u.newer() == "1.15", "the same after opening DGG again");
        u.stop();
    }
    {
        Updates u;
        u.start(folder, "1.15");
        check(u.newer().empty(), "and nothing once it is installed");
        u.stop();
    }
    std::ofstream(file) << "{\"tag_name\":\"v1.16\"}";
    keepList(folder, "update", {std::to_string(std::time(nullptr) - 3600), "1.15", "1.15"});
    Updates early, late, broken;
    early.start(folder, "1.14");
    const std::string second = folder + "/b", third = folder + "/c";
    for (const std::string& f : {second, third}) std::filesystem::create_directory(f);
    keepList(second, "update", {std::to_string(std::time(nullptr) - 25 * 3600), "1.15", "1.15"});
    late.start(second, "1.14");
    check(soon(late, "1.16") && late.untold() == "1.16", "asks again a day later, and announces the next version");
    check(early.newer() == "1.15", "but not after an hour");
    std::ofstream(file) << "<html>Sorry";
    keepList(third, "update", {"12x", "../..", "1.15"});
    broken.start(third, "1.14");
    std::this_thread::sleep_for(std::chrono::seconds(12));
    check(broken.newer().empty() && broken.untold().empty(), "a broken file and a broken answer say nothing");
    for (Updates* u : {&early, &late, &broken}) u->stop();
    std::filesystem::remove_all(folder);
    std::printf(bad ? "%d BAD\n" : "all good\n", bad);
    return bad;
}
