// Drawing on a picture in memory, and writing on it.
#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

struct Colour { uint8_t r, g, b, a = 255; };

/** A picture in memory, 4 bytes a dot: red, green, blue, and one unused. */
struct Canvas {
    uint8_t* dots;
    int w, h, pitch;
    void fill(int x, int y, int width, int height, Colour c);
    void rounded(int x, int y, int width, int height, int radius, Colour c);
    /** Puts a partly see-through picture on top, only between [top] and [bottom]. */
    void stamp(const uint8_t* from, int x, int y, int width, int height, int top, int bottom);
    void copy(const uint8_t* from, int fromPitch, int x, int y, int width, int height);
};

/** Letters from the fonts in the assets folder. */
class Text {
public:
    bool start(const std::string& assets);
    int width(const std::string& text, int size, bool bold = false);
    /** [y] is the top of a line [size] * 1.35 tall. Draws nothing outside [top]..[bottom]. Gives the x after it. */
    int draw(Canvas& to, int x, int y, const std::string& text, int size, Colour colour, bool bold = false, int top = 0, int bottom = 1 << 20);
    /** Shortened with dots at the end if needed. */
    std::string fit(const std::string& text, int size, int width, bool bold = false);
    static int line(int size) { return size * 27 / 20; }
    /** Reads one character and moves [at] past it. */
    static uint32_t next(const std::string& text, size_t& at);

private:
    struct Glyph {
        int w = 0, h = 0, left = 0, top = 0, advance = 0;
        bool coloured = false;
        std::vector<uint8_t> dots;
    };
    const Glyph& glyph(uint32_t letter, int size, bool bold);
    void* library = nullptr;
    std::vector<void*> regular, heavy;
    void* emoji = nullptr;
    std::unordered_map<uint64_t, Glyph> cache;
};
