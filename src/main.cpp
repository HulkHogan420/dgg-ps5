// DGG for PS5: Destiny's stream on Kick with the live chat beside it.
#include <SDL2/SDL.h>
#include <SDL2/SDL_main.h>
#include <sys/stat.h>
#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>
#include "chat.h"
#include "emotes.h"
#include "json.h"
#include "keyboard.h"
#include "net.h"
#include "phone.h"
#include "player.h"
#include "streams.h"
#include "text.h"
extern "C" {
#include <libavutil/frame.h>
}

#ifdef __PROSPERO__
extern "C" int sceSystemServicePowerTick(void);
extern "C" int sceSystemServiceLoadExec(const char*, const char**);
#endif

// A test copy can be built to close by itself after this many seconds.
#ifndef DGG_LIMIT
#define DGG_LIMIT 0
#endif
// A test copy can also press buttons by itself, the same way as DGG_KEYS.
#ifndef DGG_SCRIPT
#define DGG_SCRIPT nullptr
#endif
#ifndef DGG_CHANNEL
#define DGG_CHANNEL "destiny"
#endif

static const int W = 1920, H = 1080, SIDE = 480;
static const Colour BACK{0x0B, 0x0D, 0x12}, BAR{0x11, 0x14, 0x1C}, CARD{0x17, 0x1B, 0x25}, RAISED{0x22, 0x28, 0x36}, WHITE{0xE9, 0xED, 0xF5},
    QUIET{0x98, 0xA2, 0xB6}, ACCENT{0x5C, 0xB0, 0xFF}, LIVE{0xE5, 0x38, 0x3B}, MINE{0x1B, 0x2A, 0x3D}, GREEN{0x8B, 0xC3, 0x4A}, GOLD{0xF2, 0xC1, 0x4E};

static std::string grouped(int number) {
    std::string s = std::to_string(number);
    for (int i = int(s.size()) - 3; i > 0; i -= 3) s.insert(size_t(i), ",");
    return s;
}

// ---- The chat column ------------------------------------------------------------------------

struct Piece { std::string text; Colour colour; bool bold; int x; const Emote* emote = nullptr; };
using Line = std::vector<Piece>;

class ChatColumn {
public:
    ChatColumn(Text& text, Emotes& emotes) : text(text), emotes(emotes) {}
    /** Whether an emote on screen is still playing. */
    bool moving = false;

    void update(Chat::View&& fresh) {
        // While chat reconnects it doesn't say who we are, but that hasn't changed.
        if (!fresh.me.empty() || fresh.login == Chat::View::Out || fresh.login == Chat::View::Refused) me = fresh.me;
        // While reading back, the messages stay put and new ones wait.
        if (scroll > 0) {
            waiting = std::move(fresh);
            hasWaiting = true;
        } else view = std::move(fresh);
    }
    void move(int by) {
        scroll = std::max(0, std::min(scroll + by, longest));
        if (scroll == 0) newest();
    }
    void newest() {
        scroll = 0;
        if (hasWaiting) view = std::move(waiting);
        hasWaiting = false;
    }
    bool back() const { return scroll > 0; }

    void draw(Canvas& to, int left) {
        const int size = 25, pad = 22, room = to.w - left - pad * 2;
        to.fill(left, 0, to.w - left, to.h, BAR);
        moving = false;
        const Uint32 now = SDL_GetTicks();
        if (since.size() > 700) since.clear();
        const Chat::View& latest = hasWaiting ? waiting : view;
        text.draw(to, left + pad, 24, "Chat", 30, WHITE, true);
        std::string people = latest.connected ? grouped(latest.people) + " people" : "Connecting...";
        text.draw(to, to.w - pad - text.width(people, 23), 30, people, 23, QUIET);
        int top = 80, bottom = to.h - 24;
        to.fill(left, top - 2, to.w - left, 2, RAISED);
        if (latest.pinned) {
            std::vector<Line> lines;
            lay(*latest.pinned, size, room - 24, lines);
            if (lines.size() > 4) lines.resize(4);
            int tall = height(lines) + 46;
            to.rounded(left + 12, top + 12, to.w - left - 24, tall, 12, RAISED);
            text.draw(to, left + pad + 4, top + 18, "PINNED", 17, GOLD, true);
            int y = top + 42;
            for (const Line& line : lines) { put(to, left + pad + 4, y, line, size, 0, to.h, 1u << 30); y += height(line); }
            top += tall + 20;
        }
        if (view.messages.empty()) {
            text.draw(to, left + pad, top + 20, latest.connected ? "No messages yet" : "Joining chat...", size, QUIET);
            return;
        }
        // From the newest upwards, as far as the screen goes.
        const int gap = 9;
        int y = bottom + scroll;
        bool reachedTop = true;
        std::vector<Line> lines;
        for (size_t i = view.messages.size(); i-- > 0;) {
            if (y < top) { reachedTop = false; break; }
            lines.clear();
            const Message& message = *view.messages[i];
            lay(message, size, message.kind == Message::Special ? room - 16 : room, lines);
            int tall = height(lines);
            y -= tall;
            int x = left + pad;
            if (message.kind == Message::Special) {
                int a = std::max(top, y - 4), b = std::min(bottom, y + tall + 4);
                if (b > a) { to.fill(left + 12, a, to.w - left - 24, b - a, RAISED); to.fill(left + 12, a, 4, b - a, GOLD); }
                x += 8;
            } else if (message.kind == Message::Said && message.nick != me && Chat::mentions(message.text, me)) {
                int a = std::max(top, y - 4), b = std::min(bottom, y + tall + 4);
                if (b > a) { to.fill(left, a, to.w - left, b - a, MINE); to.fill(left, a, 5, b - a, ACCENT); }
            }
            // Emotes play from when the message came, and again when it changes.
            auto& seen = since[message.id];
            if (seen.first != message.change) seen = {message.change, now};
            int at = y;
            for (const Line& line : lines) { put(to, x, at, line, size, top, bottom, now - seen.second); at += height(line); }
            y -= gap;
        }
        longest = reachedTop ? std::max(0, scroll - (y + gap - top)) : scroll + 4000;
        if (scroll > longest) scroll = longest;
        if (scroll > 0) {
            std::string label = hasWaiting ? "New messages  ○" : "Newest  ○";
            int wide = text.width(label, 22, true) + 40, x = left + (to.w - left - wide) / 2;
            to.rounded(x, to.h - 76, wide, 48, 22, ACCENT);
            text.draw(to, x + 20, to.h - 67, label, 22, BACK, true);
        }
    }

private:
    static int height(const Line& line) {
        int most = Text::line(25);
        for (const Piece& piece : line) if (piece.emote) most = std::max(most, piece.emote->h + 4);
        return most;
    }
    static int height(const std::vector<Line>& lines) {
        int total = 0;
        for (const Line& line : lines) total += height(line);
        return total;
    }

