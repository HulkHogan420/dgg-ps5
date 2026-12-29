#pragma once
#include <SDL2/SDL.h>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>
#include "chat.h"
#include "column.h"
#include "common.h"
#include "emotes.h"
#include "kept.h"
#include "keyboard.h"
#include "phone.h"
#include "player.h"
#include "streams.h"
#include "text.h"
#include "thumbs.h"
#include "update.h"

/**
 * The whole app once the screen is there: what it knows, what the buttons do and what is drawn.
 * app.cpp keeps it going, buttons.cpp answers the controller and screens.cpp draws.
 */
class App {
public:
    App(Text& text, const std::string& folder, SDL_Window* window, SDL_Surface* screen, SDL_Surface* page);
    /** Starts everything that works in the background. */
    void start(const std::string& assets, const char* channel);
    /** Goes on until DGG is closed. */
    void run();
    void stop();
    /** For tests: buttons to press, where to save pictures, and after how many seconds to close. */
    const char *script = nullptr, *shot = nullptr;
    unsigned seconds = 0;

private:
    // ---- app.cpp: keeping up with chat, the streams and the clock
    void news(Uint32 now);
    void readChat(Uint32 now);
    void loginChanged(const Chat::View& freshChat, Uint32 now);
    void readTalks(Uint32 now);
    void readIgnored();
    void refreshEmotes();
    void refreshPeople(Uint32 now);
    void refreshStreams();
    void sentStream(Uint32 now);
    void arrival(Uint32 now);
    void announce(Uint32 now);
    void refreshOffers();
#ifdef DIAG
    void diagnose(Uint32 now);
#endif

    enum Panel { NOTHING, QUALITY, WRITING, PHONE, MENU, STREAMS, PICKING, MENTIONS, TALKS, TALK, SETTINGS, VOTING, PINNED, IGNORED, EMOTES, PEOPLE, PERSON, LIT, REMOTE };
    // ---- buttons.cpp: opening panels and doing things
    void tell(const std::string& words);
    void spread();
    void relight();
    void showPanel(Panel next);
    void whisper(const std::string& nick);
    void answer(const std::string& nick);
    int unread() const;
    std::vector<std::pair<Panel, std::string>> menu() const;
    void keepMenu();
    void openQuality();
    void openStreams();
    void openPicking();
    void openEmotes(bool fromKeys);
    void openPeople(const std::string& on);
    void closeEmotes(const std::string& name);
    void highlight(const std::string& nick);
    void addWord();
    void ignoreThem(const std::string& nick);
    /** What can be done with the chosen person. */
    enum Deed { MENTION, WHISPER_THEM, LIGHT, IGNORE };
    std::vector<std::pair<Deed, std::string>> deeds() const;

    // ---- buttons.cpp: the controller
    void controls(Uint32 now);
    void press(int button);
    void pressPanel(int button);
    void turn(int button, int count);
    void pressFinder(int button);
    void pressPeople(int button);
    void pressEmotes(int button);
    void pressMenu(int button);
    void pressStreams(int button);
    void pressPicking(int button);
    void pressPerson(int button);
    void pressLit(int button);
    void pressIgnored(int button);
    void pressMentions(int button);
    void pressTalks(int button);
    void pressPinned(int button);
    void pressTalk(int button);
    void pressVoting(int button);
    void pressSettings(int button);
    void pressQuality(int button);
    void pressWriting(int button);

    // ---- screens.cpp. [stage] is the screen without chat, [wide] by [high]
    void draw(Uint32 now);
    void drawVideo(Canvas& stage, int wide, int high);
    void drawInfo(Canvas& stage, int wide);
    void drawColumn(int side, Uint32 now);
    void drawPanel(Canvas& stage, int wide, int high, Uint32 now);
    void drawQuality(Canvas& stage, int wide, int high);
    void drawMenu(Canvas& stage, int wide, int high);
    void drawStreams(Canvas& stage, int wide);
    void drawTalks(Canvas& stage, int wide);
    void drawTalk(Canvas& stage, int wide);
    void drawIgnored(Canvas& stage, int wide);
    void drawEmotes(Canvas& stage, int wide, Uint32 now);
    void drawPeople(Canvas& stage, int wide);
    void drawPerson(Canvas& stage, int wide, int high);
    void drawLit(Canvas& stage, int wide);
    void drawSettings(Canvas& stage, int wide, int high);
    void drawPinned(Canvas& stage, int wide);
    void drawVoting(Canvas& stage, int wide);
    void drawPhone(Canvas& stage, int wide);
    void drawRemote(Canvas& stage, int wide);
    void drawNotices(Canvas& stage, int wide);
    int fitting(const std::string& words, int size, int room);

