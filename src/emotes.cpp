#include "emotes.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <regex>
#include "json.h"
#include "net.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
#include <webp/demux.h>
}

// Enough for every emote in use at once. Past this, new ones are shown without moving.
static const size_t MOST = size_t(64) << 20;
static const int MOST_FRAMES = 160, TALLEST = 46;

const std::vector<uint8_t>& EmotePicture::at(uint32_t age, bool& moving) const {
    if (frames.size() < 2) return frames[0];
    uint32_t round = uint32_t(std::max(1, ends.back()));
    if (age / round >= uint32_t(rounds)) return frames[size_t(rest)];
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

std::vector<Emote> Emotes::read(const std::string& json, const std::string& css) {
    // Only the resting look counts, not what happens when a mouse points at it.
    std::map<std::string, std::string> rules;
    for (size_t at = css.find(".emote."); at != std::string::npos; at = css.find(".emote.", at + 1)) {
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
        e.url = image["url"].str();
        int full = int(image["width"].num());
        e.height = int(image["height"].num());
        if (e.name.empty() || e.url.compare(0, 23, "https://cdn.destiny.gg/") || full < 1 || e.height < 1 || full > 16384 || e.height > 1024) continue;
        const std::string& rule = rules[e.name];
        int steps = 1;
        for (std::sregex_iterator i(rule.begin(), rule.end(), STEPS), none; i != none; ++i) steps = std::max(steps, std::atoi((*i)[1].str().c_str()));
        double shown = 0;
        // The first rule gives the whole strip's size, a later one the size of a single frame.
        bool strip = pixels(rule, "width", shown) && steps > 1 && std::lround(shown) > 0 && std::lround(shown) * 2 <= full;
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
    int one = std::min(columns > 1 || first ? e.width : w, w);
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

std::shared_ptr<EmotePicture> Emotes::open(const Emote& e, const std::string& file, bool still) {
    auto out = std::make_shared<EmotePicture>();
    auto starts = [&](const char* s, size_t n) { return file.size() > 16 && !file.compare(0, n, s, n); };
    // Only the still or the animated WebP reader gets the file; the other leaves it alone.
    if (starts("RIFF", 4) && !file.compare(8, 4, "WEBP") && animatedWebP(e, file, still, *out)) return out;
    bool gif = starts("GIF8", 4);
    AVCodecID kind = gif ? AV_CODEC_ID_GIF : starts("\x89PNG", 4) ? AV_CODEC_ID_PNG : starts("RIFF", 4) ? AV_CODEC_ID_WEBP : AV_CODEC_ID_NONE;
    const AVCodec* codec = kind == AV_CODEC_ID_NONE ? nullptr : avcodec_find_decoder(kind);
    AVCodecContext* context = codec ? avcodec_alloc_context3(codec) : nullptr;
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    AVFormatContext* format = nullptr;
    AVIOContext* io = nullptr;
    struct Source { const std::string& file; size_t at; } source{file, 0};
    bool good = context && packet && frame;
    if (good) {
        context->max_pixels = 16384 * 1024;
        context->thread_count = 1;
    }
    if (good && gif) {
        // Comes in many parts, each with its own time.
        io = avio_alloc_context(static_cast<uint8_t*>(av_malloc(4096)), 4096, 0, &source, [](void* p, uint8_t* to, int size) {
            auto* s = static_cast<Source*>(p);
            size_t n = std::min(size_t(size), s->file.size() - s->at);
            if (!n) return AVERROR_EOF;
            std::memcpy(to, s->file.data() + s->at, n);
            s->at += n;
            return int(n);
        }, nullptr, nullptr);
        format = avformat_alloc_context();
        if (format) format->pb = io;
        good = io && format && avformat_open_input(&format, "", av_find_input_format("gif"), nullptr) >= 0 && format->nb_streams == 1 &&
            avcodec_parameters_to_context(context, format->streams[0]->codecpar) >= 0;
    }
    good = good && avcodec_open2(context, codec, nullptr) >= 0;
    if (good && gif) {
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
            // Lists can be older than the picture: never read past its edge.
            int count = std::min({e.frames, frame->width / std::max(1, e.width), MOST_FRAMES});
            int rest = std::max(0, std::min(e.rest, frame->width / std::max(1, e.width) - 1));
            if (still || count < 2) cut(frame, e, e.frames > 1 ? rest : 0, 1, *out);
            else if (cut(frame, e, 0, count, *out)) {
                for (int i = 1; i <= count; i++) out->ends.push_back(i * e.millis);
                out->rest = rest;
                if (rest >= count && cut(frame, e, rest, 1, *out)) out->rest = count;
            }
        }
    }
    if (out->ends.size() > 1) out->rounds = std::max(1, std::min(4, 6000 / std::max(1, out->ends.back())));
    if (format) avformat_close_input(&format);
    if (io) { av_freep(&io->buffer); avio_context_free(&io); }
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&context);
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
    std::string json, css, flairs, names, colours;
    if (!httpGet("https://cdn.destiny.gg/emotes/emotes.json", json) || !httpGet("https://cdn.destiny.gg/emotes/emotes.css", css)) return false;
    std::vector<Emote> list = read(json, css);
    if (list.empty()) return false;
    if (httpGet("https://cdn.destiny.gg/flairs/flairs.json", flairs)) {
        Json read = Json::parse(flairs);
        std::stable_sort(read.list.begin(), read.list.end(), [](const Json& a, const Json& b) { return a["priority"].num() < b["priority"].num(); });
        for (const Json& f : read.list) if (f["color"].str().size() == 7) colours += (colours.empty() ? "[" : ",[") + Json::quote(f["name"].str()) + "," + Json::quote(f["color"].str()) + "]";
    }
    std::lock_guard<std::mutex> hold(lock);
    for (const Emote& e : list) {
        names += (names.empty() ? "" : ",") + Json::quote(e.name);
        all[e.name].emote = e;
    }
    forPage = "{\"emotes\":[" + names + "],\"colours\":[" + colours + "]}";
    logLine("%d emotes", int(all.size()));
    news++;
    return true;
}

void Emotes::work(bool first) {
    while (first && !stopping && !load()) rest(20000, stopping);
    while (!stopping) {
        Entry* next = nullptr;
        bool still;
        {
            std::unique_lock<std::mutex> hold(lock);
            turned.wait(hold, [&] { return stopping || !asked.empty(); });
            if (stopping) return;
            next = asked.front();
            asked.pop_front();
            still = held > MOST;
        }
        std::string file;
        std::shared_ptr<EmotePicture> made;
        bool got = false;
        for (int tries = 0; tries < 3 && !got && !stopping; tries++) {
            if (tries) rest(3000 << tries, stopping);
            got = !stopping && httpGet(next->emote.url, file);
        }
        if (got) made = open(next->emote, file, still);
        if (stopping) return;
        if (!made) logLine("Can't show the emote %s", next->emote.name.c_str());
        std::lock_guard<std::mutex> hold(lock);
        if (made) held += made->frames.size() * made->frames[0].size();
        next->picture = made;
        next->state = made ? Here : Broken;
        news++;
    }
}

const Emote* Emotes::find(const std::string& word) {
    std::lock_guard<std::mutex> hold(lock);
    auto found = all.find(word);
    return found == all.end() || found->second.state == Broken ? nullptr : &found->second.emote;
}

std::shared_ptr<const EmotePicture> Emotes::picture(const Emote* emote) {
    std::lock_guard<std::mutex> hold(lock);
    Entry& entry = all[emote->name];
    if (entry.state == Idle) {
        entry.state = Asked;
        asked.push_back(&entry);
        turned.notify_one();
    }
    return entry.picture;
}

std::string Emotes::page() {
    std::lock_guard<std::mutex> hold(lock);
    return forPage;
}
