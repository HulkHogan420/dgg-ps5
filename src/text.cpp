// Draws shapes, pictures and letters, one dot at a time. FreeType turns the fonts into letters.
#include "text.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include <algorithm>
#include <cstring>
#include "net.h"

/** Mixes a colour into one dot. [a] is how much of it, up to 255. */
static inline void blend(uint8_t* d, int r, int g, int b, int a) {
    d[0] = uint8_t(d[0] + (r - d[0]) * a / 255);
    d[1] = uint8_t(d[1] + (g - d[1]) * a / 255);
    d[2] = uint8_t(d[2] + (b - d[2]) * a / 255);
    d[3] = 255;
}

void Canvas::fill(int x, int y, int width, int height, Colour c) {
    int x1 = std::min(x + width, w), y1 = std::min(y + height, h);
    x = std::max(x, 0);
    if (x >= x1) return;
    for (y = std::max(y, 0); y < y1; y++) {
        uint8_t* d = dots + y * pitch + x * 4;
        // Most of what is drawn isn't see-through, and that is much quicker.
        if (c.a == 255) {
            const uint8_t one[4] = {c.r, c.g, c.b, 255};
            uint32_t dot;
            std::memcpy(&dot, one, 4);
            std::fill_n(reinterpret_cast<uint32_t*>(d), x1 - x, dot);
            continue;
        }
        for (int i = x; i < x1; i++, d += 4) blend(d, c.r, c.g, c.b, c.a);
    }
}

void Canvas::rounded(int x, int y, int width, int height, int radius, Colour c) {
    for (int row = 0; row < height; row++) {
        int edge = std::min(row, height - 1 - row);
        int inset = 0;
        if (edge < radius) while (inset < radius && (radius - inset) * (radius - inset) + (radius - edge) * (radius - edge) > radius * radius) inset++;
        fill(x + inset, y + row, width - inset * 2, 1, c);
    }
}

void Canvas::stamp(const uint8_t* from, int x, int y, int width, int height, int top, int bottom) {
    top = std::max(top, 0);
    bottom = std::min(bottom, h);
    for (int row = std::max(0, top - y); row < height && y + row < bottom; row++) {
        const uint8_t* s = from + row * width * 4;
        uint8_t* d = dots + (y + row) * pitch + x * 4;
        for (int col = 0; col < width; col++, s += 4, d += 4) {
            if (x + col < 0 || x + col >= w || !s[3]) continue;
            for (int k = 0; k < 3; k++) d[k] = uint8_t(std::min(255, s[k] + d[k] * (255 - s[3]) / 255));
        }
    }
}

void Canvas::copy(const uint8_t* from, int fromPitch, int x, int y, int width, int height) {
    if (x < 0 || y < 0) return;
    width = std::min(width, w - x);
    height = std::min(height, h - y);
    if (width <= 0) return;
    for (int row = 0; row < height; row++) std::memcpy(dots + (y + row) * pitch + x * 4, from + row * fromPitch, size_t(width) * 4);
}

bool Text::start(const std::string& assets) {
    FT_Library lib;
    if (FT_Init_FreeType(&lib)) return false;
    library = lib;
    auto open = [&](const char* name) -> void* {
        FT_Face face;
        if (FT_New_Face(lib, (assets + "/" + name).c_str(), 0, &face)) {
            logLine("Missing font %s", name);
            return nullptr;
        }
        return face;
    };
    void* main = open("NotoSans-Regular.ttf");
    void* bold = open("NotoSans-Bold.ttf");
    if (!main) return false;
    regular = {main};
    heavy = {bold ? bold : main};
    for (const char* name : {"NotoSansSymbols2-Regular.ttf", "NotoSansSymbols-Regular.ttf", "DejaVuSans.ttf"})
        if (void* face = open(name)) {
            regular.push_back(face);
            heavy.push_back(face);
        }
    emoji = open("NotoColorEmoji.ttf");
    return true;
}

uint32_t Text::next(const std::string& text, size_t& at) {
    unsigned char c = (unsigned char)text[at++];
    if (c < 0x80) return c;
    int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (!more) return 0xFFFD;
    uint32_t letter = c & (0x3F >> more);
    for (; more; more--) {
        if (at >= text.size() || (text[at] & 0xC0) != 0x80) return 0xFFFD;
        letter = letter << 6 | (text[at++] & 0x3F);
    }
    return letter;
}

/**
 * One letter at one size, drawn once and then remembered. Looks for a font that has it, emoji last unless it is clearly one.
 * An emoji comes as a big picture, so it is made smaller here.
 */