    // ---- What the app is made of
    Text& text;
    const std::string folder;
    SDL_Window* window;
    SDL_Surface *screen, *page;
    Canvas canvas;
    std::vector<uint8_t> columnDots;
    Player player;
    Streams streams{player};
    Chat chat;
    Emotes emotes;
    Thumbs thumbs;
    Updates updates;
    // Set by the phone's page on another thread.
    std::mutex freshLock;
    std::string freshKey;
    /** What a phone asked to play, or without a name if nothing. */
    Channel freshStream;
    std::atomic<int> loginNow{Chat::View::Out};
    Phone phone;
#ifndef __PROSPERO__
    /** Tests can use a made-up chat: the second and then the line. */
    std::vector<std::pair<int, std::string>> made;
#endif
    ChatColumn column{text, emotes};

    // ---- What it knows right now
    Look look;
    // What was starred and what should stand out.
    std::vector<std::string> favorites, words, litPeople, stars;
    Streams::View show;
    unsigned chatVersion = 0, showVersion = 0;
    bool chatOn = true, paused = false, running = true, again = true, columnAgain = true, wasWaiting = false;
    Uint32 infoUntil = 0, quitUntil = 0, held = 0, tick = 0, report = 0, scrolledAt = 0;
    int direction = 0, stick = 0, lean = 0;
    std::shared_ptr<Picture> last;
    Panel panel = NOTHING;
    int choice = 0;
    Panel menuOn = NOTHING;
    Keyboard keyboard;
    std::string sentLast, notice, me;
    bool chatReady = false;
    Chat::View::Login login = Chat::View::Out;
    Uint32 noticeUntil = 0, columnDrawn = 0;
    unsigned emotesDrawn = 0, offeredEmotes = 0;
    std::string offeredFor;
    // Whispers: who the keyboard is writing to, or empty for chat, and what was begun for each.
    std::string whisperTo, talkWith, chatDraft;
    /** By the name in small letters, as it can be written both ways. */
    std::map<std::string, std::string> whisperDrafts;
    std::vector<Talk> talks;
    unsigned talksVersion = 0, thumbsDrawn = 0, listDrawn = 0, mentionsKnown = 0, mentionsRead = 0, troublesKnown = 0, whispersKnown = 0;
    std::vector<std::shared_ptr<const Message>> mentions;
    std::vector<Channel> channels;
    std::shared_ptr<const Poll> poll;
    std::shared_ptr<const Message> pinned;
    /** The last poll that was on, as chat sends it again after connecting again. */
    std::string pollKnown;
    long long pollEnds = 0, pollSecond = -1;
    unsigned arrivalsKnown = 0;
    Uint32 loginSeen = 0;
    // Ignoring takes two presses.
    std::vector<std::string> ignored;
    std::string sureOf;
    Uint32 sureUntil = 0;
    unsigned ignoredKnown = 0;
    // The list of emotes: what is searched for, and where a chosen one goes.
    Keyboard finder;
    std::vector<const Emote*> grid;
    std::string gridFor, listFor;
    bool seeking = false, listFromKeys = false, listMoving = false;
    unsigned gridEmotes = 0;
    int gridColumns = 6, gridRows = 6;
    Uint32 gridDrawn = 0;
    // Who is in chat, and the one that was chosen.
    std::vector<Present> crowd;
    std::string crowdFor;
    Uint32 crowdAt = 0;
    Present person;
    int crowdRows = 10;
    // A small card in the corner. [from] is who whispered, if that's what it is about.
    struct { std::string title, from; std::shared_ptr<const Message> message; Uint32 until = 0; } popup;
    /** The title of the card that says Destiny is live. ◀ goes to him while it is there. */
    static constexpr const char* LIVE_NOW = "Destiny is live   ◀  Watch";
    /** Whether the title and the question to close were on screen last time. */
    bool hadInfo = false, hadAsking = false;
    Uint32 began = 0;
};