    void put(Canvas& to, int x, int y, const Line& line, int size, int top, int bottom, Uint32 age) {
        int tall = height(line);
        for (const Piece& piece : line) {
            if (!piece.emote) { text.draw(to, x + piece.x, y + (tall - Text::line(size)) / 2, piece.text, size, piece.colour, piece.bold, top, bottom); continue; }
            int at = y + (tall - piece.emote->h) / 2;
            // Only what can be seen is fetched and played.
            if (at + piece.emote->h <= top || at >= bottom) continue;
            if (auto picture = emotes.picture(piece.emote)) to.stamp(picture->at(age, moving).data(), x + piece.x, at, piece.emote->w, piece.emote->h, top, bottom);
        }
    }

    /** Splits a message into lines that fit. */
    void lay(const Message& m, int size, int room, std::vector<Line>& lines) {
        int x = 0;
        lines.emplace_back();
        auto add = [&](const std::string& words, Colour colour, bool bold, bool pictures = false) {
            size_t at = 0;
            while (at < words.size()) {
                size_t end = words.find(' ', at);
                bool space = end != std::string::npos;
                std::string word = words.substr(at, space ? end - at + 1 : std::string::npos);
                at = space ? end + 1 : words.size();
                if (const Emote* emote = pictures ? emotes.find(space ? word.substr(0, word.size() - 1) : word) : nullptr) {
                    if (x > 0 && x + emote->w > room) { lines.emplace_back(); x = 0; }
                    lines.back().push_back({"", colour, bold, x, emote});
                    x += emote->w + text.width(" ", size);
                    continue;
                }
                int wide = text.width(space ? word.substr(0, word.size() - 1) : word, size, bold);
                if (x > 0 && x + wide > room) { lines.emplace_back(); x = 0; }
                // A word longer than a whole line, such as a link.
                while (x + wide > room) {
                    size_t cut = 0, next = 0;
                    int sofar = 0;
                    while (next < word.size()) {
                        size_t from = next;
                        Text::next(word, next);
                        sofar += text.width(word.substr(from, next - from), size, bold);
                        if (x + sofar > room) break;
                        cut = next;
                    }
                    if (!cut) cut = next;
                    if (cut >= word.size()) break;
                    lines.back().push_back({word.substr(0, cut), colour, bold, x});
                    word.erase(0, cut);
                    lines.emplace_back();
                    x = 0;
                    wide = text.width(word, size, bold);
                }
                int full = text.width(word, size, bold);
                Line& line = lines.back();
                bool joined = !line.empty() && !line.back().emote && line.back().bold == bold && !std::memcmp(&line.back().colour, &colour, sizeof colour);
                if (joined) line.back().text += word;
                else line.push_back({word, colour, bold, x});
                x += full;
            }
        };
        if (m.kind == Message::Notice) add(m.text, QUIET, false, true);
        else if (m.kind == Message::Special) add(m.text, WHITE, true, true);
        else if (m.combo > 1) {
            add(m.text + " ", WHITE, false, true);
            add("x" + std::to_string(m.combo), GOLD, true);
        } else {
            add(m.nick + (m.action ? " " : ": "), m.moderator ? GOLD : m.subscriber ? ACCENT : QUIET, true);
            add(m.text, m.text == "<message removed>" ? QUIET : m.green ? GREEN : WHITE, false, true);
        }
    }

