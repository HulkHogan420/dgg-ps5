// The part of App that answers the controller: what each button does, on the main screen and in every panel.
#include "app.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include "net.h"

// ---- Opening panels and doing things ---------------------------------------------------------

void App::tell(const std::string& words) {
    notice = words;
    noticeUntil = SDL_GetTicks() + 5000;
    again = true;
}

/** Gives the video the room that chat leaves. */
void App::spread() {
    player.space(chatOn ? W - look.side() : W, chatOn ? (W - look.side()) * 9 / 16 : H);
    again = columnAgain = true;
}

void App::relight() {
    column.words = words;
    column.people.clear();
    for (const std::string& nick : litPeople) column.people.insert(small(nick));
}

void App::showPanel(Panel next) {
    if (next != panel && (next == PHONE || next == REMOTE || panel == PHONE || panel == REMOTE)) phone.panel(next == PHONE ? Phone::Login : next == REMOTE ? Phone::Remote : Phone::Closed);
    if (panel == WRITING && next != WRITING && !whisperTo.empty()) {
        // What was meant for one person must never be left where chat's words go.
        whisperDrafts[small(whisperTo)] = keyboard.words;
        keyboard.words = chatDraft;
        chatDraft.clear();
        whisperTo.clear();
    }
    if (panel == PICKING && next != PICKING) { column.newest(); columnAgain = true; }
    if (next != panel) { choice = 0; menuOn = NOTHING; seeking = false; }
    panel = next;
    if (next == WRITING) offeredFor = "\x01";
    else if (!offeredFor.empty()) { offeredFor.clear(); keyboard.offer({}); }
    if ((next == WRITING || next == PICKING) && !chatOn) { chatOn = true; spread(); }
    if (next == MENTIONS) mentionsRead = mentionsKnown;
    if (next == TALK) chat.read(talkWith);
    // The card in the corner has done its work once that whisper is on screen.
    if (!popup.from.empty() && (next == TALKS || (next == TALK && small(popup.from) == small(talkWith)))) { popup.until = 0; popup.from.clear(); }
    if (next == STREAMS) channels = streams.list();
    again = true;
}

/** Opens the keyboard for a whisper. */
void App::whisper(const std::string& nick) {
    if (login != Chat::View::In) { showPanel(PHONE); return; }
    showPanel(WRITING);
    chatDraft = keyboard.words;
    keyboard.words = whisperDrafts[small(nick)];
    whisperTo = nick;
}

/** Opens the keyboard with someone's name in it. */
void App::answer(const std::string& nick) {
    if (login != Chat::View::In) { showPanel(PHONE); return; }
    showPanel(WRITING);
    if (keyboard.words.compare(0, nick.size() + 1, nick + " ")) keyboard.words = nick + " " + keyboard.words;
}

int App::unread() const {
    int n = 0;
    for (const Talk& t : talks) n += t.unread;
    return n;
}

/** What the menu offers right now. */
std::vector<std::pair<App::Panel, std::string>> App::menu() const {
    std::vector<std::pair<Panel, std::string>> all;
    auto fresh = [](unsigned n) { return n ? "   " + std::to_string(n) + " new" : std::string(); };
    if (poll && !poll->ended) all.push_back({VOTING, "Vote in the poll"});
    if (pinned) all.push_back({PINNED, "Read or hide the pinned message"});
    all.push_back({STREAMS, "What chat is watching"});
    all.push_back({PICKING, "Reply to a message"});
    all.push_back({MENTIONS, "Messages with your name" + fresh(mentionsKnown - mentionsRead)});
    all.push_back({TALKS, "Whispers" + fresh(unsigned(unread()))});
    all.push_back({EMOTES, "Emotes"});
    all.push_back({PEOPLE, "Who's in chat"});
    all.push_back({LIT, "Highlighted words and people"});
    if (!ignored.empty()) all.push_back({IGNORED, "Ignored people   " + std::to_string(ignored.size())});
    all.push_back({SETTINGS, "Chat settings"});
    all.push_back({QUALITY, "Picture quality"});
    all.push_back({REMOTE, "Play from your phone"});
    if (login != Chat::View::In) all.push_back({PHONE, "Log in"});
    return all;
}

