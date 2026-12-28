// DGG's emotes and badges: the lists, fetching the pictures, and turning any kind of picture file into frames.
#include "emotes.h"
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <map>
#include <regex>
#include "avif.h"
#include "json.h"
#include "net.h"
extern "C" {
#include <dav1d/dav1d.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
#include <webp/demux.h>
}

// Enough for every emote in use at once. Past this, new ones are shown without moving.
static const size_t MOST = size_t(64) << 20;
static const int MOST_FRAMES = 160, TALLEST = 46;
// Where the site itself gets its emotes and badges. The older cdn.destiny.gg lacks the newest ones.
static const std::string PLACE_OF_LISTS = "https://r2cdn.destiny.gg/";

/** Pictures are only fetched from the site's own places. */
static bool fromSite(const std::string& url) {
    return !url.compare(0, PLACE_OF_LISTS.size(), PLACE_OF_LISTS) || !url.compare(0, 23, "https://cdn.destiny.gg/");
}

const std::vector<uint8_t>& EmotePicture::at(uint32_t age, bool& moving, bool again) const {
    if (frames.size() < 2) return frames[0];
    uint32_t round = uint32_t(std::max(1, ends.back()));
    if (!again && age / round >= uint32_t(rounds)) return frames[size_t(rest)];
    moving = true;
    return frames[size_t(std::upper_bound(ends.begin(), ends.end(), int(age % round)) - ends.begin())];
}

/** The last number written after [name] in a rule, such as "width: 56px". */
static bool pixels(const std::string& rule, const char* name, double& out) {
    size_t size = std::strlen(name);
    bool found = false;
    for (size_t at = rule.find(name); at != std::string::npos; at = rule.find(name, at + 1)) {
        if (at && (std::isalnum((unsigned char)rule[at - 1]) || rule[at - 1] == '-')) continue;
        const char* from = rule.c_str() + at + size;
        while (*from == ' ') from++;
        if (*from++ != ':') continue;
        char* end;
        double value = std::strtod(from, &end);
        while (*end == ' ') end++;
        if (end != from && !std::strncmp(end, "px", 2)) { out = value; found = true; }
    }
    return found;
}

/**
 * Puts the site's two lists together. The first ([json]) has each emote's name and picture. The second ([css]) is the site's
 * style sheet: many emotes are one wide strip of frames, and only there it says how wide a frame is and how fast it plays.
 */