    Text& text;
    Emotes& emotes;
    std::unordered_map<unsigned, std::pair<unsigned, Uint32>> since;
    Chat::View view, waiting;
    std::string me;
    bool hasWaiting = false;
    int scroll = 0, longest = 0;
};

// ---- What the buttons do --------------------------------------------------------------------

enum Button { NONE = -1, CROSS = 0, CIRCLE = 1, SQUARE = 2, TRIANGLE = 3, TOUCH = 4, OPTIONS = 6, L1 = 9, R1 = 10, UP = 11, DOWN = 12, LEFT = 13, RIGHT = 14 };

/** A USB keyboard or the TV's own remote. */
static int fromKey(SDL_Keycode key) {
    switch (key) {
        case SDLK_RETURN: case SDLK_SPACE: case SDLK_AUDIOPLAY: return CROSS;
        case SDLK_BACKSPACE: case SDLK_AC_BACK: return CIRCLE;
        case SDLK_q: return SQUARE;
        case SDLK_c: case SDLK_TAB: return TRIANGLE;
        case SDLK_i: return TOUCH;
        case SDLK_w: return R1;
        case SDLK_ESCAPE: return OPTIONS;
        case SDLK_UP: return UP;
        case SDLK_DOWN: return DOWN;
        case SDLK_LEFT: return LEFT;
        case SDLK_RIGHT: return RIGHT;
        default: return NONE;
    }
}

static bool there(const std::string& path) {
    struct stat about;
    return stat(path.c_str(), &about) == 0;
}

// ---- What is remembered ---------------------------------------------------------------------

/** Where the login key and the secret of let-in devices are kept: two files, "login" and "phone". */
static std::vector<std::string> places(const std::string& folder, const char* name) {
#ifdef TILE
    return {std::string("/download0/") + name, folder + "/" + name};
#else
    return {folder + "/" + name};
#endif
}

static std::string recall(const std::string& folder, const char* name) {
    for (const std::string& place : places(folder, name)) if (FILE* f = std::fopen(place.c_str(), "r")) {
        char text[200] = "";
        size_t got = std::fread(text, 1, sizeof text - 1, f);
        std::fclose(f);
        if (Chat::plausible(std::string(text, got))) return std::string(text, got);
    }
    return "";
}

/** Nothing to keep means forgetting it. */
static bool keep(const std::string& folder, const char* name, const std::string& value) {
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

#ifndef __PROSPERO__
static void save(const Canvas& c, const std::string& path) {
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fprintf(f, "P6 %d %d 255\n", c.w, c.h);
        for (int y = 0; y < c.h; y++) for (int x = 0; x < c.w; x++) std::fwrite(c.dots + y * c.pitch + x * 4, 1, 3, f);
        std::fclose(f);
    }
}
#endif

#ifdef DIAG
// A test copy that reports each start-up step, and where a crash happened.
#include <atomic>
#include <csetjmp>
#include <pthread.h>
extern "C" void diagImports(void);
extern "C" size_t memory_taken(void);
extern "C" int sceKernelAvailableFlexibleMemorySize(size_t*);
static void memoryLine() {
    size_t left = 0;
    sceKernelAvailableFlexibleMemorySize(&left);
    logLine("memory: %zu MB taken, %zu MB left", memory_taken() >> 20, left >> 20);
}
extern "C" void diagLine(const char* name, const void* linked, const void* looked) {
    logLine("import %s %p %p", name, linked, looked);
}
int main(int, char**);
static void crashed(int kind, siginfo_t* about, void* context) {
    auto base = reinterpret_cast<uintptr_t>(&main);
    logLine("CRASH signal %d at address %p, main is at %#lx", kind, about ? about->si_addr : nullptr, base);
    auto* words = static_cast<uintptr_t*>(context);
    for (int i = 0; context && i < 64; i++) if (words[i]) logLine("  context %d: %#lx", i, words[i]);
    _Exit(1);
}
extern pthread_t diagThread;
extern std::atomic<bool> diagInside;
/** Runs on a stuck thread: lists where it is and which calls led there. */
static void whereabouts(int, siginfo_t*, void* context) {
    auto* words = static_cast<uintptr_t*>(context);
    logLine("STUCK at %#lx, main is at %#lx", words[28], reinterpret_cast<uintptr_t>(&main));
    uintptr_t frame = words[17];
    for (int i = 0; i < 24 && frame > 0x10000 && frame % 8 == 0; i++) {
        auto* here = reinterpret_cast<uintptr_t*>(frame);
        if (!here[1]) break;
        logLine("  from %#lx", here[1]);
        if (here[0] <= frame || here[0] - frame > 0x100000) break;
        frame = here[0];
    }
}
#define STEP(name) (logLine("step: %s", name), memoryLine())
#else
#define STEP(name)
#endif

