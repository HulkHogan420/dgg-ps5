// A secure page may forward to another secure one, but never to an unsecured one. Uses a made-up site on this computer.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include "../src/net.h"
static int bad;
static void check(bool good, const char* what) { std::printf("%s  %s\n", good ? "ok " : "BAD", what); bad += !good; }
int main() {
    char name[] = "/tmp/dgg-forward-XXXXXX";
    if (!mkdtemp(name)) return 1;
    const std::string folder = name;
    FILE* server = popen(("python3 tests/forward_server.py " + folder).c_str(), "w");
    int secure = 0, plain = 0;
    for (int i = 0; i < 200 && !plain; i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::ifstream(folder + "/ports") >> secure >> plain;
    }
    check(plain, "the made-up site runs");
    netStart(folder);
    const std::string safe = "https://localhost:" + std::to_string(secure), unsafe = "http://localhost:" + std::to_string(plain);
    std::string body;
    check(httpGet(safe + "/page", body) && body == "hello", "a secure page loads");
    check(httpGet(safe + "/safe", body) && body == "hello", "also when it forwards to another secure page");
    check(!httpGet(safe + "/unsafe", body) && body.empty(), "but not when it forwards to an unsecured one");
    check(!httpPost(safe + "/unsafe", "{}", "Accept: */*", body) && body.empty(), "nor when something is sent");
    check(!httpGet(unsafe + "/page", body) && body.empty(), "and an unsecured page is never asked for");
    check(httpGet(safe + "/page", body) && body == "hello", "secure pages still load after that");
    if (server) pclose(server);
    std::filesystem::remove_all(folder);
    std::printf(bad ? "%d BAD\n" : "all good\n", bad);
    return bad;
}