/** The chosen item stays chosen when a poll or a pinned message adds one above it. */
void App::keepMenu() {
    const auto items = menu();
    for (size_t i = 0; i < items.size(); i++) if (items[i].first == menuOn) { choice = int(i); return; }
    choice = std::min(choice, int(items.size()) - 1);
    menuOn = items[size_t(choice)].first;
}

void App::openQuality() {
    if (paused || !show.live || show.sizes.empty()) { showPanel(NOTHING); tell("There's nothing playing to change the quality of"); return; }
    showPanel(QUALITY);
    choice = int(std::find(show.sizes.begin(), show.sizes.end(), show.height) - show.sizes.begin()) % int(show.sizes.size());
}

void App::openStreams() {
    showPanel(STREAMS);
    for (size_t i = 0; i < channels.size(); i++) if (channels[i].same(show.platform, show.channel)) choice = int(i);
}

void App::openPicking() {
    showPanel(PICKING);
    if (!column.pick(-1)) { showPanel(NOTHING); tell("There are no messages to answer yet"); }
    columnAgain = true;
}

void App::openEmotes(bool fromKeys) {
    // A whisper's words must come back to the whisper, and chat's to chat.
    listFor = fromKeys ? whisperTo : "";
    listFromKeys = fromKeys;
    showPanel(EMOTES);
    finder.words.clear();
    finder.hint = "Any part of the name";
    finder.about = "The emotes above change as you type";
    finder.back = "the emotes";
    gridFor = "\x01";
}

/** Starts at the top, or at [on] when coming back from them. */
void App::openPeople(const std::string& on) {
    const std::string search = on.empty() ? "" : finder.words;
    showPanel(PEOPLE);
    finder.words = crowdFor = search;
    finder.hint = "Any part of a name";
    finder.about = "The names above change as you type";
    finder.back = "the names";
    crowd = chat.everyone(search);
    crowdAt = SDL_GetTicks();
    for (size_t i = 0; i < crowd.size(); i++) if (crowd[i].nick == on) choice = int(i);
}

/** Back to where the words are, with [name] added if there is one. */
void App::closeEmotes(const std::string& name) {
    if (name.empty() && !listFromKeys) { showPanel(NOTHING); return; }
    if (login != Chat::View::In) { showPanel(PHONE); return; }
    if (listFor.empty()) showPanel(WRITING); else whisper(listFor);
    if (name.empty()) return;
    const std::string more = (keyboard.words.empty() || keyboard.words.back() == ' ' ? "" : " ") + name + " ";
    if (keyboard.words.size() + more.size() > 512) tell("Your message is too long for that emote");
    else keyboard.write(more);
}

/** Makes someone's messages stand out, or stops it. */
void App::highlight(const std::string& nick) {
    auto found = std::find_if(litPeople.begin(), litPeople.end(), [&](const std::string& one) { return small(one) == small(nick); });
    const bool on = found == litPeople.end();
    if (on && litPeople.size() >= 500) { tell("That's too many people. Take someone off first."); return; }
    if (on) litPeople.push_back(nick); else litPeople.erase(found);
    relight();
    columnAgain = true;
    const bool kept = keepList(folder, "people", litPeople);
    tell((on ? "Highlighting " : "No longer highlighting ") + nick + (kept ? "" : ", but only until DGG closes"));
}

void App::addWord() {
    std::string word = finder.words;
    word.erase(0, std::min(word.find_first_not_of(' '), word.size()));
    while (!word.empty() && word.back() == ' ') word.pop_back();
    finder.words.clear();
    seeking = false;
    if (word.empty()) return;
    if (word.size() > 60 || words.size() >= 100) { tell(word.size() > 60 ? "That's too long to highlight" : "That's too many words. Take one off first."); return; }
    if (std::any_of(words.begin(), words.end(), [&](const std::string& one) { return small(one) == small(word); })) { tell("That one is already highlighted"); return; }
    words.push_back(word);
    relight();
    columnAgain = true;
    const bool kept = keepList(folder, "words", words);
    tell("Highlighting \"" + word + "\"" + (kept ? "" : ", but only until DGG closes"));
}

