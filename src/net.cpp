// The log, loading pages, and the lasting connection to chat (a websocket). Everything goes over https with a checked certificate.
#include <sstream>
#include <fstream>
#include <atomic>
#include <pthread.h>
#include "net.h"
#include <curl/curl.h>
#include <poll.h>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <random>
#include <thread>

static FILE* logFile;
static std::mutex logLock;
static std::string certificates;

bool logOpen(const std::string& path) {
    logFile = std::fopen(path.c_str(), "w");
    return logFile;
}

void logLine(const char* format, ...) {
    char text[600];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof text, format, args);
    va_end(args);
    char when[16];
    std::time_t now = std::time(nullptr);
    std::tm parts{};
    localtime_r(&now, &parts);
    std::strftime(when, sizeof when, "%H:%M:%S", &parts);
    std::lock_guard<std::mutex> hold(logLock);
    for (FILE* out : {stdout, logFile}) {
        if (!out) continue;
        std::fprintf(out, "%s  %s\n", when, text);
        std::fflush(out);
    }
}

void netStart(const std::string& assets) {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    certificates = assets + "/ca-bundle.crt";
}

void rest(int ms, const std::atomic<bool>& stop) {
    for (; ms > 0 && !stop; ms -= 50) std::this_thread::sleep_for(std::chrono::milliseconds(50));
}

/** Sets up [used] again if there is one. */
static CURL* prepare(const std::string& url, CURL* used = nullptr) {
    CURL* curl = used ? used : curl_easy_init();
    if (!curl) return nullptr;
    if (used) curl_easy_reset(curl);
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_CAINFO, certificates.c_str());
    // Only https, also for where a page forwards to.
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_1_1);
    return curl;
}

/** Takes in a page piece by piece. Refuses more than 16 MB. */
static size_t collect(char* data, size_t size, size_t count, void* to) {
    auto* body = static_cast<std::string*>(to);
    if (body->size() + size * count > 16u << 20) return 0;
    body->append(data, size * count);
    return size * count;
}

#ifdef DIAG
pthread_t diagThread;
std::atomic<bool> diagInside{false};
#endif

/** Loads one page, waiting for it. With [json] it sends that first. True only if the site answered with 200, its "fine". */
static bool load(const std::string& url, const std::string* json, const std::string& header, std::string& body, long* status) {
#ifdef DIAG
    diagThread = pthread_self();
    diagInside = true;
    struct Out { ~Out() { diagInside = false; } } out;
#endif
    body.clear();
#ifndef __PROSPERO__
    // Tests can put files in place of some pages: "address-start=file address-start=file".
    if (const char* given = std::getenv("DGG_STANDIN")) {
        std::istringstream pairs(given);
        for (std::string pair; pairs >> pair;) {
            size_t cut = pair.rfind('=');
            if (cut == std::string::npos || url.compare(0, cut, pair, 0, cut) != 0) continue;
            std::ifstream file(pair.substr(cut + 1));
            if (status) *status = file ? 200 : 404;
            body.assign(std::istreambuf_iterator<char>(file), {});
            return bool(file) || !body.empty();
        }
    }
#endif
    long code = 0;
    // Each thread keeps one, so that pictures from the same site come over one connection.
    // The few threads that load pages last as long as the app does, so it's never thrown away.
    static thread_local CURL* kept = nullptr;
    CURL* curl = kept = prepare(url, kept);
    if (!curl) return false;
    // An older connection may have died without saying so.
    curl_easy_setopt(curl, CURLOPT_MAXAGE_CONN, 20L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "DGG-PS5/0.1");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    curl_slist* headers = nullptr;
    if (json) {
        headers = curl_slist_append(headers, "Content-Type: application/json");
        headers = curl_slist_append(headers, header.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, long(json->size()));
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, json->c_str());
    }
    CURLcode result = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_slist_free_all(headers);
    if (status) *status = code;
    if (result != CURLE_OK) logLine("Couldn't load a page: %s", curl_easy_strerror(result));
    return result == CURLE_OK && code == 200;
}

bool httpGet(const std::string& url, std::string& body, long* status) { return load(url, nullptr, "", body, status); }

bool httpPost(const std::string& url, const std::string& json, const std::string& header, std::string& body, long* status) {
    return load(url, &json, header, body, status);
}

// ---- Live connections -----------------------------------------------------------------------

int Socket::read(char* into, int size, int waitMs) {
    size_t got = 0;
    CURLcode result = curl_easy_recv(curl, into, size_t(size), &got);
    if (result == CURLE_OK) return got ? int(got) : -1;
    if (result != CURLE_AGAIN) return -1;
    curl_socket_t fd = CURL_SOCKET_BAD;
    curl_easy_getinfo(curl, CURLINFO_ACTIVESOCKET, &fd);
    if (fd == CURL_SOCKET_BAD) return -1;
    pollfd wait{fd, POLLIN, 0};
    poll(&wait, 1, waitMs);
    return 0;
}

bool Socket::write(const std::string& data) {
    size_t done = 0;
    for (int tries = 0; done < data.size() && tries < 200;) {
        size_t sent = 0;
        CURLcode result = curl_easy_send(curl, data.data() + done, data.size() - done, &sent);
        done += sent;
        if (result == CURLE_AGAIN) {
            tries++;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        } else if (result != CURLE_OK) {
            return false;
        }
    }
    return done == data.size();
}