std::vector<Emote> Emotes::read(const std::string& json, const std::string& css) {
    // Only the resting look counts, not what happens when a mouse points at it.
    std::map<std::string, std::string> rules;
    for (size_t at = css.find(".emote."); at != std::string::npos; at = css.find(".emote.", at + 1)) {
        // Ignore rules that only apply in special places, like messages from one user or when another emote is present.
        // Every chat message is inside ".text", so rules starting there count too.
        static const std::string MESSAGE = ".text > ";
        size_t whole = at >= MESSAGE.size() && !css.compare(at - MESSAGE.size(), MESSAGE.size(), MESSAGE) ? at - MESSAGE.size() : at;
        size_t line = css.rfind('\n', whole);
        bool alone = line == std::string::npos || css.find_first_not_of(" \t\r", line + 1) == whole;
        size_t before = whole;
        while (before && std::isspace((unsigned char)css[before - 1])) before--;
        if (!alone && !(before && css[before - 1] == '}')) continue;
        size_t end = at + 7;
        while (end < css.size() && (std::isalnum((unsigned char)css[end]) || css[end] == '_' || css[end] == '-')) end++;
        size_t open = css.find_first_not_of(" \t\r\n", end);
        if (open == std::string::npos || css[open] != '{') continue;
        size_t close = css.find('}', open);
        if (close == std::string::npos) break;
        rules[css.substr(at + 7, end - at - 7)] += css.substr(open + 1, close - open - 1) + ";";
    }
    static const std::regex STEPS(R"(steps\((\d{1,4}))"), TIME(R"(animation:[^;]*?([\d.]+)(ms|s)\b(?:\s*\*\s*(\d{1,3}))?)"),
        PLACE(R"(background-position:\s*(?:calc\()?(-?[\d.]{1,8})px(?:\s*\*\s*(-?\d{1,4}))?)");
    std::vector<Emote> out;
    for (const Json& item : Json::parse(json).list) {
        if (item["image"].list.empty()) continue;
        const Json& image = item["image"].list[0];
        Emote e;
        e.name = item["prefix"].str();
        e.tier = int(item["minimumSubTier"].num());
        e.podcast = item["patreonOnly"].yes();
        e.url = image["url"].str();
        int full = int(image["width"].num());
        e.height = int(image["height"].num());
        if (e.name.empty() || !fromSite(e.url) || full < 1 || e.height < 1 || full > 16384 || e.height > 1024) continue;
        const std::string& rule = rules[e.name];
        int steps = 1;
        for (std::sregex_iterator i(rule.begin(), rule.end(), STEPS), none; i != none; ++i) steps = std::max(steps, std::atoi((*i)[1].str().c_str()));
        double shown = 0;
        // The first rule gives the whole strip's size, a later one the size of a single frame.
        // Without an animation the frames are other versions of the emote, and only one is shown.
        bool strip = pixels(rule, "width", shown) && std::lround(shown) > 0 && std::lround(shown) * 2 <= full;
        e.strip = strip;
        e.width = strip ? int(std::lround(shown)) : std::min(full, e.height * 5);
        int count = strip ? full / e.width : 1;
        std::smatch time;
        double millis = 1000;
        if (std::regex_search(rule, time, TIME)) millis = std::atof(time[1].str().c_str()) * (time[2] == "ms" ? 1 : 1000) * (time[3].matched ? std::atoi(time[3].str().c_str()) : 1);
        e.frames = std::min(steps, count);
        e.millis = std::max(16, int(std::min(millis, 60000.0) / steps));
        // Where the strip sits once it has played.
        double offset = 0;
        for (std::sregex_iterator i(rule.begin(), rule.end(), PLACE), none; i != none; ++i)
            offset = -std::atof((*i)[1].str().c_str()) * ((*i)[2].matched ? std::atoi((*i)[2].str().c_str()) : 1);
        long still = std::lround(offset / e.width) % count;
        e.rest = rule.find("forwards") != std::string::npos ? std::min(steps, count - 1) : int(still < 0 ? still + count : still);
        // Letters are about 1.5 times the site's size on the TV.
        double scale = std::min(1.4, double(TALLEST) / e.height);
        e.w = std::max(1, int(std::lround(e.width * scale)));
        e.h = std::max(1, int(std::lround(e.height * scale)));
        out.push_back(e);
    }
    return out;
}

/** The site's list of badges and name colours, the most important first. */
std::vector<Flair> Emotes::readFlairs(const std::string& json) {
    Json all = Json::parse(json);
    std::stable_sort(all.list.begin(), all.list.end(), [](const Json& a, const Json& b) { return a["priority"].num() < b["priority"].num(); });
    std::vector<Flair> out;
    for (const Json& item : all.list) {
        Flair f;
        f.name = item["name"].str();
        if (f.name.empty()) continue;
        unsigned r, g, b;
        const std::string colour = item["color"].str();
        if (colour.size() == 7 && std::sscanf(colour.c_str(), "#%2x%2x%2x", &r, &g, &b) == 3) { f.coloured = true; f.r = uint8_t(r); f.g = uint8_t(g); f.b = uint8_t(b); }
        f.rainbow = item["rainbowColor"].yes();
        if (!item["hidden"].yes() && !item["image"].list.empty()) {
            const Json& image = item["image"].list[0];
            Emote& e = f.badge;
            e.width = int(image["width"].num());
            e.height = int(image["height"].num());
            const std::string url = image["url"].str();
            if (fromSite(url) && e.width > 0 && e.height > 0 && e.width <= 256 && e.height <= 256) {
                // No emote or word in chat can have this name.
                e.name = "\x01" + f.name;
                e.url = url;
                double scale = std::min({1.3, 28.0 / e.height, 40.0 / e.width});
                e.w = std::max(1, int(std::lround(e.width * scale)));
                e.h = std::max(1, int(std::lround(e.height * scale)));
            }
        }
        if (f.coloured || f.rainbow || !f.badge.url.empty()) out.push_back(f);
    }
    return out;
}

