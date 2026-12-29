// Keeps the app going: starts everything, then takes in what is new from chat, the streams and the clock.
// The other two parts of App are buttons.cpp and screens.cpp.
#include "app.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include "diag.h"
#include "net.h"

#ifdef __PROSPERO__
extern "C" int sceSystemServicePowerTick(void);
#endif

App::App(Text& text, const std::string& folder, SDL_Window* window, SDL_Surface* screen, SDL_Surface* page)
    : text(text), folder(folder), window(window), screen(screen), page(page), canvas{static_cast<uint8_t*>(page->pixels), W, H, page->pitch}, columnDots(size_t(MOST_SIDE) * H * 4) {}

/**
 * Starts every part in turn, says what to do when a phone asks for something, and puts back what was kept from last time.
 * The phone calls from another thread, so what it asks is only noted here. The main loop picks it up.
 */
void App::start(const std::string& assets, const char* channel) {
    STEP("player");
    player.start(assets);
    STEP("chat");
    // Until the list of emotes arrives, any single word counts.
    chat.isEmote = [&](const std::string& word) { return !emotes.version() || emotes.find(word); };
    for (const std::string& name : recallList(folder, "ignored")) chat.ignore(name, true);
    std::string savedKey = recall(folder, "login");
    if (!savedKey.empty()) chat.login(savedKey);
#ifndef __PROSPERO__
    // Tests can use a made-up chat from a file, with the second and then the line. The real chat is then left alone.
    if (const char* file = std::getenv("DGG_LINES")) {
        std::ifstream in(file);
        for (std::string line; std::getline(in, line);) made.push_back({std::atoi(line.c_str()), line.substr(line.find(' ') + 1)});
    } else
#endif
    chat.start();
    thumbs.start();
    emotes.start();
    updates.start(folder, VERSION);
    phone.onKey = [&](const std::string& key) -> std::string {
        if (!Chat::plausible(key)) return "That doesn't look like a login key. Copy the whole key and nothing else.";
        std::lock_guard<std::mutex> hold(freshLock);
        freshKey = key;
        chat.login(key);
        loginNow = Chat::View::Checking;
        return "";
    };
    phone.onState = [&]() -> std::string {
        const int now = loginNow;
        return now == Chat::View::In ? "in" : now == Chat::View::Checking ? "checking" : now == Chat::View::Refused ? "refused" : "out";
    };
    phone.onPlay = [&](const std::string& site, const std::string& name) -> std::string {
        Channel wanted;
        wanted.platform = site;
        wanted.id = wanted.name = name;
        if (!wanted.plain()) return "DGG on the PS5 doesn't understand that.";
        if (!wanted.playable()) return "DGG on the PS5 can't play that one.";
        std::lock_guard<std::mutex> hold(freshLock);
        freshStream = wanted;
        return "";
    };
    phone.onPaired = [&](const std::string& secret) { if (!keep(folder, "remote", secret)) logLine("The connected phone is remembered only until DGG closes"); };
    if (const std::string kept = recall(folder, "remote"); !kept.empty()) phone.remember(kept);
    // Version 1.6 and before kept a secret for devices that could chat.
    keep(folder, "phone", "");
    STEP("streams");
    streams.start(channel);

    STEP("loop");
    look = Look::from(recall(folder, "settings"));
    column.size = look.letters();
    column.always = look.always;
    column.censor = look.censor;
    chat.filter(look.nsfw, look.nsfl);
    favorites = recallList(folder, "favorites");
    words = recallList(folder, "words");
    litPeople = recallList(folder, "people");
    relight();
    column.hidden = recall(folder, "hidden");
    chat.ignoring(ignoredKnown, ignored);
    finder.finding = true;
    infoUntil = SDL_GetTicks() + 8000;
    report = began = SDL_GetTicks();
}

/** The main loop: buttons first, then what is new, and it draws only if something changed. */
void App::run() {
    while (running) {
        const Uint32 now = SDL_GetTicks();
        controls(now);
        if (seconds && now - began > seconds * 1000) running = false;
#ifdef __PROSPERO__
        // Stops the console from dimming the screen while the video plays.
        if (!paused && show.live && now - tick > 20000) { sceSystemServicePowerTick(); tick = now; }
#else
        (void)tick;
#endif

#ifndef __PROSPERO__
        while (!made.empty() && now - began >= Uint32(made[0].first) * 1000) { chat.line(made[0].second); made.erase(made.begin()); }
        if (std::getenv("DGG_LINES")) for (const std::string& out : chat.take()) logLine("TEST would send %s", out.c_str());
#endif
        news(now);
        if (!again) { SDL_Delay(4); continue; }
        again = false;
        draw(now);
    }
}