static std::mt19937& dice() {
    static thread_local std::mt19937 made{std::random_device{}()};
    return made;
}

void Socket::frame(int kind, const std::string& data) {
    std::string out(1, char(0x80 | kind));
    if (data.size() < 126) out += char(0x80 | data.size());
    else {
        out += char(0x80 | 126);
        out += char(data.size() >> 8 & 255);
        out += char(data.size() & 255);
    }
    char mask[4];
    for (char& m : mask) out += m = char(dice()());
    for (size_t i = 0; i < data.size(); i++) out += char(data[i] ^ mask[i % 4]);
    write(out);
}

/** Opens the connection: an ordinary https request that asks to go on as a websocket, which the site answers with 101. */
bool Socket::connect(const std::string& host, const std::string& path, const std::atomic<bool>& stop) {
    left.clear();
    curl = prepare("https://" + host);
    if (!curl) return false;
    curl_easy_setopt(curl, CURLOPT_CONNECT_ONLY, 1L);
    CURLcode result = curl_easy_perform(curl);
    if (result != CURLE_OK) {
        logLine("Couldn't reach %s: %s", host.c_str(), curl_easy_strerror(result));
        return false;
    }
    // 16 random bytes, written the way the rules ask for.
    static const char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string key;
    for (int i = 0; i < 21; i++) key += letters[dice()() % 64];
    key += "A==";
    std::string login = cookie ? cookie() : "";
    if (!login.empty()) login = "\r\nCookie: " + login;
    if (!write("GET " + path + " HTTP/1.1\r\nHost: " + host + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + key +
               "\r\nSec-WebSocket-Version: 13\r\nOrigin: https://www.destiny.gg\r\nUser-Agent: DGG-PS5/0.1" + login + "\r\n\r\n")) return false;
    char part[4096];
    for (int waited = 0; waited < 20 && !stop;) {
        int got = read(part, sizeof part, 500);
        if (got < 0) return false;
        if (!got) waited++;
        left.append(part, size_t(got));
        size_t end = left.find("\r\n\r\n");
        if (end == std::string::npos) continue;
        bool agreed = left.compare(0, 12, "HTTP/1.1 101") == 0;
        if (!agreed) {
            logLine("%s refused: %s", host.c_str(), left.substr(0, 30).c_str());
            if (onRefused && left.size() > 12) onRefused(std::atoi(left.c_str() + 9));
        }
        left.erase(0, end + 4);
        return agreed;
    }
    return false;
}

/**
 * Takes in what arrives until the connection ends. Everything comes in pieces, each beginning with its kind and its length.
 * Kind 8 means goodbye, 9 asks if we're still here (10 is the answer), and 1 and 2 are messages, perhaps in several pieces.
 */
void Socket::listen(const std::atomic<bool>& stop) {
    std::string message;
    std::string part(65536, 0);
    int quiet = 0;
    auto awake = std::chrono::system_clock::now();
    while (!stop) {
        // Rest mode drops connections without saying so. A gap in time means it has just ended.
        auto clock = std::chrono::system_clock::now();
        if (clock - awake > std::chrono::seconds(20)) return;
        awake = clock;
        // Take apart every whole piece that has arrived.
        while (left.size() >= 2) {
            auto byte = [&](size_t i) { return (unsigned long long)(unsigned char)left[i]; };
            int kind = int(byte(0) & 15);
            bool last = byte(0) & 0x80, masked = byte(1) & 0x80;
            unsigned long long size = byte(1) & 127;
            size_t head = 2;
            if (size == 126) {
                if (left.size() < 4) break;
                size = byte(2) << 8 | byte(3);
                head = 4;
            } else if (size == 127) {
                if (left.size() < 10) break;
                size = 0;
                for (size_t i = 2; i < 10; i++) size = size << 8 | byte(i);
                head = 10;
            }
            if (masked || size > 16u << 20 || message.size() > 32u << 20) return;
            if (left.size() < head + size) break;
            std::string data = left.substr(head, size_t(size));
            left.erase(0, head + size_t(size));
            if (kind == 8) return;
            if (kind == 9) frame(10, data);
            if (kind > 2) continue;
            message += data;
            if (last) {
                onText(message);
                message.clear();
            }
        }
        if (onTurn && !onTurn()) return;
        int got = read(&part[0], int(part.size()), 100);
        if (got < 0) return;
        left.append(part, 0, size_t(got));
        quiet = got ? 0 : quiet + 1;
        // Nothing for 90 seconds, not even a check that we're here.
        if (quiet > 900) return;
    }
}

void Socket::run(const std::string& host, const std::string& path, const std::atomic<bool>& stop) {
    int failures = 0;
    while (!stop) {
        auto began = std::chrono::steady_clock::now();
        if (connect(host, path, stop)) {
            if (onOpen) onOpen();
            listen(stop);
        }
        if (curl) curl_easy_cleanup(curl);
        curl = nullptr;
        if (stop) return;
        if (onClose) onClose();
        failures = std::chrono::steady_clock::now() - began > std::chrono::seconds(30) ? 0 : std::min(failures + 1, 5);
        int wait = 500 + int(dice()() % unsigned(1500 << failures));
        logLine("%s disconnected, trying again in %d s", host.c_str(), wait / 1000);
        rest(wait, stop);
    }
}