/** Cuts [columns] frames out of a picture, sizes them for the TV and adds them. */
static bool cut(const AVFrame* from, const Emote& e, int first, int columns, EmotePicture& to) {
    int w = from->width, h = from->height;
    std::vector<uint8_t> dots(size_t(w) * size_t(h) * 4 + 64);
    uint8_t* planes[4] = {dots.data()};
    int lines[4] = {w * 4};
    SwsContext* convert = sws_getContext(w, h, AVPixelFormat(from->format), w, h, AV_PIX_FMT_RGBA, SWS_POINT, nullptr, nullptr, nullptr);
    if (!convert) return false;
    sws_scale(convert, from->data, from->linesize, 0, h, planes, lines);
    sws_freeContext(convert);
    // See-through dots have odd colours, which would show at the edges once resized.
    for (size_t i = 0; i < size_t(w) * size_t(h); i++) for (int k = 0; k < 3; k++) dots[i * 4 + size_t(k)] = uint8_t(dots[i * 4 + size_t(k)] * dots[i * 4 + 3] / 255);
    int one = std::min(e.strip ? e.width : w, w);
    SwsContext* size = sws_getContext(one, h, AV_PIX_FMT_RGBA, e.w, e.h, AV_PIX_FMT_RGBA, SWS_BILINEAR | SWS_ACCURATE_RND, nullptr, nullptr, nullptr);
    if (!size) return false;
    for (int i = first; i < first + columns; i++) {
        const uint8_t* source[4] = {dots.data() + std::min(i * one, w - one) * 4};
        // The library may write a little past the end of a row.
        std::vector<uint8_t> wide(size_t(e.w * 4 + 64) * size_t(e.h) + 64), exact(size_t(e.w * e.h * 4));
        uint8_t* target[4] = {wide.data()};
        int targetLines[4] = {e.w * 4 + 64};
        sws_scale(size, source, lines, 0, h, target, targetLines);
        for (int y = 0; y < e.h; y++) std::memcpy(&exact[size_t(y * e.w * 4)], &wide[size_t(y * targetLines[0])], size_t(e.w * 4));
        to.frames.push_back(std::move(exact));
    }
    sws_freeContext(size);
    return true;
}

/** A file with one picture, which may be a strip of frames side by side. */
static void single(const AVFrame* from, const Emote& e, bool still, EmotePicture& to) {
    // Lists can be older than the picture: never read past its edge.
    int count = std::min({e.frames, from->width / std::max(1, e.width), MOST_FRAMES});
    int rest = std::max(0, std::min(e.rest, from->width / std::max(1, e.width) - 1));
    if (still || count < 2) cut(from, e, e.strip ? rest : 0, 1, to);
    else if (cut(from, e, 0, count, to)) {
        for (int i = 1; i <= count; i++) to.ends.push_back(i * e.millis);
        to.rest = rest;
        if (rest >= count && cut(from, e, rest, 1, to)) to.rest = count;
    }
}

/** Animated WebP: its library puts each whole frame together, which the plain decoder can't do. */
static bool animatedWebP(const Emote& e, const std::string& file, bool still, EmotePicture& to) {
    WebPData data{reinterpret_cast<const uint8_t*>(file.data()), file.size()};
    WebPAnimDecoderOptions options;
    if (!WebPAnimDecoderOptionsInit(&options)) return false;
    options.color_mode = MODE_RGBA;
    options.use_threads = 0;
    WebPAnimDecoder* decoder = WebPAnimDecoderNew(&data, &options);
    if (!decoder) return false;
    WebPAnimInfo info{};
    bool good = WebPAnimDecoderGetInfo(decoder, &info) && info.canvas_width && info.canvas_height && info.canvas_width <= 16384 && info.canvas_height <= 1024;
    AVFrame frame{};
    frame.width = int(info.canvas_width);
    frame.height = int(info.canvas_height);
    frame.format = AV_PIX_FMT_RGBA;
    int last = 0;
    while (good && int(to.frames.size()) < (still ? 1 : MOST_FRAMES) && WebPAnimDecoderHasMoreFrames(decoder)) {
        uint8_t* pixels = nullptr;
        int stamp = 0;
        if (!WebPAnimDecoderGetNext(decoder, &pixels, &stamp) || !pixels) { good = false; break; }
        frame.data[0] = pixels;
        frame.linesize[0] = int(info.canvas_width) * 4;
        if (!cut(&frame, e, 0, 1, to)) { good = false; break; }
        // It gives when each frame ends.
        int step = stamp > last ? std::min(stamp - last, 10000) : 100;
        to.ends.push_back(last += step);
    }
    WebPAnimDecoderDelete(decoder);
    if (!good) { to.frames.clear(); to.ends.clear(); }
    return !to.frames.empty();
}