void App::ignoreThem(const std::string& nick) {
    const Uint32 now = SDL_GetTicks();
    if (sureOf != nick || now >= sureUntil) {
        sureOf = nick;
        sureUntil = now + 5000;
        tell("Press △ again to ignore " + nick);
        return;
    }
    sureOf.clear();
    const std::string wrong = chat.ignore(nick, true);
    showPanel(NOTHING);
    tell(wrong.empty() ? "You're ignoring " + nick + ". The menu can undo it." : wrong);
}

std::vector<std::pair<App::Deed, std::string>> App::deeds() const {
    std::vector<std::pair<Deed, std::string>> all{{MENTION, "Mention in chat"}};
    if (small(person.nick) == small(me)) return all;
    all.push_back({WHISPER_THEM, "Write a whisper"});
    all.push_back({LIGHT, column.people.count(small(person.nick)) ? "Stop highlighting" : "Highlight their messages"});
    const bool off = std::any_of(ignored.begin(), ignored.end(), [&](const std::string& one) { return small(one) == small(person.nick); });
    if (off || std::string(Chat::groupName(person.group)) != "Bots") all.push_back({IGNORE, off ? "Stop ignoring" : "Ignore"});
    return all;
}

// ---- The controller -------------------------------------------------------------------------

/** A USB keyboard or the TV's own remote. */
static int fromKey(SDL_Keycode key) {
    switch (key) {
        case SDLK_RETURN: case SDLK_SPACE: case SDLK_AUDIOPLAY: return CROSS;
        case SDLK_BACKSPACE: case SDLK_AC_BACK: return CIRCLE;
        case SDLK_q: return SQUARE;
        case SDLK_c: case SDLK_TAB: return TRIANGLE;
        case SDLK_i: return TOUCH;
        case SDLK_w: return R1;
        case SDLK_m: return L1;
        case SDLK_ESCAPE: return OPTIONS;
        case SDLK_UP: return UP;
        case SDLK_DOWN: return DOWN;
        case SDLK_LEFT: return LEFT;
        case SDLK_RIGHT: return RIGHT;
        default: return NONE;
    }
}

/** Whatever was pressed since the last time. */
void App::controls(Uint32 now) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
            case SDL_QUIT: running = false; break;
            case SDL_JOYDEVICEADDED: SDL_JoystickOpen(event.jdevice.which); logLine("Controller connected"); break;
            case SDL_JOYDEVICEREMOVED:
                if (SDL_Joystick* gone = SDL_JoystickFromInstanceID(event.jdevice.which)) SDL_JoystickClose(gone);
                direction = stick = lean = 0;
                break;
            case SDL_JOYBUTTONDOWN: {
                const int button = event.jbutton.button;
                // Asked before the press, so the □ that opens the keyboard doesn't go on to delete there.
                const bool typing = panel == WRITING || seeking, across = (typing || panel == EMOTES) && (button == LEFT || button == RIGHT);
                press(button);
                if (button == UP || button == DOWN || across || (typing && button == SQUARE)) { direction = button; held = now + 350; }
                break;
            }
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
    if (direction != UP && direction != DOWN && panel != WRITING && panel != EMOTES && !seeking) direction = 0;
    // On the list of emotes it is the star, which would go on and off.
    if (direction == SQUARE && panel != WRITING && !seeking) direction = 0;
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
}

/** One press of a button. An open panel gets it first; the rest is for the main screen. */
void App::press(int button) {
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
        case SQUARE: openQuality(); break;
        case L1: showPanel(MENU); break;
        case R1: showPanel(login == Chat::View::In ? WRITING : PHONE); break;
        case TRIANGLE:
            chatOn = !chatOn;
            spread();
            infoUntil = now + 4000;
            break;
        case TOUCH: infoUntil = infoUntil > now ? now : now + 8000; break;
        case OPTIONS:
            if (quitUntil > now) running = false;
            quitUntil = now + 4000;
            break;
        case UP: if (chatOn) openPicking(); break;
        case LEFT:
            if (popup.until && popup.title == LIVE_NOW) {
                Channel destiny;
                destiny.id = "destiny";
                destiny.name = "Destiny";
                popup.until = 0;
                popup.message = nullptr;
                paused = false;
                streams.choose(destiny);
                infoUntil = now + 6000;
                break;
            }
            openStreams();
            break;
        case RIGHT: openStreams(); break;
    }
}

