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

    std::printf("%s\n", bad ? "FAILED" : "all good");
    return bad;
}