struct Memory { const std::string& file; size_t at; };

static int readMemory(void* p, uint8_t* to, int size) {
    auto* s = static_cast<Memory*>(p);
    size_t n = std::min(size_t(size), s->file.size() - s->at);
    if (!n) return AVERROR_EOF;
    std::memcpy(to, s->file.data() + s->at, n);
    s->at += n;
    return int(n);
}

static int64_t seekMemory(void* p, int64_t to, int whence) {
    auto* s = static_cast<Memory*>(p);
    if (whence & AVSEEK_SIZE) return int64_t(s->file.size());
    whence &= ~AVSEEK_FORCE;
    if (whence == SEEK_CUR) to += int64_t(s->at);
    else if (whence == SEEK_END) to += int64_t(s->file.size());
    else if (whence != SEEK_SET) return AVERROR(EINVAL);
    if (to < 0 || to > int64_t(s->file.size())) return AVERROR(EINVAL);
    s->at = size_t(to);
    return to;
}

/** Turns dav1d's picture into 4 bytes a dot, with [alpha] as its see-through part if they're the same size. */
static AVFrame* fromDav1d(const Dav1dPicture& p, const Dav1dPicture* alpha) {
    const int depth = p.p.bpc == 8 ? 0 : p.p.bpc == 10 ? 1 : 2;
    static const AVPixelFormat KINDS[4][3] = {
        {AV_PIX_FMT_GRAY8, AV_PIX_FMT_GRAY10LE, AV_PIX_FMT_GRAY12LE}, {AV_PIX_FMT_YUV420P, AV_PIX_FMT_YUV420P10LE, AV_PIX_FMT_YUV420P12LE},
        {AV_PIX_FMT_YUV422P, AV_PIX_FMT_YUV422P10LE, AV_PIX_FMT_YUV422P12LE}, {AV_PIX_FMT_YUV444P, AV_PIX_FMT_YUV444P10LE, AV_PIX_FMT_YUV444P12LE}};
    static const AVPixelFormat PLAIN[3] = {AV_PIX_FMT_GBRP, AV_PIX_FMT_GBRP10LE, AV_PIX_FMT_GBRP12LE};
    // Some files store red, green and blue as they are.
    const bool rgb = p.p.layout == DAV1D_PIXEL_LAYOUT_I444 && p.seq_hdr->mtrx == DAV1D_MC_IDENTITY;
    const AVPixelFormat kind = rgb ? PLAIN[depth] : KINDS[p.p.layout][depth];
    AVFrame* out = av_frame_alloc();
    if (!out) return nullptr;
    out->width = p.p.w;
    out->height = p.p.h;
    out->format = AV_PIX_FMT_RGBA;
    SwsContext* convert = av_frame_get_buffer(out, 0) < 0 ? nullptr :
        sws_getContext(p.p.w, p.p.h, kind, p.p.w, p.p.h, AV_PIX_FMT_RGBA, SWS_BILINEAR | SWS_ACCURATE_RND | SWS_FULL_CHR_H_INT, nullptr, nullptr, nullptr);
    if (!convert) { av_frame_free(&out); return nullptr; }
    if (!rgb) {
        const int* table = sws_getCoefficients(p.seq_hdr->mtrx == DAV1D_MC_BT709 ? SWS_CS_ITU709 : p.seq_hdr->mtrx == DAV1D_MC_BT2020_NCL ? SWS_CS_BT2020 : SWS_CS_DEFAULT);
        sws_setColorspaceDetails(convert, table, p.seq_hdr->color_range, table, 1, 0, 1 << 16, 1 << 16);
    }
    const bool grey = p.p.layout == DAV1D_PIXEL_LAYOUT_I400;
    const uint8_t* from[4] = {static_cast<const uint8_t*>(p.data[0]), grey ? nullptr : static_cast<const uint8_t*>(p.data[1]), grey ? nullptr : static_cast<const uint8_t*>(p.data[2])};
    const int lines[4] = {int(p.stride[0]), grey ? 0 : int(p.stride[1]), grey ? 0 : int(p.stride[1])};
    sws_scale(convert, from, lines, 0, p.p.h, out->data, out->linesize);
    sws_freeContext(convert);
    const bool see = alpha && alpha->p.w == p.p.w && alpha->p.h == p.p.h;
    for (int y = 0; y < p.p.h; y++) {
        uint8_t* to = out->data[0] + ptrdiff_t(y) * out->linesize[0];
        const uint8_t* row = see ? static_cast<const uint8_t*>(alpha->data[0]) + y * alpha->stride[0] : nullptr;
        for (int x = 0; x < p.p.w; x++) {
            int a = 255;
            if (see) {
                a = alpha->p.bpc == 8 ? row[x] : reinterpret_cast<const uint16_t*>(row)[x] >> (alpha->p.bpc - 8);
                if (!alpha->seq_hdr->color_range) a = std::max(0, std::min(255, (a - 16) * 255 / 219));
            }
            to[x * 4 + 3] = uint8_t(a);
        }
    }
    return out;
}

