#include "phone.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <random>
#include "net.h"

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

void Phone::open() {
    if (isOpen()) return;
    int door = socket(AF_INET, SOCK_STREAM, 0), on = 1;
    sockaddr_in here{};
    here.sin_family = AF_INET;
    here.sin_port = htons(PORT);
    here.sin_addr.s_addr = htonl(INADDR_ANY);
    if (door >= 0) setsockopt(door, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    bool good = door >= 0 && bind(door, reinterpret_cast<sockaddr*>(&here), sizeof here) == 0 && listen(door, 4) == 0;
    std::string address = ownAddress();
    {
        std::lock_guard<std::mutex> hold(lock);
        renew();
        show.address = good && !address.empty() ? address + ":" + std::to_string(PORT) : "";
    }
    if (!good) {
        logLine("The phone page couldn't start");
        if (door >= 0) ::close(door);
        return;
    }
    stopping = false;
    thread = std::thread([this, door] { serve(door); });
}

void Phone::close() {
    stopping = true;
    if (thread.joinable()) thread.join();
    std::lock_guard<std::mutex> hold(lock);
    show = View();
}

static bool ready(int file, short what, int ms) {
    pollfd wait{file, what, 0};
    return poll(&wait, 1, ms) > 0;
}

void Phone::serve(int door) {
    while (!stopping) {
        if (!ready(door, POLLIN, 150)) continue;
        sockaddr_in who{};
        socklen_t size = sizeof who;
        int visitor = accept(door, reinterpret_cast<sockaddr*>(&who), &size);
        if (visitor < 0) continue;
        if (atHome(who)) {
            std::string request;
            auto end = std::chrono::steady_clock::now() + std::chrono::seconds(3);
            size_t need = 0;
            while (!stopping && std::chrono::steady_clock::now() < end && request.size() < 16384) {
                if (!ready(visitor, POLLIN, 100)) continue;
                char part[2048];
                ssize_t got = recv(visitor, part, sizeof part, 0);
                if (got <= 0) break;
                request.append(part, size_t(got));
                size_t head = request.find("\r\n\r\n");
                if (head == std::string::npos) continue;
                if (!need) {
                    size_t length = 0;
                    for (size_t at = request.find("\r\n"); at < head; at = request.find("\r\n", at + 2))
                        if (strncasecmp(request.c_str() + at + 2, "content-length:", 15) == 0) length = size_t(std::max(0, std::atoi(request.c_str() + at + 17)));
                    need = head + 4 + std::min<size_t>(length, 16384);
                }
                if (request.size() >= need) break;
            }
            std::string reply = need && request.size() >= need ? answer(request) : "";
            for (size_t done = 0; done < reply.size() && std::chrono::steady_clock::now() < end + std::chrono::seconds(2);) {
                if (!ready(visitor, POLLOUT, 100)) continue;
                ssize_t sent = ::send(visitor, reply.data() + done, reply.size() - done, 0);
                if (sent <= 0) break;
                done += size_t(sent);
            }
        }
        shutdown(visitor, SHUT_WR);
        ::close(visitor);
    }
    ::close(door);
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

std::string Phone::answer(const std::string& request) {
    bool sent = request.compare(0, 7, "POST / ") == 0, asked = request.compare(0, 6, "GET / ") == 0;
    std::string form = sent ? request.substr(std::min(request.find("\r\n\r\n") + 4, request.size())) : "";
    std::string code, note;
    bool good = false;
    if (sent) {
        std::string given = field(form, "code");
        std::lock_guard<std::mutex> hold(lock);
        good = !show.code.empty() && given == show.code;
        if (good) { code = show.code; wrong = 0; }
        else {
            note = "That's not the code on the TV.";
            // Nobody gets to try them all.
            if (++wrong >= 5) { renew(); note = "Too many tries. There's a new code on the TV."; }
        }
    }
    if (good) {
        std::string key = field(form, "key"), text = field(form, "text");
        auto trim = [](std::string& s) {
            while (!s.empty() && std::strchr(" \t\r\n", s.back())) s.pop_back();
            s.erase(0, std::min(s.find_first_not_of(" \t\r\n"), s.size()));
        };
        trim(key);
        trim(text);
        if (!key.empty() && onKey) note = onKey(key);
        else if (!text.empty() && onSay) note = onSay(text);
    }
    std::string page = "<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'><title>DGG on PS5</title><style>"
        "body{background:#0b0d12;color:#e9edf5;font:18px system-ui;margin:0 auto;padding:24px;max-width:480px}"
        "input,textarea,button{box-sizing:border-box;width:100%;font:inherit;padding:14px;margin:8px 0;border-radius:12px;border:1px solid #2f3747;background:#171b25;color:inherit}"
        "button{background:#5cb0ff;color:#0b0d12;font-weight:700;border:0}p{color:#98a2b6}b{color:#f2c14e}</style><h1>DGG on PS5</h1>";
    if (!note.empty()) page += "<p><b>" + note + "</b></p>";
    std::string hidden = "<input type=hidden name=code value=" + code + ">";
    if (!good) page += "<form method=post><p>Type the code shown on your TV.</p><input name=code inputmode=numeric autocomplete=off maxlength=6 autofocus><button>Continue</button></form>";
    else page += "<form method=post>" + hidden + "<p>Write in chat</p><textarea name=text rows=3 maxlength=512></textarea><button>Send to chat</button></form>"
        "<form method=post>" + hidden + "<p>Log in: paste a login key from the Developer page of your destiny.gg profile.</p>"
        "<input name=key type=password autocomplete=off autocapitalize=off><button>Log in on the PS5</button></form>";
    if (!sent && !asked) page = "Not here";
    return std::string("HTTP/1.1 ") + (sent || asked ? "200 OK" : "404 Not Found") + "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " + std::to_string(page.size()) +
        "\r\nConnection: close\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nX-Frame-Options: DENY\r\nX-Content-Type-Options: nosniff\r\n"
        "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; form-action 'self'; frame-ancestors 'none'\r\n\r\n" + page;
}
