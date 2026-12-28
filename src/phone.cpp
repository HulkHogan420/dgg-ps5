// A very small web server for devices in the home. phone.h says what they may do.
#include "phone.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
#include "net.h"
#include "page.h"

static const int PORT = 8420;

/** This console's address in the home. Nothing is sent. */
static std::string ownAddress() {
    int file = socket(AF_INET, SOCK_DGRAM, 0);
    if (file < 0) return "";
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_port = htons(53);
    at.sin_addr.s_addr = htonl(0x01010101);
    socklen_t size = sizeof at;
    char text[INET_ADDRSTRLEN] = "";
    if (connect(file, reinterpret_cast<sockaddr*>(&at), sizeof at) == 0 && getsockname(file, reinterpret_cast<sockaddr*>(&at), &size) == 0)
        inet_ntop(AF_INET, &at.sin_addr, text, sizeof text);
    ::close(file);
    return text;
}

static bool atHome(const sockaddr_in& who) {
    uint32_t a = ntohl(who.sin_addr.s_addr);
    return a >> 24 == 10 || a >> 24 == 127 || a >> 20 == 0xAC1 || a >> 16 == 0xC0A8;
}

void Phone::renew() {
    std::random_device dice;
    std::string code;
    for (int i = 0; i < 6; i++) code += char('0' + dice() % 10);
    show.code = code;
    wrong = 0;
}

Phone::View Phone::view() {
    std::lock_guard<std::mutex> hold(lock);
    return show;
}

void Phone::panel(Panel next) {
    bool needed;
    {
        std::lock_guard<std::mutex> hold(lock);
        mode = next;
        show = View();
        secret.clear();
        if (next != Closed) renew();
        needed = next != Closed || !remote.empty();
    }
    attend(needed);
    if (next == Closed) return;
    std::string address = ownAddress();
    std::lock_guard<std::mutex> hold(lock);
    if (thread.joinable() && !address.empty()) show.address = address + ":" + std::to_string(PORT);
}

void Phone::remember(const std::string& kept) {
    bool needed;
    {
        std::lock_guard<std::mutex> hold(lock);
        remote = kept;
        show.joined = false;
        needed = mode != Closed || !remote.empty();
    }
    attend(needed);
}

bool Phone::paired() {
    std::lock_guard<std::mutex> hold(lock);
    return !remote.empty();
}

/** Answers the door only while there is someone to answer. */
void Phone::attend(bool needed) {
    // Closing needn't wait for the thread, but opening again must.
    if (!needed) { stopping = true; return; }
    if (thread.joinable() && !stopping) return;
    stop();
    listen();
}

/** Whether both are the same. Takes equally long however much of a guess is right. */
static bool matches(const std::string& given, const std::string& right) {
    if (right.empty() || given.size() != right.size()) return false;
    unsigned different = 0;
    for (size_t i = 0; i < right.size(); i++) different |= unsigned(given[i] ^ right[i]);
    return !different;
}

static std::string newSecret() {
    std::random_device dice;
    std::string secret;
    for (int i = 0; i < 32; i++) secret += "0123456789abcdef"[dice() % 16];
    return secret;
}

/** What is wrong with a code, or nothing if it lets a device in. Call while holding the lock. */
std::string Phone::wrongCode(const std::string& given, Panel at) {
    if (mode != at || show.code.empty()) return at == Login ? "First open the login screen on the TV." : "First open \"Play from your phone\" in the menu on the TV.";
    if (given != show.code) {
        // Nobody gets to try them all.
        if (++wrong < 5) return "That's not the code on the TV.";
        renew();
        return "Too many tries. There's a new code on the TV.";
    }
    wrong = 0;
    show.joined = true;
    return "";
}