void App::stop() {
    logLine("Closing: %d pictures shown, %d skipped, sound level %.2f", player.shown.load(), player.dropped.load(), player.soundLevel());
    phone.stop();
    emotes.stop();
    thumbs.stop();
    updates.stop();
    streams.stop();
    chat.stop();
    last = nullptr;
    player.shutdown();
}

/** Looks for anything that is different from what is on screen. */
void App::news(Uint32 now) {
    readChat(now);
    readTalks(now);
    readIgnored();
    refreshEmotes();
    refreshPeople(now);
    if (panel == EMOTES && listMoving && now - gridDrawn >= 50) again = true;
    if (loginSeen && now >= loginSeen) {
        loginSeen = 0;
        if (panel == PHONE && login == Chat::View::In) showPanel(NOTHING);
    }
    if (popup.until && now >= popup.until) { popup.until = 0; popup.message = nullptr; again = true; }
    refreshStreams();
    sentStream(now);
    arrival(now);
    announce(now);
    if (thumbs.version() != thumbsDrawn) { thumbsDrawn = thumbs.version(); if (panel == STREAMS) again = true; }
    if (poll && !poll->ended && Chat::clockNow() / 1000 != pollSecond) { pollSecond = Chat::clockNow() / 1000; again = columnAgain = true; }
    if (const bool was = show.live; streams.changed(showVersion, show)) {
        again = true;
        // It may have taken a while to load, so the title starts its time now.
        if (show.live && !was) infoUntil = std::max(infoUntil, now + 8000);
    }
    if (emotes.version() != emotesDrawn) { emotesDrawn = emotes.version(); again = columnAgain = true; }
    refreshOffers();
    // Moving emotes: 20 times a second is plenty for them.
    if (chatOn && column.moving && now - columnDrawn >= 50) again = columnAgain = true;
    bool waiting = player.waiting();
    if (waiting != wasWaiting) again = true;
    wasWaiting = waiting;
    std::shared_ptr<Picture> picture = player.picture();
    if (picture != last) again = true;
    last = picture;
    bool info = infoUntil > now, asking = quitUntil > now;
    if (info != hadInfo || asking != hadAsking) again = true;
    hadInfo = info;
    hadAsking = asking;
    if (!notice.empty() && now >= noticeUntil) { notice.clear(); again = true; }
    if (now - report > 60000) {
        report = now;
        if (show.live && !paused) logLine("Last minute: %d pictures shown, %d skipped", player.shown.exchange(0), player.dropped.exchange(0));
    }
#ifdef DIAG
    diagnose(now);
#endif
}

/**
 * Takes over what is new in chat, and works out what that means here: words that chat refused and are given back,
 * new mentions and polls, and a panel that must close because what it showed is gone.
 */
