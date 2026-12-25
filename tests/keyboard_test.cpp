// Checks choosing emote suggestions with R1 and with the arrow keys.
#include <cstdio>
#include "../src/keyboard.h"
static int bad;
static void check(bool good, const char* what) { std::printf("%s  %s\n", good ? "ok " : "BAD", what); bad += !good; }
int main() {
    Keyboard first;
    first.write("hi om");
    first.offer({"OMEGALUL", "omgBruh"});
    first.accept();
    check(first.words == "hi OMEGALUL ", "R1 uses the first suggestion and adds a space");

    Keyboard arrows;
    arrows.write("yes pepeh");
    arrows.offer({"PepeHands"});
    arrows.move(0, -1);
    arrows.move(0, -1);
    check(arrows.press() == Keyboard::Write && arrows.words == "yes PepeHands ", "up from the top row selects a suggestion and cross uses it");

    Keyboard choose;
    choose.write("om");
    choose.offer({"OMEGALUL", "omgBruh"});
    choose.move(0, -1);
    choose.move(0, -1);
    choose.move(1, 0);
    check(choose.press() == Keyboard::Write && choose.words == "omgBruh ", "left and right choose another suggestion");

    Keyboard back;
    back.write("om");
    back.offer({"OMEGALUL"});
    back.move(0, -1);
    back.move(0, -1);
    back.move(0, 1);
    back.press();
    check(back.words == "om1", "down returns from the suggestions to the keys");

    Keyboard quick;
    quick.write("om");
    quick.offer({"OMEGALUL"});
    quick.accept();
    quick.accept();
    check(quick.words == "OMEGALUL ", "pressing R1 twice quickly adds one emote");

    Keyboard full;
    full.write(std::string(505, 'x') + " om");
    full.offer({"OMEGALUL"});
    full.accept();
    check(full.words.size() == 508, "a suggestion can't pass the 512 letter limit");

    Keyboard who;
    who.write("hi @de");
    who.offer({"Destiny", "Dee"}, 2);
    who.move(0, -1);
    who.move(0, -1);
    who.move(1, 0);
    who.offer({"Dee", "Destiny"}, 2);
    who.accept();
    check(who.words == "hi Dee ", "a chosen name stays chosen when the list changes, and replaces the @");

    std::printf("%s\n", bad ? "FAILED" : "all good");
    return bad;
}