/** The buttons while a menu, the keyboard or the phone panel is open. */
void App::pressPanel(int button) {
    if ((panel == EMOTES || panel == PEOPLE || panel == LIT) && button != OPTIONS && (seeking || panel != LIT)) {
        if (seeking) pressFinder(button);
        else if (panel == PEOPLE) pressPeople(button);
        else pressEmotes(button);
        return;
    }
    if (panel == PERSON && button == CIRCLE) { openPeople(person.nick); return; }
    if (button == CIRCLE || button == OPTIONS) {
        showPanel(button == CIRCLE && panel == TALK ? TALKS : button == CIRCLE && panel == WRITING && !whisperTo.empty() && talkWith == whisperTo ? TALK : NOTHING);
        return;
    }
    switch (panel) {
        case MENU: pressMenu(button); break;
        case REMOTE:
            if (button != TRIANGLE || !phone.paired()) break;
            phone.remember("");
            keep(folder, "remote", "");
            tell("No phone can choose what plays now");
            break;
        case STREAMS: pressStreams(button); break;
        case PICKING: pressPicking(button); break;
        case PERSON: pressPerson(button); break;
        case LIT: pressLit(button); break;
        case IGNORED: pressIgnored(button); break;
        case MENTIONS: pressMentions(button); break;
        case TALKS: pressTalks(button); break;
        case PINNED: pressPinned(button); break;
        case TALK: pressTalk(button); break;
        case VOTING: pressVoting(button); break;
        case SETTINGS: pressSettings(button); break;
        case QUALITY: pressQuality(button); break;
        case WRITING: pressWriting(button); break;
        default: break;
    }
}

void App::turn(int button, int count) {
    if (count && (button == UP || button == DOWN)) choice = (choice + (button == UP ? -1 : 1) + count) % count;
}

/** While something is searched for, or a word is written to highlight. */
void App::pressFinder(int button) {
    switch (button) {
        case UP: finder.move(0, -1); break;
        case DOWN: finder.move(0, 1); break;
        case LEFT: finder.move(-1, 0); break;
        case RIGHT: finder.move(1, 0); break;
        case SQUARE: finder.remove(); break;
        case L1: finder.capital(); break;
        case CROSS: if (finder.press() != Keyboard::Send) break; if (panel == LIT) addWord(); seeking = false; break;
        case CIRCLE: case TRIANGLE: seeking = false; if (panel == LIT) finder.words.clear(); break;
    }
}

void App::pressPeople(int button) {
    const int count = int(crowd.size());
    auto to = [&](int next) { choice = std::max(0, std::min(next, count - 1)); };
    switch (button) {
        case UP: to(choice - 1); break;
        case DOWN: to(choice + 1); break;
        case L1: to(choice - crowdRows); break;
        case R1: to(choice + crowdRows); break;
        case TRIANGLE: seeking = true; break;
        case CROSS: if (choice < count) { person = crowd[size_t(choice)]; showPanel(PERSON); } break;
        case CIRCLE: showPanel(NOTHING); break;
    }
}

void App::pressEmotes(int button) {
    const int count = int(grid.size()), page = gridColumns * gridRows;
    auto to = [&](int next) { if (next >= 0 && next < count) choice = next; };
    switch (button) {
        case LEFT: to(choice - 1); break;
        case RIGHT: to(choice + 1); break;
        case UP: to(choice - gridColumns); break;
        // The last row may be short.
        case DOWN: if (count && choice / gridColumns < (count - 1) / gridColumns) to(std::min(choice + gridColumns, count - 1)); break;
        case L1: to(std::max(0, choice - page)); break;
        case R1: to(std::min(count - 1, choice + page)); break;
        case TRIANGLE: seeking = true; break;
        case SQUARE:
            if (choice < count) {
                const std::string& name = grid[size_t(choice)]->name;
                auto found = std::find(favorites.begin(), favorites.end(), name);
                if (found == favorites.end()) favorites.push_back(name); else favorites.erase(found);
                if (!keepList(folder, "favorites", favorites)) tell("Your favorites are remembered only until DGG closes");
            }
            break;
        case CROSS: if (choice < count) closeEmotes(grid[size_t(choice)]->name); break;
        case CIRCLE: closeEmotes(""); break;
    }
}