void App::readChat(Uint32 now) {
    Chat::View freshChat;
    if (!chat.changed(chatVersion, freshChat)) return;
#ifndef __PROSPERO__
    // Shows the keyboard in tests. Nothing can be sent this way: chat itself stays logged out.
    if (const char* as = std::getenv("DGG_PRETEND")) { freshChat.login = Chat::View::In; freshChat.me = std::strcmp(as, "1") ? as : "tester"; }
#endif
    if (freshChat.troubles != troublesKnown) {
        troublesKnown = freshChat.troubles;
        tell(freshChat.trouble);
        // Gives the words back, so they needn't be written again. A whisper goes back only to its own place.
        if (!freshChat.failedTo.empty()) {
            if (small(whisperTo) == small(freshChat.failedTo)) { if (keyboard.words.empty()) keyboard.words = freshChat.failedText; }
            else if (std::string& draft = whisperDrafts[small(freshChat.failedTo)]; draft.empty()) draft = freshChat.failedText;
        } else if (!sentLast.empty() && sentLast == freshChat.said) {
            std::string& draft = whisperTo.empty() ? keyboard.words : chatDraft;
            if (draft.empty()) draft = sentLast;
        }
    }
    mentions = freshChat.mentions;
    // Someone else logged in, or nobody is, so the count began again.
    if (freshChat.mentioned < mentionsKnown) mentionsKnown = mentionsRead = 0;
    if (freshChat.mentioned != mentionsKnown) {
        const int newer = int(freshChat.mentioned - mentionsKnown);
        mentionsKnown = freshChat.mentioned;
        if (panel == MENTIONS) { mentionsRead = mentionsKnown; if (choice) choice = std::min(choice + newer, int(mentions.size()) - 1); }
        // With chat on screen it is highlighted there already.
        if (look.popups && !chatOn && !mentions.empty()) { popup.title = "Your name in chat"; popup.from.clear(); popup.message = mentions.back(); popup.until = now + 8000; }
    }
    const bool freshPoll = freshChat.poll && !freshChat.poll->ended && (freshChat.poll->question != pollKnown || std::llabs(freshChat.poll->ends - pollEnds) > 10000);
    if (freshPoll) { pollKnown = freshChat.poll->question; pollEnds = freshChat.poll->ends; }
    if (freshPoll && look.popups && !chatOn) {
        auto about = std::make_shared<Message>();
        about->kind = Message::Notice;
        about->text = freshChat.poll->question;
        popup.title = "New poll   L1  Vote";
        popup.from.clear();
        popup.message = about;
        popup.until = now + 10000;
    }
    poll = column.poll = freshChat.poll;
    if (panel == VOTING && !poll) showPanel(NOTHING);
    pinned = freshChat.pinned;
    if (panel == PINNED && !pinned) showPanel(NOTHING);
    me = freshChat.me;
    chatReady = freshChat.connected;
    loginNow = freshChat.login;
    if (freshChat.login != login) loginChanged(freshChat, now);
    column.update(std::move(freshChat));
    again = columnAgain = true;
}

void App::loginChanged(const Chat::View& freshChat, Uint32 now) {
    login = freshChat.login;
    std::string key;
    if (login == Chat::View::In || login == Chat::View::Refused) { std::lock_guard<std::mutex> hold(freshLock); key.swap(freshKey); }
    if (login == Chat::View::In) {
        logLine("Logged in to chat");
        // Long enough for the phone to hear of it too.
        if (panel == PHONE) loginSeen = now + 4000;
        bool kept = key.empty() || keep(folder, "login", key);
        tell("Logged in as " + me + (kept ? "" : ", but only until DGG closes: the key couldn't be saved"));
    } else if (login == Chat::View::Refused) {
        logLine("Chat didn't accept the login key");
        tell(key.empty() ? "DGG no longer accepts your saved login key. Press R1 to log in again." : "DGG didn't accept that login key");
    }
    if (login != Chat::View::In) { listFor.clear(); listFromKeys = false; }
    if ((panel == WRITING || panel == TALKS || panel == TALK || panel == MENTIONS) && login != Chat::View::In) showPanel(NOTHING);
}

void App::readTalks(Uint32 now) {
    const std::string talkOn = panel == TALKS && size_t(choice) < talks.size() ? talks[size_t(choice)].nick : "";
    if (!chat.talks(talksVersion, talks)) return;
    // The chosen one stays chosen when a new whisper moves another to the top.
    if (!talkOn.empty()) for (size_t i = 0; i < talks.size(); i++) if (talks[i].nick == talkOn) choice = int(i);
    if (panel == TALK) chat.read(talkWith);
    unsigned waitingNow = unsigned(unread());
    if (waitingNow > whispersKnown && !talks.empty() && panel != TALKS && !(panel == TALK && small(talks[0].nick) == small(talkWith)) && look.popups) {
        // Others in the room can see the TV, so only the name is shown.
        popup.title = "Whisper from " + talks[0].nick;
        popup.from = talks[0].nick;
        popup.message = nullptr;
        popup.until = now + 8000;
    }
    whispersKnown = waitingNow;
    again = true;
}

void App::readIgnored() {
    if (!chat.ignoring(ignoredKnown, ignored)) return;
    if (!keepList(folder, "ignored", ignored)) tell("The ignored people are remembered only until DGG closes");
    if (panel == IGNORED && ignored.empty()) showPanel(NOTHING);
    // What they just wrote may still be in the corner.
    popup.until = 0;
    popup.message = nullptr;
    again = true;
}