const Text::Glyph& Text::glyph(uint32_t letter, int size, bool bold) {
    uint64_t key = uint64_t(letter) << 16 | uint64_t(size) << 1 | uint64_t(bold);
    auto old = cache.find(key);
    if (old != cache.end()) return old->second;
    if (cache.size() > 6000) cache.clear();
    Glyph& g = cache[key];
    if (letter < 32) letter = ' ';
    // Marks that only change how their neighbours look.
    if (letter == 0x200D || (letter >= 0xFE00 && letter <= 0xFE0F) || (letter >= 0x200B && letter <= 0x200F) || (letter >= 0x202A && letter <= 0x202E) ||
        (letter >= 0x2060 && letter <= 0x206F) || (letter >= 0x1F3FB && letter <= 0x1F3FF) || letter >= 0xE0000) return g;

    FT_Face face = nullptr;
    bool picture = emoji && letter >= 0x1F000 && FT_Get_Char_Index(FT_Face(emoji), letter);
    if (!picture) for (void* f : bold ? heavy : regular) if (FT_Get_Char_Index(FT_Face(f), letter)) { face = FT_Face(f); break; }
    if (!face && emoji && FT_Get_Char_Index(FT_Face(emoji), letter)) picture = true;
    if (picture) {
        face = FT_Face(emoji);
        if (!face->num_fixed_sizes || FT_Select_Size(face, 0) || FT_Load_Char(face, letter, FT_LOAD_RENDER | FT_LOAD_COLOR) ||
            face->glyph->bitmap.pixel_mode != FT_PIXEL_MODE_BGRA) return g;
        const FT_Bitmap& b = face->glyph->bitmap;
        g.coloured = true;
        g.h = size * 6 / 5;
        g.w = int(b.width) * g.h / int(b.rows);
        g.top = size;
        g.left = 1;
        g.advance = g.w + 2;
        g.dots.resize(size_t(g.w * g.h * 4));
        for (int y = 0; y < g.h; y++) for (int x = 0; x < g.w; x++) {
            int x0 = x * int(b.width) / g.w, x1 = std::max(x0 + 1, (x + 1) * int(b.width) / g.w);
            int y0 = y * int(b.rows) / g.h, y1 = std::max(y0 + 1, (y + 1) * int(b.rows) / g.h);
            int sum[4] = {}, n = (x1 - x0) * (y1 - y0);
            for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) for (int k = 0; k < 4; k++) sum[k] += b.buffer[j * b.pitch + i * 4 + k];
            for (int k = 0; k < 4; k++) g.dots[size_t((y * g.w + x) * 4 + k)] = uint8_t(sum[k] / n);
        }
        return g;
    }
    if (!face) {
        face = FT_Face(regular[0]);
        letter = 0xFFFD;
    }
    FT_Set_Pixel_Sizes(face, 0, FT_UInt(size));
    if (FT_Load_Char(face, letter, FT_LOAD_RENDER | FT_LOAD_TARGET_LIGHT)) return g;
    const FT_GlyphSlot s = face->glyph;
    g.w = int(s->bitmap.width);
    g.h = int(s->bitmap.rows);
    g.left = s->bitmap_left;
    g.top = s->bitmap_top;
    g.advance = int(s->advance.x + 32) >> 6;
    if (s->bitmap.pixel_mode != FT_PIXEL_MODE_GRAY) { g.w = g.h = 0; return g; }
    g.dots.resize(size_t(g.w * g.h));
    for (int y = 0; y < g.h; y++) std::memcpy(&g.dots[size_t(y * g.w)], s->bitmap.buffer + y * s->bitmap.pitch, size_t(g.w));
    return g;
}

int Text::width(const std::string& text, int size, bool bold) {
    int total = 0;
    for (size_t at = 0; at < text.size();) total += glyph(next(text, at), size, bold).advance;
    return total;
}

int Text::draw(Canvas& to, int x, int y, const std::string& text, int size, Colour colour, bool bold, int top, int bottom) {
    top = std::max(top, 0);
    bottom = std::min(bottom, to.h);
    int base = y + size * 21 / 20;
    for (size_t at = 0; at < text.size();) {
        const Glyph& g = glyph(next(text, at), size, bold);
        int gx = x + g.left, gy = base - g.top;
        for (int row = std::max(0, top - gy); row < g.h && gy + row < bottom; row++) {
            uint8_t* d = to.dots + (gy + row) * to.pitch;
            for (int col = std::max(0, -gx); col < g.w && gx + col < to.w; col++) {
                uint8_t* dot = d + (gx + col) * 4;
                if (g.coloured) {
                    const uint8_t* s = &g.dots[size_t((row * g.w + col) * 4)];
                    int keep = 255 - s[3];
                    for (int k = 0; k < 3; k++) dot[k] = uint8_t(std::min(255, s[2 - k] + dot[k] * keep / 255));
                } else if (int a = g.dots[size_t(row * g.w + col)]) {
                    blend(dot, colour.r, colour.g, colour.b, a * colour.a / 255);
                }
            }
        }
        x += g.advance;
    }
    return x;
}

std::string Text::fit(const std::string& text, int size, int room, bool bold) {
    if (width(text, size, bold) <= room) return text;
    room -= width("…", size, bold);
    int total = 0;
    size_t at = 0, end = 0;
    while (at < text.size()) {
        total += glyph(next(text, at), size, bold).advance;
        if (total > room) break;
        end = at;
    }
    while (end && text[end - 1] == ' ') end--;
    return text.substr(0, end) + "…";
}