void App::pressMenu(int button) {
    keepMenu();
    const auto items = menu();
    turn(button, int(items.size()));
    menuOn = items[size_t(choice) % items.size()].first;
    if (button == L1) showPanel(NOTHING);
    else if (button == CROSS) switch (Panel to = items[size_t(choice) % items.size()].first; to) {
        case QUALITY: openQuality(); break;
        case STREAMS: openStreams(); break;
        case PICKING: openPicking(); break;
        case EMOTES: openEmotes(false); break;
        case PEOPLE: openPeople(""); break;
        default: showPanel(to);
    }
}

void App::pressStreams(int button) {
    turn(button, int(channels.size()));
    if (button == LEFT || button == RIGHT || button == L1) showPanel(NOTHING);
    else if (button == CROSS && size_t(choice) < channels.size()) {
        const Channel to = channels[size_t(choice)];
        if (!to.playable()) { tell("DGG can't play " + Channel::siteName(to.platform) + " streams yet"); return; }
        paused = false;
        streams.choose(to);
        infoUntil = SDL_GetTicks() + 6000;
        showPanel(NOTHING);
    }
}

void App::pressPicking(int button) {
    auto who = column.choice();
    if (button == UP || button == DOWN) { column.pick(button == UP ? -1 : 1); columnAgain = true; }
    else if (button == CROSS && who && who->combo == 1) answer(who->nick);
    else if (button == SQUARE && who && who->combo == 1) { talkWith.clear(); whisper(who->nick); }
    else if (button == TRIANGLE && who && who->combo == 1) ignoreThem(who->nick);
    else if (button == R1 && who && who->combo == 1) highlight(who->nick);
}

void App::pressPerson(int button) {
    const auto all = deeds();
    turn(button, int(all.size()));
    if (button == L1) showPanel(NOTHING);
    else if (button == CROSS) switch (all[size_t(choice) % all.size()].first) {
        case MENTION: answer(person.nick); break;
        case WHISPER_THEM: talkWith.clear(); whisper(person.nick); break;
        case LIGHT: highlight(person.nick); break;
        case IGNORE: {
            const bool on = all[size_t(choice)].second == "Ignore";
            const std::string wrong = chat.ignore(person.nick, on);
            tell(!wrong.empty() ? wrong : (on ? "You're ignoring " : "You're no longer ignoring ") + person.nick);
        }
    }
}

void App::pressLit(int button) {
    const int all = 1 + int(words.size() + litPeople.size());
    turn(button, all);
    if (button == L1) showPanel(NOTHING);
    else if (button == CROSS && choice == 0) {
        finder.words.clear();
        finder.hint = "A word, or a few";
        finder.about = "Messages with it will stand out in chat";
        finder.back = "the list";
        seeking = true;
    } else if (button == CROSS && choice < all) {
        const size_t at = size_t(choice) - 1;
        if (at >= words.size()) highlight(std::string(litPeople[at - words.size()]));
        else {
            const std::string word = words[at];
            words.erase(words.begin() + long(at));
            relight();
            columnAgain = true;
            const bool kept = keepList(folder, "words", words);
            tell("No longer highlighting \"" + word + "\"" + (kept ? "" : ", but only until DGG closes"));
        }
        choice = std::min(choice, int(words.size() + litPeople.size()));
    }
}

void App::pressIgnored(int button) {
    turn(button, int(ignored.size()));
    if (button == L1) showPanel(NOTHING);
    else if (button == CROSS && size_t(choice) < ignored.size()) {
        const std::string nick = ignored[size_t(choice)], wrong = chat.ignore(nick, false);
        tell(wrong.empty() ? "You're no longer ignoring " + nick : wrong);
    }
}

void App::pressMentions(int button) {
    turn(button, int(mentions.size()));
    if (button == L1) showPanel(NOTHING);
    else if (button == CROSS && size_t(choice) < mentions.size()) answer(mentions[mentions.size() - 1 - size_t(choice)]->nick);
}

