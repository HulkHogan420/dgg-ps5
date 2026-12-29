// DGG for PS5: Destiny's stream and others from Kick, Twitch, YouTube, linkers.ooo and AngelThump, with the live chat beside it.
// This file only gets it going: app.h says where the rest is.
#include <SDL2/SDL.h>
#include <SDL2/SDL_main.h>
#include <sys/stat.h>
#include <csignal>
#include <cstdlib>
#include <string>
#include "app.h"
#include "diag.h"
#include "net.h"

#ifdef TILE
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

static bool there(const std::string& path) {
    struct stat about;
    return stat(path.c_str(), &about) == 0;
}

#ifdef DIAG
// A test copy that reports each start-up step, and where a crash happened.
#include <atomic>
#include <csetjmp>
#include <pthread.h>
extern "C" void diagImports(void);
extern "C" size_t memory_taken(void);
extern "C" int sceKernelAvailableFlexibleMemorySize(size_t*);
void memoryLine() {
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
void App::diagnose(Uint32 now) {
    static Uint32 told = 0;
    if (now - told > 5000) {
        told = now;
        memoryLine();
        static int stuck = 0;
        stuck = diagInside ? stuck + 1 : 0;
        if (stuck == 2 || stuck == 4) pthread_kill(diagThread, SIGUSR1);
        logLine("so far: %d pictures shown, %d skipped, sound level %.2f, %d controllers", player.shown.load(), player.dropped.load(), player.soundLevel(), SDL_NumJoysticks());
    }
}
#endif

/**
 * Finds the app's folder, then opens the log, screen, sound, controller, fonts and network, and hands over to App.
 * Each STEP is written down in a test copy, to see how far it came.
 */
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
    logLine("DGG %s starting", VERSION);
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

    STEP("fonts");
    Text text;
    if (!text.start(assets)) {
        logLine("The assets folder is missing beside the app");
        return 1;
    }
    STEP("network");
    netStart(assets);
    App app(text, folder, window, screen, page);
    const char* channel = std::getenv("DGG_CHANNEL");
    app.shot = std::getenv("DGG_SHOT");
    app.script = std::getenv("DGG_KEYS");
    if (!app.script) app.script = DGG_SCRIPT;
    app.seconds = std::getenv("DGG_SECONDS") ? unsigned(std::atoi(std::getenv("DGG_SECONDS"))) : DGG_LIMIT;
    app.start(assets, channel ? channel : DGG_CHANNEL);
    app.run();
    app.stop();
    SDL_Quit();
    logLine("Closed");
#ifdef TILE
    sceSystemServiceLoadExec("exit", nullptr);
#endif
    return 0;
}