int main(int argc, char** argv) {
    // The app's own folder: given by the launcher, where we were started, or the usual place.
    // Some launchers put it first in the list and others second.
    std::string folder = ".";
    auto complete = [&] { return there(folder + "/assets/NotoSans-Regular.ttf"); };
    for (int i = 0; i < argc && i < 2 && !complete(); i++) {
        folder = argv[i] ? argv[i] : ".";
        size_t slash = folder.rfind('/');
        if (!complete() && slash != std::string::npos) folder.erase(slash);
    }
    for (const char* usual : {".", "/app0", "/data/homebrew/DGG", "/mnt/usb0/homebrew/DGG", "/mnt/usb1/homebrew/DGG"})
        if (!complete()) folder = usual;
    // A tile app may not be allowed to write in its own folder.
    if (!logOpen(folder + "/dgg.log")) logOpen("/download0/dgg.log");
    logLine("DGG 0.7 starting");
    std::string assets = folder + "/assets";
    logLine("Running from %s", folder.c_str());
#ifdef DIAG
    diagImports();
    logLine("imports listed");
    struct sigaction watch{};
    watch.sa_sigaction = crashed;
    watch.sa_flags = SA_SIGINFO;
    for (int kind : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGSYS, SIGABRT}) sigaction(kind, &watch, nullptr);
    watch.sa_sigaction = whereabouts;
    sigaction(SIGUSR1, &watch, nullptr);
    STEP("crash report on");