void App::pressTalks(int button) {
    turn(button, int(talks.size()));
    if (button == L1) showPanel(NOTHING);
    else if (button == CROSS && size_t(choice) < talks.size()) { talkWith = talks[size_t(choice)].nick; showPanel(TALK); }
}

void App::pressPinned(int button) {
    if (button == CROSS && pinned) {
        const bool hide = pinMark(*pinned) != column.hidden;
        column.hidden = hide ? pinMark(*pinned) : "";
        const bool kept = keep(folder, "hidden", column.hidden);
        tell(!hide ? "The pinned message is back in chat" : kept ? "Hidden until a new message is pinned" : "Hidden until DGG closes");
        columnAgain = true;
    }
    if (button == L1 || button == CROSS) showPanel(NOTHING);
}

void App::pressTalk(int button) {
    if (button == CROSS || button == R1) whisper(talkWith);
    else if (button == TRIANGLE) ignoreThem(talkWith);
    else if (button == L1) showPanel(NOTHING);
}

void App::pressVoting(int button) {
    if (!poll || poll->ended) { showPanel(NOTHING); return; }
    turn(button, int(poll->options.size()));
    if (button == L1) showPanel(NOTHING);
    else if (button == CROSS) {
        if (login != Chat::View::In) { showPanel(PHONE); return; }
        std::string wrong = chat.vote(size_t(choice));
        if (!wrong.empty()) tell(wrong);
    }
}

void App::pressSettings(int button) {
    turn(button, 8);
    if (button == L1) { showPanel(NOTHING); return; }
    if (button != LEFT && button != RIGHT && button != CROSS) return;
    int* what[8] = {&look.left, &look.width, &look.size, &look.always, &look.nsfw, &look.nsfl, &look.censor, &look.popups};
    const int count[8] = {2, 3, 4, 2, 2, 2, 2, 2};
    int row = choice % 8;
    *what[row] = (*what[row] + (button == LEFT ? count[row] - 1 : 1)) % count[row];
    column.size = look.letters();
    column.always = look.always;
    column.censor = look.censor;
    chat.filter(look.nsfw, look.nsfl);
    if (!chatOn && row < 7) chatOn = true;
    spread();
    if (!keep(folder, "settings", look.packed())) tell("These settings last only until DGG closes");
}

void App::pressQuality(int button) {
    int count = int(show.sizes.size());
    if (button == SQUARE) showPanel(NOTHING);
    else if (count && (button == UP || button == DOWN)) choice = (choice + (button == UP ? -1 : 1) + count) % count;
    else if (count && button == CROSS) {
        streams.quality(show.sizes[size_t(std::min(choice, count - 1))]);
        showPanel(NOTHING);
    }
}

/** The keyboard, for chat or a whisper. What is written goes away only once it was accepted. */
void App::pressWriting(int button) {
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
                    // The same words as chat gets, so they can be given back if it refuses them.
                    if (whisperTo.empty()) keyboard.words.erase(0, keyboard.words.find_first_not_of(' '));
                    if (std::string wrong = whisperTo.empty() ? chat.write(keyboard.words) : chat.whisper(whisperTo, keyboard.words); !wrong.empty()) { tell(wrong); break; }
                    if (whisperTo.empty()) sentLast = keyboard.words;
                    keyboard.words.clear();
                    if (!whisperTo.empty()) { talkWith = whisperTo; showPanel(TALK); break; }
                    column.newest();
                    columnAgain = true;
                    showPanel(NOTHING);
                    break;
                case Keyboard::Emotes: openEmotes(true); break;
                case Keyboard::LogOut:
                    if (!keyboard.sure) { keyboard.sure = true; break; }
                    keyboard.sure = false;
                    keyboard.words.clear();
                    sentLast.clear();
                    chatDraft.clear();
                    whisperTo.clear();
                    whisperDrafts.clear();
                    talkWith.clear();
                    popup.until = 0;
                    keep(folder, "login", "");
                    chat.login("");
                    showPanel(NOTHING);
                    tell("Logged out");
                    break;
                default: break;
            }
            break;
    }
}