/** Opens the AV1 pictures of one run, in order. The number of the part each came from is kept as its time. */
static std::vector<Dav1dPicture> openRun(const AvifRun& run, size_t limit) {
    std::vector<Dav1dPicture> out;
    Dav1dContext* reader = nullptr;
    Dav1dSettings settings;
    dav1d_default_settings(&settings);
    settings.n_threads = 1;
    settings.max_frame_delay = 1;
    settings.all_layers = 0;
    settings.frame_size_limit = 16384 * 1024;
    settings.logger.callback = nullptr;
    if (dav1d_open(&reader, &settings) < 0) return out;
    size_t dots = 0;
    auto feed = [&](const std::string& bytes, int64_t number) {
        Dav1dData data{};
        if (!bytes.empty()) {
            uint8_t* copy = dav1d_data_create(&data, bytes.size());
            if (!copy) return;
            std::memcpy(copy, bytes.data(), bytes.size());
            data.m.timestamp = number;
        }
        // With no more to give it, this collects what's left.
        for (;;) {
            const int sent = data.sz ? dav1d_send_data(reader, &data) : 0;
            Dav1dPicture picture{};
            const int got = dav1d_get_picture(reader, &picture);
            if (got == 0) {
                dots += size_t(picture.p.w) * size_t(picture.p.h);
                if (out.size() < limit && dots < (size_t(32) << 20)) out.push_back(picture);
                else dav1d_picture_unref(&picture);
            } else if (got != DAV1D_ERR(EAGAIN) || !data.sz || sent < 0) break;
            if (sent < 0 && sent != DAV1D_ERR(EAGAIN)) break;
        }
        if (data.sz) dav1d_data_unref(&data);
    };
    if (!run.setup.empty()) feed(run.setup, 0);
    for (size_t i = 0; i < run.parts.size() && out.size() < limit; i++) feed(run.parts[i], int64_t(i));
    feed(std::string(), 0);
    dav1d_close(&reader);
    return out;
}

/** AVIF: AV1 pictures, with the see-through part kept as pictures of its own. */
static bool avif(const Emote& e, const std::string& file, bool still, EmotePicture& to) {
    const size_t limit = still ? 1 : size_t(MOST_FRAMES);
    AvifRun colours, alphas;
    if (!readAvif(file, limit, colours, alphas)) return false;
    std::vector<Dav1dPicture> colour = openRun(colours, limit), alpha = openRun(alphas, limit);
    bool good = !colour.empty();
    int last = 0;
    size_t other = 0;
    for (size_t i = 0; i < colour.size() && good; i++) {
        const int64_t part = colour[i].m.timestamp;
        while (other < alpha.size() && alpha[other].m.timestamp < part) other++;
        AVFrame* frame = fromDav1d(colour[i], other < alpha.size() && alpha[other].m.timestamp == part ? &alpha[other] : nullptr);
        if (!frame) good = false;
        else if (colour.size() == 1) single(frame, e, still, to);
        else if ((good = cut(frame, e, 0, 1, to))) {
            const int lasts = part >= 0 && size_t(part) < colours.lasts.size() ? colours.lasts[size_t(part)] : 0;
            to.ends.push_back(last += lasts < 10 ? 100 : lasts);
        }
        av_frame_free(&frame);
    }
    for (Dav1dPicture& p : colour) dav1d_picture_unref(&p);
    for (Dav1dPicture& p : alpha) dav1d_picture_unref(&p);
    if (!good) { to.frames.clear(); to.ends.clear(); }
    return !to.frames.empty();
}