#endif
    // A dropped connection must not close the app.
    std::signal(SIGPIPE, SIG_IGN);

    STEP("hints");
    SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0");
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    STEP("screen");
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        logLine("No screen: %s", SDL_GetError());
        return 1;
    }
    STEP("sound");
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) logLine("No sound: %s", SDL_GetError());
    STEP("controller");
    if (SDL_InitSubSystem(SDL_INIT_JOYSTICK) != 0) logLine("No controller: %s", SDL_GetError());
    STEP("window");
    SDL_Window* window = SDL_CreateWindow("DGG", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, W, H, 0);
    SDL_Surface* screen = window ? SDL_GetWindowSurface(window) : nullptr;
    SDL_Surface* page = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_ABGR8888);
    if (!screen || !page) {
        logLine("No screen: %s", SDL_GetError());
        return 1;
    }
    SDL_SetSurfaceBlendMode(page, SDL_BLENDMODE_NONE);
    SDL_ShowCursor(SDL_DISABLE);
    logLine("Screen %dx%d", screen->w, screen->h);
    Canvas canvas{static_cast<uint8_t*>(page->pixels), W, H, page->pitch};
    std::vector<uint8_t> columnDots(size_t(SIDE) * H * 4);
    Canvas columnPage{columnDots.data(), SIDE, H, SIDE * 4};

    STEP("fonts");
    Text text;
    if (!text.start(assets)) {
        logLine("The assets folder is missing beside the app");
        return 1;
    }
    STEP("network");
    netStart(assets);
    Player player;
    Streams streams(player);
    Chat chat;
    const char* channel = std::getenv("DGG_CHANNEL");
    const char* shot = std::getenv("DGG_SHOT");
    const char* script = std::getenv("DGG_KEYS");
    if (!script) script = DGG_SCRIPT;
    unsigned seconds = std::getenv("DGG_SECONDS") ? unsigned(std::atoi(std::getenv("DGG_SECONDS"))) : DGG_LIMIT;
    STEP("player");
    player.start(assets);
    STEP("chat");
    std::string savedKey = recall(folder, "login");
    if (!savedKey.empty()) chat.login(savedKey);
    chat.start();
    Emotes emotes;
    emotes.start();
    Phone phone;
    std::mutex freshLock;
    std::string freshKey;
    phone.onKey = [&](const std::string& key) -> std::string {
        if (!Chat::plausible(key)) return "That doesn't look like a login key. Copy the whole key and nothing else.";
        std::lock_guard<std::mutex> hold(freshLock);
        freshKey = key;
        chat.login(key);
        return "";
    };
    phone.onSay = [&](const std::string& words) -> std::string {
        return chat.say(words) ? "" : "Not sent. DGG isn't connected to chat right now.";
    };
    phone.onChat = [&](const std::string& run, unsigned after) { return chat.since(run, after); };
    phone.onPeople = [&] { return chat.everyone(); };
    phone.onEmotes = [&] { return emotes.page(); };
    phone.onSecret = [&](const std::string& secret) { if (!keep(folder, "phone", secret)) logLine("Couldn't remember the phone"); };
    phone.start(recall(folder, "phone"));
    STEP("streams");
    streams.start(channel ? channel : DGG_CHANNEL);

    STEP("loop");
    ChatColumn column(text, emotes);
    Streams::View show;
    unsigned chatVersion = 0, showVersion = 0;
    bool chatOn = true, paused = false, running = true, again = true, columnAgain = true, wasWaiting = false;
    Uint32 infoUntil = SDL_GetTicks() + 8000, quitUntil = 0, held = 0, tick = 0, report = SDL_GetTicks(), scrolledAt = 0;
    int direction = 0, stick = 0, lean = 0;
    std::shared_ptr<Picture> last;
    enum Panel { NOTHING, QUALITY, WRITING, PHONE } panel = NOTHING;
    int choice = 0;
    Keyboard keyboard;
    std::string sentLast, notice, me;
    bool chatReady = false;
    Chat::View::Login login = Chat::View::Out;
    Uint32 noticeUntil = 0, columnDrawn = 0;
    unsigned emotesDrawn = 0, offeredEmotes = 0;
    std::string offeredFor;
    const Uint32 began = SDL_GetTicks();

    auto tell = [&](const std::string& words) { notice = words; noticeUntil = SDL_GetTicks() + 5000; again = true; };
    auto showPanel = [&](Panel next) {
        if ((next == PHONE) != (panel == PHONE)) phone.panel(next == PHONE);
        panel = next;
        if (next == WRITING) offeredFor = "\x01";
        else if (!offeredFor.empty()) { offeredFor.clear(); keyboard.offer({}); }
        if (next == WRITING && !chatOn) { chatOn = true; player.space(W - SIDE, (W - SIDE) * 9 / 16); columnAgain = true; }
    };

    // The buttons while a menu, the keyboard or the phone panel is open.
    auto pressPanel = [&](int button) {
        if (button == CIRCLE || button == OPTIONS) { showPanel(NOTHING); return; }
        if (panel == QUALITY) {
            int count = int(show.sizes.size());
            if (button == SQUARE) showPanel(NOTHING);
            else if (count && (button == UP || button == DOWN)) choice = (choice + (button == UP ? -1 : 1) + count) % count;
            else if (count && button == CROSS) {
                streams.quality(show.sizes[size_t(std::min(choice, count - 1))]);
                showPanel(NOTHING);
            }
        } else if (panel == WRITING) {
            switch (button) {
                case UP: keyboard.move(0, -1); break;
                case DOWN: keyboard.move(0, 1); break;
                case LEFT: keyboard.move(-1, 0); break;
                case RIGHT: keyboard.move(1, 0); break;
                case SQUARE: keyboard.remove(); break;
                case TRIANGLE: keyboard.write(" "); break;
                case L1: keyboard.capital(); break;
                case R1: keyboard.accept(); break;
                case CROSS:
                    switch (keyboard.press()) {
                        case Keyboard::Send:
                            if (keyboard.words.find_first_not_of(' ') == std::string::npos) break;
                            if (!chat.say(keyboard.words)) { tell("Chat isn't connected right now. Try again in a moment."); break; }
                            sentLast = keyboard.words;
                            keyboard.words.clear();
                            column.newest();
                            columnAgain = true;
                            showPanel(NOTHING);
                            break;
                        case Keyboard::UsePhone: showPanel(PHONE); break;
                        case Keyboard::LogOut:
                            if (!keyboard.sure) { keyboard.sure = true; break; }
                            keyboard.sure = false;
                            keyboard.words.clear();
                            sentLast.clear();
                            keep(folder, "login", "");
                            phone.forget();
                            chat.login("");
                            showPanel(NOTHING);
                            tell("Logged out");
                            break;
                        default: break;
                    }
                    break;
            }
        }
    };

    auto press = [&](int button) {
        Uint32 now = SDL_GetTicks();
        again = true;
        if (panel != NOTHING) { pressPanel(button); return; }
        if (button != OPTIONS) quitUntil = 0;
        switch (button) {
            case CROSS:
                paused = !paused;
                // Live video can't wait for us, so going on means going to the live moment.
                if (paused) streams.pause(); else streams.restart();
                infoUntil = now + 4000;
                break;
            case CIRCLE: column.newest(); columnAgain = true; infoUntil = now; break;
            case SQUARE:
                if (paused || !show.live || show.sizes.empty()) { tell("There's nothing playing to change the quality of"); break; }
                choice = int(std::find(show.sizes.begin(), show.sizes.end(), show.height) - show.sizes.begin()) % int(show.sizes.size());
                showPanel(QUALITY);
                break;
            case R1: showPanel(login == Chat::View::In ? WRITING : PHONE); break;
            case TRIANGLE:
                chatOn = !chatOn;
                player.space(chatOn ? W - SIDE : W, chatOn ? (W - SIDE) * 9 / 16 : H);
                infoUntil = now + 4000;
                break;
            case TOUCH: infoUntil = infoUntil > now ? now : now + 8000; break;
            case OPTIONS:
                if (quitUntil > now) running = false;
                quitUntil = now + 4000;
                break;
            case UP: case DOWN:
                if (chatOn) { column.move(button == UP ? 120 : -120); columnAgain = true; }
                break;
            case LEFT: case RIGHT:
                paused = false;
                streams.step(button == LEFT ? -1 : 1);
                infoUntil = now + 6000;
                break;
        }
    };

    while (running) {
        Uint32 now = SDL_GetTicks();
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
                case SDL_QUIT: running = false; break;
                case SDL_JOYDEVICEADDED: SDL_JoystickOpen(event.jdevice.which); logLine("Controller connected"); break;
                case SDL_JOYDEVICEREMOVED:
                    if (SDL_Joystick* gone = SDL_JoystickFromInstanceID(event.jdevice.which)) SDL_JoystickClose(gone);
                    direction = stick = lean = 0;
                    break;
                case SDL_JOYBUTTONDOWN:
                    press(event.jbutton.button);
                    if (event.jbutton.button == UP || event.jbutton.button == DOWN || (panel == WRITING && (event.jbutton.button == LEFT || event.jbutton.button == RIGHT || event.jbutton.button == SQUARE))) { direction = event.jbutton.button; held = now + 350; }
                    break;
                case SDL_JOYBUTTONUP: if (event.jbutton.button == direction) direction = 0; break;
                case SDL_JOYAXISMOTION:
                    // The left stick works like the arrows, in menus and on the keyboard.
                    if (event.jaxis.axis < 2 && panel != NOTHING) {
                        bool across = event.jaxis.axis == 0;
                        int value = event.jaxis.value, to = value < 0 ? (across ? LEFT : UP) : (across ? RIGHT : DOWN);
                        if (std::abs(value) > 20000 && !lean) { lean = to; press(to); direction = to; held = now + 350; }
                        else if (std::abs(value) < 12000 && lean && (across ? lean == LEFT || lean == RIGHT : lean == UP || lean == DOWN)) { if (direction == lean) direction = 0; lean = 0; }
                    } else if (event.jaxis.axis < 2 && std::abs(event.jaxis.value) < 12000) lean = 0;
                    if (event.jaxis.axis == 3) stick = std::abs(event.jaxis.value) > 9000 ? event.jaxis.value : 0;
                    break;
                case SDL_KEYDOWN: press(fromKey(event.key.keysym.sym)); break;
            }
        }
        // Held left, right and delete only repeat on the keyboard: elsewhere they'd skip channels.
        if (direction != UP && direction != DOWN && panel != WRITING) direction = 0;
        if (direction && SDL_TICKS_PASSED(now, held)) { press(direction); held = now + (panel == NOTHING ? 60 : 110); }
        if (stick && chatOn && now - scrolledAt >= 16) {
            column.move(-stick * 30 / 32768);
            scrolledAt = now;
            again = columnAgain = true;
        }
        // Tests press buttons with DGG_KEYS, such as "20:3 25:6": the second, then the button.
        if (script && *script) {
            int when = 0, button = 0, used = 0;
            if (std::sscanf(script, "%d:%d%n%*[ ,]%n", &when, &button, &used, &used) >= 2 && now - began >= Uint32(when) * 1000) { press(button); script += used; }
        }
        if (seconds && now - began > seconds * 1000) running = false;
