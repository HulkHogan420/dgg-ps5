// The log and everything that goes over the internet, apart from the video itself.
#pragma once
#include <atomic>
#include <functional>
#include <string>

/** Writes to dgg.log beside the app. Never pass it whole addresses: some hold keys. */
void logLine(const char* format, ...) __attribute__((format(printf, 1, 2)));
bool logOpen(const std::string& path);

/** The folder with the fonts and the list of trusted certificates. */
void netStart(const std::string& assets);

/** Gives the page, or false. [status] is 0 if there was no answer. */
bool httpGet(const std::string& url, std::string& body, long* status = nullptr);
/** The same, but sends JSON first. [header] is one more line for the site, such as "Name: value". */
bool httpPost(const std::string& url, const std::string& json, const std::string& header, std::string& body, long* status = nullptr);

/** Stays connected to a wss:// address until [stop], trying again when it drops. */
class Socket {
public:
    std::function<void()> onOpen, onClose;
    std::function<void(const std::string&)> onText;
    /** Called several times a second while connected; false closes the connection. */
    std::function<bool()> onTurn;
    /** Gives the login cookie to connect with, or nothing. Never logged. */
    std::function<std::string()> cookie;
    /** The site said no to connecting, with this answer number. */
    std::function<void(int)> onRefused;

    /** Returns only after [stop] turns true. */
    void run(const std::string& host, const std::string& path, const std::atomic<bool>& stop);
    /** Only from inside onText or onTurn. */
    void send(const std::string& text) { frame(1, text); }

private:
    void* curl = nullptr;
    bool connect(const std::string& host, const std::string& path, const std::atomic<bool>& stop);
    void listen(const std::atomic<bool>& stop);
    bool write(const std::string& data);
    /** Bytes read, 0 for nothing yet, -1 when closed. */
    int read(char* into, int size, int waitMs);
    void frame(int kind, const std::string& data);
    std::string left;
};

/** Sleeps, but wakes when [stop] turns true. */
void rest(int ms, const std::atomic<bool>& stop);