/** An animated PNG with only the parts that draw it. The reader gives up on notes between a frame's times and its picture. */
static std::string plainPng(const std::string& file) {
    std::string out = file.substr(0, 8), times;
    bool begun = false;
    for (size_t at = 8; at + 12 <= file.size();) {
        const auto byte = [&](size_t i) { return size_t(uint8_t(file[at + i])); };
        const size_t whole = (byte(0) << 24 | byte(1) << 16 | byte(2) << 8 | byte(3)) + 12;
        if (whole > file.size() - at) break;
        const std::string name = file.substr(at + 4, 4);
        if (name == "fcTL" && !begun) times += file.substr(at, whole);
        else if (name == "IDAT" || name == "fcTL" || name == "fdAT" || name == "IHDR" || name == "acTL" || name == "PLTE" || name == "tRNS" || name == "IEND") {
            if (name == "IDAT" && !begun) { out += times; begun = true; }
            out.append(file, at, whole);
        }
        at += whole;
    }
    return out;
}

/**
 * Unpacks a picture file into frames at the size for the TV, or gives nothing if it can't be opened.
 * Animated WebP and AVIF have their own readers. FFmpeg does the rest: GIF and animated PNG part by part, others in one go.
 * [still] asks for only one frame.
 */
std::shared_ptr<EmotePicture> Emotes::open(const Emote& e, const std::string& file, bool still) {
    auto out = std::make_shared<EmotePicture>();
    auto starts = [&](const char* s, size_t n) { return file.size() > 16 && !file.compare(0, n, s, n); };
    // Only the still or the animated WebP reader gets the file; the other leaves it alone.
    if (starts("RIFF", 4) && !file.compare(8, 4, "WEBP") && animatedWebP(e, file, still, *out)) return out;
    if (file.size() > 16 && !file.compare(4, 4, "ftyp")) {
        uint32_t box = (uint32_t(uint8_t(file[0])) << 24) | (uint32_t(uint8_t(file[1])) << 16) | (uint32_t(uint8_t(file[2])) << 8) | uint8_t(file[3]);
        bool isAvif = false;
        for (size_t at = 8; box >= 16 && at + 4 <= box && at + 4 <= file.size(); at += 4)
            if (!file.compare(at, 4, "avif") || !file.compare(at, 4, "avis")) { isAvif = true; break; }
        if (isAvif && avif(e, file, still, *out)) return out;
    }
    // What the file really is counts, not what its name says. An animated PNG says so before its first picture.
    AVCodecID kind = AV_CODEC_ID_NONE;
    if (starts("GIF8", 4)) kind = AV_CODEC_ID_GIF;
    else if (starts("\x89PNG", 4)) kind = !e.strip && file.find("acTL") < file.find("IDAT") ? AV_CODEC_ID_APNG : AV_CODEC_ID_PNG;
    else if (starts("RIFF", 4)) kind = AV_CODEC_ID_WEBP;
    else if (starts("\xFF\xD8\xFF", 3)) kind = AV_CODEC_ID_MJPEG;
    else if (starts("BM", 2)) kind = AV_CODEC_ID_BMP;
    else if (starts("II*\0", 4) || starts("MM\0*", 4)) kind = AV_CODEC_ID_TIFF;
    else if (starts("qoif", 4)) kind = AV_CODEC_ID_QOI;
    const bool parts = kind == AV_CODEC_ID_GIF || kind == AV_CODEC_ID_APNG;
    const AVCodec* codec = kind == AV_CODEC_ID_NONE ? nullptr : avcodec_find_decoder(kind);
    AVCodecContext* context = codec ? avcodec_alloc_context3(codec) : nullptr;
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    AVFormatContext* format = nullptr;
    AVIOContext* io = nullptr;
    const std::string plain = kind == AV_CODEC_ID_APNG ? plainPng(file) : std::string();
    Memory source{kind == AV_CODEC_ID_APNG ? plain : file, 0};
    bool good = context && packet && frame;
    if (good) {
        context->max_pixels = 16384 * 1024;
        context->thread_count = 1;
    }
    if (good && parts) {
        // Comes in many parts, each with its own time.
        io = avio_alloc_context(static_cast<uint8_t*>(av_malloc(4096)), 4096, 0, &source, readMemory, nullptr, seekMemory);
        format = avformat_alloc_context();
        if (format) format->pb = io;
        good = io && format && avformat_open_input(&format, "", av_find_input_format(kind == AV_CODEC_ID_GIF ? "gif" : "apng"), nullptr) >= 0 && format->nb_streams == 1 &&
            avcodec_parameters_to_context(context, format->streams[0]->codecpar) >= 0;
    }
    good = good && avcodec_open2(context, codec, nullptr) >= 0;
    if (good && parts) {
        int time = 0;
        while (int(out->frames.size()) < (still ? 1 : MOST_FRAMES) && av_read_frame(format, packet) >= 0) {
            int lasts = int(av_rescale_q(packet->duration, format->streams[0]->time_base, AVRational{1, 1000}));
            if (avcodec_send_packet(context, packet) >= 0) while (avcodec_receive_frame(context, frame) >= 0) {
                if (cut(frame, e, 0, 1, *out)) out->ends.push_back(time += lasts < 20 ? 100 : std::min(lasts, 10000));
            }
            av_packet_unref(packet);
        }
    } else if (good && av_new_packet(packet, int(file.size())) >= 0) {
        std::memcpy(packet->data, file.data(), file.size());
        if (avcodec_send_packet(context, packet) >= 0 && (avcodec_send_packet(context, nullptr), avcodec_receive_frame(context, frame)) >= 0) {
            single(frame, e, still, *out);
        }
    }
    if (out->ends.size() > 1) out->rounds = std::max(1, std::min(4, 6000 / std::max(1, out->ends.back())));
    if (format) avformat_close_input(&format);
    if (io) { av_freep(&io->buffer); avio_context_free(&io); }
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&context);
    if (out->frames.empty() && kind == AV_CODEC_ID_APNG) {
        // Damaged, or its first picture isn't part of the animation: show it as an ordinary PNG.
        std::string single = file;
        single[file.find("acTL")] = 'x';
        return open(e, single, still);
    }
    return out->frames.empty() ? nullptr : out;
}