#ifdef __PROSPERO__
        // Stops the console from dimming the screen while the video plays.
        if (!paused && show.live && now - tick > 20000) { sceSystemServicePowerTick(); tick = now; }
#else
        (void)tick;
#endif

        Chat::View freshChat;
        if (chat.changed(chatVersion, freshChat)) {
#ifndef __PROSPERO__
            // Shows the keyboard in tests. Nothing can be sent this way: chat itself stays logged out.
            if (const char* as = std::getenv("DGG_PRETEND")) { freshChat.login = Chat::View::In; freshChat.me = std::strcmp(as, "1") ? as : "tester"; }
#endif
            if (!freshChat.trouble.empty() && freshChat.trouble != notice) {
                tell(freshChat.trouble);
                // Gives the words back, so they needn't be written again.
                if (keyboard.words.empty() && sentLast == freshChat.said) keyboard.words = sentLast;
            }
            me = freshChat.me;
            chatReady = freshChat.connected;
            if (freshChat.login != login) {
                login = freshChat.login;
                std::string key;
                if (login == Chat::View::In || login == Chat::View::Refused) { std::lock_guard<std::mutex> hold(freshLock); key.swap(freshKey); }
                if (login == Chat::View::In) {
                    logLine("Logged in to chat");
                    bool kept = key.empty() || keep(folder, "login", key);
                    tell("Logged in as " + me + (kept ? "" : ", but only until DGG closes: the key couldn't be saved"));
                } else if (login == Chat::View::Refused) {
                    logLine("Chat didn't accept the login key");
                    tell(key.empty() ? "DGG no longer accepts your saved login key. Press R1 to log in again." : "DGG didn't accept that login key");
                }
                if (panel == WRITING && login != Chat::View::In) showPanel(NOTHING);
            }
            column.update(std::move(freshChat)); again = columnAgain = true; }
        if (streams.changed(showVersion, show)) again = true;
        if (emotes.version() != emotesDrawn) { emotesDrawn = emotes.version(); again = columnAgain = true; }
        if (panel == WRITING) {
            if (keyboard.words != offeredFor || emotes.version() != offeredEmotes) {
                offeredFor = keyboard.words;
                offeredEmotes = emotes.version();
                size_t at = keyboard.words.find_last_of(' ');
                std::string word = at == std::string::npos ? keyboard.words : keyboard.words.substr(at + 1);
                // Four fit. Half are for names, unless there aren't enough of one kind.
                bool only = word[0] == '@';
                std::vector<std::string> offers = emotes.startingWith(word, 4), names;
                if (only || word.size() > 1) names = chat.names(only ? word.substr(1) : word, 4);
                offers.resize(std::min(offers.size(), 4 - std::min<size_t>(names.size(), 2)));
                names.resize(std::min(names.size(), 4 - offers.size()));
                offers.insert(offers.end(), names.begin(), names.end());
                keyboard.offer(std::move(offers), names.size());
                again = true;
            }
        } else if (!offeredFor.empty()) {
            offeredFor.clear();
            keyboard.offer({});
        }
        // Moving emotes: 20 times a second is plenty for them.
        if (chatOn && column.moving && now - columnDrawn >= 50) again = columnAgain = true;
        bool waiting = player.waiting();
        if (waiting != wasWaiting) again = true;
        wasWaiting = waiting;
        std::shared_ptr<Picture> picture = player.picture();
        if (picture != last) again = true;
        last = picture;
        bool info = infoUntil > now, asking = quitUntil > now;
        static bool hadInfo = false, hadAsking = false;
        if (info != hadInfo || asking != hadAsking) again = true;
        hadInfo = info;
        hadAsking = asking;
        if (!notice.empty() && now >= noticeUntil) { notice.clear(); again = true; }
        if (now - report > 60000) {
            report = now;
            if (show.live && !paused) logLine("Last minute: %d pictures shown, %d skipped", player.shown.exchange(0), player.dropped.exchange(0));
        }