int Phone::openDoor() {
    int door = socket(AF_INET, SOCK_STREAM, 0), on = 1;
    sockaddr_in here{};
    here.sin_family = AF_INET;
    here.sin_port = htons(PORT);
    here.sin_addr.s_addr = htonl(INADDR_ANY);
    if (door >= 0) setsockopt(door, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    if (door < 0 || bind(door, reinterpret_cast<sockaddr*>(&here), sizeof here) || ::listen(door, 16) || fcntl(door, F_SETFL, O_NONBLOCK) < 0) {
        if (door >= 0) ::close(door);
        return -1;
    }
    return door;
}

void Phone::listen() {
    if (thread.joinable()) return;
    int door = openDoor();
    if (door < 0) { logLine("The phone page couldn't start"); return; }
    stopping = false;
    thread = std::thread([this, door] { serve(door); });
}

void Phone::stop() {
    stopping = true;
    if (thread.joinable()) thread.join();
}

/** How long a request is in all, or 0 while its first part is still arriving. */
static size_t whole(const std::string& request) {
    size_t head = request.find("\r\n\r\n");
    if (head == std::string::npos) return 0;
    size_t length = 0;
    for (size_t at = request.find("\r\n"); at < head; at = request.find("\r\n", at + 2))
        if (strncasecmp(request.c_str() + at + 2, "content-length:", 15) == 0) length = size_t(std::max(0, std::atoi(request.c_str() + at + 17)));
    return head + 4 + std::min<size_t>(length, 1 << 20);
}

/**
 * Lets devices in through [door] and answers them, all in turn on one thread. A visitor first sends a question ([in]), then
 * gets the answer ([out]), and has ten seconds for both. Only devices in the home get in.
 */
void Phone::serve(int door) {
    // Browsers open several connections at once and leave some idle, so nobody may hold up the rest.
    struct Visitor { int file; std::string in, out; size_t done; std::chrono::steady_clock::time_point until; };
    std::vector<Visitor> visitors;
    auto awake = std::chrono::system_clock::now();
    bool broken = false;
    while (!stopping) {
        // Rest mode drops connections, perhaps without saying so. A gap in time means it has just ended.
        auto clock = std::chrono::system_clock::now();
        if (clock - awake > std::chrono::seconds(20)) broken = true;
        awake = clock;
        if (broken) {
            for (const Visitor& v : visitors) ::close(v.file);
            visitors.clear();
            if (door >= 0) ::close(door);
            door = openDoor();
            broken = door < 0;
            if (!broken) logLine("The phone page opened again");
            if (broken) { rest(3000, stopping); continue; }
        }
        std::vector<pollfd> wait{{door, short(visitors.size() < 32 ? POLLIN : 0), 0}};
        for (const Visitor& v : visitors) wait.push_back({v.file, short(v.out.empty() ? POLLIN : POLLOUT), 0});
        if (poll(wait.data(), wait.size(), 150) < 0) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        auto now = std::chrono::steady_clock::now();
        for (size_t i = visitors.size(); i-- > 0;) {
            Visitor& v = visitors[i];
            bool over = now > v.until;
            if (!over && wait[i + 1].revents) {
                if (v.out.empty()) {
                    char part[4096];
                    ssize_t got = recv(v.file, part, sizeof part, 0);
                    if (got == 0 || (got < 0 && errno != EAGAIN && errno != EINTR)) over = true;
                    else if (got > 0) v.in.append(part, size_t(got));
                    size_t need = whole(v.in);
                    if (need > 16384 || v.in.size() > 16384) over = true;
                    else if (need && v.in.size() >= need) v.out = answer(v.in);
                } else {
                    ssize_t sent = ::send(v.file, v.out.data() + v.done, v.out.size() - v.done, 0);
                    if (sent > 0) v.done += size_t(sent);
                    else if (errno != EAGAIN && errno != EINTR) over = true;
                    if (v.done == v.out.size()) { shutdown(v.file, SHUT_WR); over = true; }
                }
            }
            if (over) { ::close(v.file); visitors.erase(visitors.begin() + long(i)); }
        }
        if (wait[0].revents & (POLLERR | POLLHUP | POLLNVAL)) { broken = true; rest(1000, stopping); continue; }
        if (wait[0].revents & POLLIN) {
            sockaddr_in who{};
            socklen_t size = sizeof who;
            int file = accept(door, reinterpret_cast<sockaddr*>(&who), &size);
            if (file < 0) continue;
            if (!atHome(who) || fcntl(file, F_SETFL, O_NONBLOCK) < 0) ::close(file);
            else visitors.push_back({file, "", "", 0, now + std::chrono::seconds(10)});
        }
    }
    for (const Visitor& v : visitors) ::close(v.file);
    if (door >= 0) ::close(door);
}

/** One value out of a sent form, with its %20s and +s put back. */
std::string Phone::field(const std::string& form, const std::string& name) {
    for (size_t at = 0; at < form.size();) {
        size_t end = std::min(form.find('&', at), form.size());
        if (form.compare(at, name.size() + 1, name + "=") == 0) {
            std::string out;
            auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
            for (size_t i = at + name.size() + 1; i < end; i++) {
                if (form[i] == '+') out += ' ';
                else if (form[i] == '%' && i + 2 < end && digit(form[i + 1]) >= 0 && digit(form[i + 2]) >= 0) { out += char(digit(form[i + 1]) * 16 + digit(form[i + 2])); i += 2; }
                else out += form[i];
            }
            return out;
        }
        at = end + 1;
    }
    return "";
}

/** Whether the request carries the secret. Call while holding the lock. */
bool Phone::known(const std::string& head) {
    if (secret.empty()) return false;
    for (size_t at = head.find("\r\n"); at != std::string::npos; at = head.find("\r\n", at + 2)) {
        if (strncasecmp(head.c_str() + at + 2, "cookie:", 7)) continue;
        std::string line = head.substr(at + 9, head.find("\r\n", at + 2) - at - 9);
        size_t found = line.find("dgg_tv=");
        if (found == std::string::npos || line.size() - found - 7 < secret.size()) return false;
        return matches(line.substr(found + 7, secret.size()), secret);
    }
    return false;
}

/**
 * Works out the answer to one request. The order matters: first the page itself, which anyone at home may see while its panel
 * is open, then the two ways to get in with a code, then what a phone with the secret may do. What comes after that is only
 * for a browser that was let in.
 */
std::string Phone::answer(const std::string& request) {
    size_t end = request.find("\r\n\r\n"), space = request.find(' ');
    if (end == std::string::npos || space == std::string::npos) return "";
    std::string head = request.substr(0, end), form = request.substr(end + 4), method = head.substr(0, space);
    std::string path = head.substr(space + 1, head.find_first_of(" \r", space + 1) - space - 1);
    size_t mark = path.find('?');
    if (mark != std::string::npos) path.erase(mark);

    auto reply = [](const char* status, const char* kind, const std::string& body, const std::string& extra = "") {
        return std::string("HTTP/1.1 ") + status + "\r\nContent-Type: " + kind + "; charset=utf-8\r\nContent-Length: " + std::to_string(body.size()) +
            "\r\nConnection: close\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nX-Frame-Options: DENY\r\nX-Content-Type-Options: nosniff\r\n"
            "Content-Security-Policy: default-src 'none'; script-src 'self'; connect-src 'self'; style-src 'self'; form-action 'none'; base-uri 'none'; frame-ancestors 'none'\r\n" + extra + "\r\n" + body;
    };
    const char* plain = "text/plain";
    bool page;
    { std::lock_guard<std::mutex> hold(lock); page = mode == Login; }
    if (method == "GET" && page) {
        if (path == "/") return reply("200 OK", "text/html", PAGE_HTML);
        if (path == "/app.css") return reply("200 OK", "text/css", PAGE_CSS);
        if (path == "/app.js") return reply("200 OK", "text/javascript", PAGE_JS);
    }
    // Another website can't add this without the browser asking us first, which we never allow.
    bool ours = head.find("\r\nX-DGG: 1") != std::string::npos || head.find("\r\nx-dgg: 1") != std::string::npos;
    if (method == "POST" && !ours) return reply("403 Forbidden", plain, "Not here");
    if (method == "POST" && path == "/pair") {
        std::string given = field(form, "code");
        std::lock_guard<std::mutex> hold(lock);
        if (const std::string trouble = wrongCode(given, Login); !trouble.empty()) return reply("403 Forbidden", plain, trouble);
        if (secret.empty()) secret = newSecret();
        std::string cookie = "Set-Cookie: dgg_tv=" + secret + "; HttpOnly; SameSite=Strict; Path=/\r\n";
        return reply("200 OK", plain, "ok", cookie);
    }
    // DGG on a phone, which isn't a browser and has a secret of its own. It can't reach anything about the login.
    if (method == "POST" && path == "/remote/pair") {
        std::string given = field(form, "code"), fresh;
        {
            std::lock_guard<std::mutex> hold(lock);
            if (const std::string trouble = wrongCode(given, Remote); !trouble.empty()) return reply("403 Forbidden", plain, trouble);
            if (remote.empty()) remote = newSecret();
            fresh = remote;
        }
        if (onPaired) onPaired(fresh);
        return reply("200 OK", plain, fresh);
    }
    if (method == "POST" && path == "/remote/play") {
        {
            std::lock_guard<std::mutex> hold(lock);
            if (!matches(field(form, "secret"), remote)) return reply("401 Unauthorized", plain, "This phone isn't connected to the PS5 any more.");
        }
        std::string trouble = onPlay ? onPlay(field(form, "site"), field(form, "name")) : "Not now.";
        return trouble.empty() ? reply("200 OK", plain, "ok") : reply("409 Conflict", plain, trouble);
    }
    {
        std::lock_guard<std::mutex> hold(lock);
        if (!known(head)) return reply("401 Unauthorized", plain, "Type the code from the TV first.");
    }
    if (method == "GET" && path == "/state" && onState) return reply("200 OK", plain, onState());
    if (method == "POST" && path == "/key") {
        std::string key = field(form, "key");
        while (!key.empty() && std::strchr(" \t\r\n", key.back())) key.pop_back();
        key.erase(0, std::min(key.find_first_not_of(" \t\r\n"), key.size()));
        std::string trouble = key.empty() || !onKey ? "There's nothing written." : onKey(key);
        return trouble.empty() ? reply("200 OK", plain, "ok") : reply("409 Conflict", plain, trouble);
    }
    return reply("404 Not Found", plain, "Not here");
}