void Emotes::start() {
    // The first thread fetches the list, then helps with the pictures.
    for (int i = 0; i < 3; i++) threads.emplace_back([this, i] { work(i == 0); });
}

void Emotes::stop() {
    {
        // Under the lock, so no thread can miss it on its way to sleep.
        std::lock_guard<std::mutex> hold(lock);
        stopping = true;
    }
    turned.notify_all();
    for (std::thread& t : threads) t.join();
    threads.clear();
}

bool Emotes::load() {
    std::string json, css;
    if (!httpGet(PLACE_OF_LISTS + "emotes/emotes.json", json) || !httpGet(PLACE_OF_LISTS + "emotes/emotes.css", css)) return false;
    std::vector<Emote> list = read(json, css);
    if (list.empty()) return false;
    std::lock_guard<std::mutex> hold(lock);
    order.clear();
    for (const Emote& e : list) {
        all[e.name].emote = e;
        order.push_back(e.name);
    }
    logLine("%d emotes", int(order.size()));
    news++;
    return true;
}

bool Emotes::loadFlairs() {
    std::string json;
    if (!httpGet(PLACE_OF_LISTS + "flairs/flairs.json", json)) return false;
    std::vector<Flair> list = readFlairs(json);
    if (list.empty()) return false;
    std::lock_guard<std::mutex> hold(lock);
    flairs = std::move(list);
    for (const Flair& f : flairs) if (!f.badge.url.empty()) all[f.badge.name].emote = f.badge;
    logLine("%d flairs", int(flairs.size()));
    news++;
    return true;
}