#ifdef DIAG
        static Uint32 told = 0;
        if (now - told > 5000) {
            told = now;
            memoryLine();
            static int stuck = 0;
            stuck = diagInside ? stuck + 1 : 0;
            if (stuck == 2 || stuck == 4) pthread_kill(diagThread, SIGUSR1);
            logLine("so far: %d pictures shown, %d skipped, sound level %.2f, %d controllers", player.shown.load(), player.dropped.load(), player.soundLevel(), SDL_NumJoysticks());
        }
#endif
        if (!again) { SDL_Delay(4); continue; }
        again = false;

        const int wide = chatOn ? W - SIDE : W, high = chatOn ? wide * 9 / 16 : H;
        if (chatOn) canvas.fill(0, high, wide, H - high, BACK);
        if (picture && !paused) {
            int w = picture->w, h = picture->h, x = std::max(0, (wide - w) / 2), y = std::max(0, (high - h) / 2);
            if (w < wide || h < high) canvas.fill(0, 0, wide, high, Colour{0, 0, 0});
            canvas.copy(picture->frame->data[0], picture->frame->linesize[0], x, y, std::min(w, wide), std::min(h, high));
        } else {
            canvas.fill(0, 0, wide, high, CARD);
        }
        std::string middle = paused ? "Paused" : !show.status.empty() ? show.status : waiting ? "Loading..." : "";
        if (!middle.empty()) {
            int size = 40, long_ = text.width(middle, size, true), x = (wide - long_) / 2, y = high / 2 - 30;
            if (picture && !paused) canvas.rounded(x - 36, y - 18, long_ + 72, 90, 24, Colour{0, 0, 0, 170});
            text.draw(canvas, x, y, middle, size, WHITE, true);
            if (paused) {
                std::string hint = "✕  Go back to live";
                text.draw(canvas, (wide - text.width(hint, 26)) / 2, y + 64, hint, 26, QUIET);
            } else if (!show.live && show.status.find("offline") != std::string::npos) {
                std::string hint = "It will start by itself when the stream does.   ◀ ▶  See what chat is watching";
                text.draw(canvas, (wide - text.width(hint, 26)) / 2, y + 64, hint, 26, QUIET);
            }
        }

        // The name, title and buttons: always under the video, or over it for a moment.
        if (chatOn || info) {
            int x = 48, y = chatOn ? high + 34 : H - 224, room = wide - 96;
            if (!chatOn) canvas.fill(0, H - 250, W, 250, Colour{BACK.r, BACK.g, BACK.b, 215});
            int right = x;
            if (show.live) {
                canvas.rounded(x, y + 6, 84, 40, 10, LIVE);
                text.draw(canvas, x + 16, y + 10, "LIVE", 24, WHITE, true);
                right += 104;
            }
            right = text.draw(canvas, right, y, show.name.empty() ? "DGG" : show.name, 38, WHITE, true);
            if (show.live) {
                std::string facts = grouped(show.viewers) + " watching on Kick" + (show.height > 1 ? "   " + std::to_string(show.height) + "p" : "");
                text.draw(canvas, right + 28, y + 11, facts, 26, QUIET);
            }
            text.draw(canvas, x, y + 62, text.fit(show.title, 30, room), 30, WHITE);
            std::string help = std::string(paused ? "✕ Play" : "✕ Pause") + "     △ " + (chatOn ? "Hide chat" : "Show chat") + "     □ Quality     R1 " + (login == Chat::View::In ? "Write" : "Log in") + "     ◀ ▶ Channel" +
                (chatOn ? "     ▲ ▼ Scroll chat" : "") + "     Options  Close";
            text.draw(canvas, x, y + 132, text.fit(help, 24, room), 24, QUIET);
        }
        if (chatOn) {
            if (columnAgain) {
                columnDrawn = now;
                columnAgain = false;
#ifdef DIAG
                Uint64 from = SDL_GetPerformanceCounter();
#endif
                column.draw(columnPage, 0);
#ifdef DIAG
                static double total = 0, most = 0;
                static int count = 0;
                double took = double(SDL_GetPerformanceCounter() - from) * 1000 / double(SDL_GetPerformanceFrequency());
                total += took; most = std::max(most, took);
                if (++count == 100) { logLine("chat drawn 100 times: %.2f ms each, slowest %.2f ms", total / 100, most); total = most = 0; count = 0; }
#endif
            }
            canvas.copy(columnDots.data(), SIDE * 4, W - SIDE, 0, SIDE, H);
        }
        if (panel == QUALITY && show.sizes.empty()) showPanel(NOTHING);
        if (panel == QUALITY) {
            int count = int(show.sizes.size()), tall = 150 + count * 68, x = (wide - 480) / 2, y = std::max(20, (high - tall) / 2);
            choice = std::min(choice, count - 1);
            canvas.rounded(x, y, 480, tall, 24, BAR);
            text.draw(canvas, x + 36, y + 24, "Picture quality", 34, WHITE, true);
            for (int i = 0; i < count; i++) {
                int at = y + 88 + i * 68;
                bool on = i == choice;
                canvas.rounded(x + 24, at, 432, 60, 14, on ? ACCENT : CARD);
                text.draw(canvas, x + 48, at + 9, std::to_string(show.sizes[size_t(i)]) + "p", 30, on ? BACK : WHITE, true);
                if (show.sizes[size_t(i)] == show.height) text.draw(canvas, x + 432 - text.width("Playing", 24), at + 14, "Playing", 24, on ? BACK : QUIET);
            }
            text.draw(canvas, x + 36, y + tall - 48, "✕ Choose     ○ Close", 24, QUIET);
        } else if (panel == WRITING) {
            const Colour colours[5] = {BAR, RAISED, WHITE, QUIET, ACCENT};
            keyboard.draw(canvas, text, 0, H - Keyboard::HIGH, W - SIDE, me, colours);
        } else if (panel == PHONE) {
            Phone::View page = phone.view();
            bool in = login == Chat::View::In;
            int x = (wide - 1080) / 2, y = 150;
            canvas.rounded(x, y, 1080, 640, 24, BAR);
            text.draw(canvas, x + 48, y + 36, in ? "Chat on your phone or laptop" : "Log in to chat", 42, WHITE, true);
            if (page.address.empty()) text.draw(canvas, x + 48, y + 130, "The page for your phone couldn't start. Close this and try again.", 28, WHITE);
            else {
                text.draw(canvas, x + 48, y + 116, "1   On a phone or laptop on the same Wi-Fi, open this in the browser:", 28, QUIET);
                text.draw(canvas, x + 92, y + 158, "http://" + page.address, 44, ACCENT, true);
                text.draw(canvas, x + 48, y + 242, "2   Type this code there:", 28, QUIET);
                text.draw(canvas, x + 92, y + 284, page.code.substr(0, 3) + " " + page.code.substr(3), 52, GOLD, true);
                text.draw(canvas, x + 48, y + 376, in ? "3   Live chat opens there. It keeps working after you close this." : "3   On destiny.gg, open your profile, then Developer, and make a login key.", 28, QUIET);
                if (!in) text.draw(canvas, x + 92, y + 416, "Paste it into the page that opened.", 28, QUIET);
            }
            std::string state = in ? (page.joined ? "Connected. " : "") + std::string("Logged in as ") + me + "." : login == Chat::View::Checking ? "Checking the key..." : login == Chat::View::Refused ? "DGG didn't accept that key. Try again." :
                chatReady ? (page.joined ? "Connected. Waiting for your key..." : "Waiting for your phone or laptop...") : "Connecting to chat...";
            text.draw(canvas, x + 48, y + 500, state, 30, in ? GREEN : WHITE, true);
            text.draw(canvas, x + 48, y + 572, "○ Close", 24, QUIET);
        }
        if (!notice.empty() && !asking) {
            int long_ = text.width(notice, 30, true), x = std::max(20, (wide - long_) / 2);
            canvas.rounded(x - 32, 48, long_ + 64, 76, 22, RAISED);
            text.draw(canvas, x, 64, notice, 30, WHITE, true);
        }
        if (asking) {
            std::string ask = "Press Options again to close DGG";
            int long_ = text.width(ask, 34, true), x = (W - long_) / 2;
            canvas.rounded(x - 40, 60, long_ + 80, 88, 24, RAISED);
            text.draw(canvas, x, 80, ask, 34, WHITE, true);
        }
        SDL_BlitSurface(page, nullptr, screen, nullptr);
        SDL_UpdateWindowSurface(window);
#ifndef __PROSPERO__
        // Tests save the screen here every five seconds.
        static Uint32 saved = 0;
        if (shot && (now - began) / 5000 != saved) {
            saved = (now - began) / 5000;
            save(canvas, std::string(shot) + "-" + std::to_string(saved * 5) + ".ppm");
        }
#else
        (void)shot;
#endif
    }
    logLine("Closing: %d pictures shown, %d skipped, sound level %.2f", player.shown.load(), player.dropped.load(), player.soundLevel());
    phone.stop();
    emotes.stop();
    streams.stop();
    chat.stop();
    last = nullptr;
    player.shutdown();
    SDL_Quit();
    logLine("Closed");
#ifdef TILE
    sceSystemServiceLoadExec("exit", nullptr);
#endif
    return 0;
}