/** Finds the emotes again when something else is searched for, or their list has changed. */
void App::refreshEmotes() {
    if (panel != EMOTES || (finder.words == gridFor && emotes.version() == gridEmotes)) return;
    const bool changed = finder.words != gridFor;
    const Emote* on = size_t(choice) < grid.size() ? grid[size_t(choice)] : nullptr;
    gridFor = finder.words;
    gridEmotes = emotes.version();
    grid = emotes.with(gridFor);
    // Starred ones come first. Starring one leaves it where it is until the list is opened again.
    if (changed) stars = favorites;
    std::stable_partition(grid.begin(), grid.end(), [&](const Emote* e) { return std::find(stars.begin(), stars.end(), e->name) != stars.end(); });
    // The chosen one stays chosen if one that can't be shown drops out.
    auto found = changed ? grid.end() : std::find(grid.begin(), grid.end(), on);
    choice = changed ? 0 : found != grid.end() ? int(found - grid.begin()) : std::max(0, std::min(choice, int(grid.size()) - 1));
    again = true;
}

void App::refreshPeople(Uint32 now) {
    if (panel != PEOPLE || (finder.words == crowdFor && now - crowdAt <= 5000)) return;
    // The chosen one stays chosen while others come and go.
    const std::string on = finder.words == crowdFor && size_t(choice) < crowd.size() ? crowd[size_t(choice)].nick : "";
    crowdFor = finder.words;
    crowdAt = now;
    crowd = chat.everyone(crowdFor);
    choice = on.empty() ? 0 : std::max(0, std::min(choice, int(crowd.size()) - 1));
    for (size_t i = 0; i < crowd.size(); i++) if (crowd[i].nick == on) choice = int(i);
    again = true;
}

void App::refreshStreams() {
    if (streams.listVersion() == listDrawn) return;
    listDrawn = streams.listVersion();
    if (panel == STREAMS) {
        // The chosen one stays chosen when the order changes.
        Channel on = size_t(choice) < channels.size() ? channels[size_t(choice)] : Channel();
        channels = streams.list();
        choice = std::min(choice, int(channels.size()) - 1);
        for (size_t i = 0; i < channels.size(); i++) if (channels[i].same(on.platform, on.id)) choice = int(i);
        again = true;
    }
}

/** Plays what a connected phone chose. */
void App::sentStream(Uint32 now) {
    Channel wanted;
    { std::lock_guard<std::mutex> hold(freshLock); std::swap(wanted, freshStream); }
    if (wanted.id.empty()) return;
    // The list knows it by its proper name.
    for (const Channel& c : streams.list()) if (c.same(wanted.platform, wanted.id)) wanted = c;
    paused = false;
    streams.choose(wanted);
    if (panel == STREAMS || panel == QUALITY || panel == REMOTE) showPanel(NOTHING);
    infoUntil = now + 6000;
    tell("From your phone: " + wanted.name);
}

/** Says when Destiny goes live, unless he is on already. */
void App::arrival(Uint32 now) {
    if (streams.arrivals() == arrivalsKnown) return;
    arrivalsKnown = streams.arrivals();
    if (!look.popups || (show.platform == "kick" && show.channel == "destiny")) return;
    popup.title = LIVE_NOW;
    popup.from.clear();
    popup.message = nullptr;
    for (const Channel& c : streams.list()) if (c.same("kick", "destiny") && !c.title.empty()) {
        auto about = std::make_shared<Message>();
        about->kind = Message::Notice;
        about->text = c.title;
        popup.message = about;
    }
    popup.until = now + 12000;
    again = true;
}

/** Says once that there is a newer version. The menu goes on saying it. */
void App::announce(Uint32 now) {
    // Other cards are about something happening right now, so they go first.
    if (!look.popups || popup.until || panel != NOTHING) return;
    const std::string version = updates.untold();
    if (version.empty()) return;
    updates.told();
    auto about = std::make_shared<Message>();
    about->kind = Message::Notice;
    about->text = "Get it at github.com/HulkHogan420/dgg-ps5";
    popup.title = "DGG " + version + " is out";
    popup.from.clear();
    popup.message = about;
    popup.until = now + 15000;
    again = true;
}

/** What the keyboard suggests for the word being written. */
void App::refreshOffers() {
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
}