NameLook Emotes::look(const std::vector<std::string>& features) {
    std::lock_guard<std::mutex> hold(lock);
    NameLook out;
    out.known = !flairs.empty();
    if (features.empty()) return out;
    for (const Flair& f : flairs) {
        if (std::find(features.begin(), features.end(), f.name) == features.end()) continue;
        if (!f.badge.url.empty() && out.badges.size() < 8) out.badges.push_back(&f.badge);
        // The most important one that has a colour gives it.
        if (!out.coloured && !out.rainbow && (f.coloured || f.rainbow)) { out.coloured = f.coloured; out.rainbow = f.rainbow; out.r = f.r; out.g = f.g; out.b = f.b; }
    }
    return out;
}

std::vector<const Emote*> Emotes::with(const std::string& part) {
    auto small = [](std::string s) { for (char& c : s) c = char(std::tolower((unsigned char)c)); return s; };
    const std::string wanted = small(part);
    std::vector<const Emote*> first, later;
    std::lock_guard<std::mutex> hold(lock);
    for (const std::string& name : order) {
        const Entry& entry = all[name];
        const size_t at = small(name).find(wanted);
        if (entry.state != Broken && at != std::string::npos) (at ? later : first).push_back(&entry.emote);
    }
    first.insert(first.end(), later.begin(), later.end());
    return first;
}

/**
 * Fetches pictures one after another, as they are asked for. The [first] thread fetches the lists before that.
 * Once the pictures take up too much memory, new ones get only one frame.
 */
void Emotes::work(bool first) {
    while (first && !stopping && !load()) rest(20000, stopping);
    while (first && !stopping && !loadFlairs()) rest(20000, stopping);
    while (!stopping) {
        Entry* next = nullptr;
        bool still;
        {
            std::unique_lock<std::mutex> hold(lock);
            turned.wait(hold, [&] { return stopping || !asked.empty(); });
            if (stopping) return;
            next = asked.front();
            asked.pop_front();
            still = next->still || held > MOST;
        }
        std::string file;
        std::shared_ptr<EmotePicture> made;
        long answer = 0;
        const bool got = httpGet(next->emote.url, file, &answer);
        if (stopping) return;
        if (!got && (answer < 400 || answer >= 500 || answer == 408 || answer == 429)) {
            // The network or the site is away, such as after rest mode. The emote itself may be fine, so ask again later.
            std::lock_guard<std::mutex> hold(lock);
            next->state = Idle;
            next->again = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            continue;
        }
        if (got) made = open(next->emote, file, still);
        if (!made) logLine("Can't show the %s %s", next->emote.name[0] == 1 ? "badge" : "emote", next->emote.name.c_str() + (next->emote.name[0] == 1));
        std::lock_guard<std::mutex> hold(lock);
        if (made) held += made->frames.size() * made->frames[0].size();
        next->picture = made;
        next->state = made ? Here : Broken;
        news++;
    }
}

const Emote* Emotes::find(const std::string& word) {
    if (word.empty() || word[0] == 1) return nullptr;
    std::lock_guard<std::mutex> hold(lock);
    auto found = all.find(word);
    return found == all.end() || found->second.state == Broken ? nullptr : &found->second.emote;
}

std::vector<std::string> Emotes::startingWith(const std::string& start, size_t most) {
    std::vector<std::string> found;
    if (start.size() < 2 || most == 0) return found;
    auto lower = [](char c) { return char(std::tolower((unsigned char)c)); };
    std::string wanted = start;
    for (char& c : wanted) c = lower(c);
    std::lock_guard<std::mutex> hold(lock);
    for (const std::string& name : order) {
        if (name == start || name.size() < wanted.size()) continue;
        auto entry = all.find(name);
        if (entry == all.end() || entry->second.state == Broken) continue;
        bool same = true;
        for (size_t i = 0; i < wanted.size(); i++) if (lower(name[i]) != wanted[i]) { same = false; break; }
        if (same) {
            found.push_back(name);
            if (found.size() == most) break;
        }
    }
    return found;
}

std::shared_ptr<const EmotePicture> Emotes::picture(const Emote* emote, bool still) {
    std::lock_guard<std::mutex> hold(lock);
    Entry& entry = (still ? stills : all)[emote->name];
    if (entry.state == Idle && std::chrono::steady_clock::now() >= entry.again) {
        entry.state = Asked;
        entry.still = still;
        if (still) entry.emote = *emote;
        // The newest first: pages of the emote list that were skipped can wait.
        asked.push_front(&entry);
        turned.notify_one();
    }
    return entry.picture;
}
