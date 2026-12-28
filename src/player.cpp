// Plays a live video. Several things happen at the same time, each on its own thread:
//
//   1. session() opens the address and keeps reading. Sound is unpacked there right away and put in [sounds].
//      The packed pictures only go into [packets].
//   2. video() unpacks those pictures, makes them the right size and puts them in [ready].
//   3. feed() is called by SDL whenever the speakers need more sound. How far the sound has come is the
//      clock that everything else follows.
//   4. picture() is called by the screen, and gives the picture that belongs to that moment.
//
// [data] guards what they share, and [moved] wakes whoever waits for a change. Every new address gets a higher
// number, [wish]. Work that began under an older number sees that and stops by itself.
#include "player.h"
#include <SDL2/SDL.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include "net.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

static const int RATE = 48000;

static double seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

Picture::~Picture() { av_frame_free(&frame); }

/** Opens the sound and starts the thread that plays. Without sound the video still works. */
void Player::start(const std::string& folder) {
    assets = folder;
    // Its own messages can hold the video's address, which has a key in it.
    av_log_set_level(AV_LOG_QUIET);
    SDL_AudioSpec want{}, got{};
    want.freq = RATE;
    want.format = AUDIO_S16LSB;
    want.channels = 2;
    want.samples = 1024;
    want.callback = feed;
    want.userdata = this;
    device = SDL_OpenAudioDevice(nullptr, 0, &want, &got, 0);
    if (device) SDL_PauseAudioDevice(device, 0);
    else logLine("No sound: %s", SDL_GetError());
    worker = std::thread([this] { run(); });
}

void Player::shutdown() {
    {
        std::lock_guard<std::mutex> hold(lock);
        quitting = true;
    }
    turned.notify_all();
    moved.notify_all();
    if (worker.joinable()) worker.join();
    if (device) SDL_CloseAudioDevice(device);
    device = 0;
}

void Player::play(const std::string& url) {
    {
        std::lock_guard<std::mutex> hold(lock);
        address = url;
        over = false;
        wish++;
    }
    turned.notify_all();
    moved.notify_all();
}

void Player::stop() { play(""); }

/** Plays one address after another, and clears everything away in between. */
void Player::run() {
    while (!quitting) {
        std::string url;
        int turn;
        {
            std::unique_lock<std::mutex> hold(lock);
            turned.wait(hold, [&] { return quitting || !address.empty(); });
            if (quitting) return;
            url.swap(address);
            turn = wish;
        }
        session(url, turn);
        std::lock_guard<std::mutex> hold(data);
        for (AVPacket*& packet : packets) av_packet_free(&packet);
        packets.clear();
        sounds.clear();
        soundSize = 0;
        flowing = hasSound = false;
        ready.clear();
        now = nullptr;
        if (current(turn)) over = true;
    }
}

// ---- Sound, and the time everything follows -------------------------------------------------

/** SDL asks for the next bit of sound here, on its own thread. */
void Player::feed(void* self, unsigned char* out, int size) {
    Player& p = *static_cast<Player*>(self);
    std::memset(out, 0, size_t(size));
    size_t want = size_t(size) / 2, done = 0;
    auto* to = reinterpret_cast<short*>(out);
    std::lock_guard<std::mutex> hold(p.data);
    if (!p.hasSound) return;
    // Begin, or go on after running dry, with a second and a half in hand.
    if (!p.flowing && (p.soundSize > RATE * 2 * 3 / 2 || (p.finished && p.soundSize))) p.flowing = true;
    if (!p.flowing) return;
    p.heardWhen = seconds();
    if (!p.sounds.empty()) p.heardAt = p.sounds.front().at + double(p.sounds.front().used / 2) / RATE;
    int peak = 0;
    while (done < want && !p.sounds.empty()) {
        Sound& s = p.sounds.front();
        size_t n = std::min(want - done, s.samples.size() - s.used);
        std::memcpy(to + done, s.samples.data() + s.used, n * 2);
        for (size_t i = 0; i < n; i++) peak = std::max(peak, std::abs(int(to[done + i])));
        done += n;
        s.used += n;
        p.soundSize -= n;
        if (s.used == s.samples.size()) p.sounds.pop_front();
    }
    p.level = std::max(p.level * 0.9, peak / 32768.0);
    if (done < want) p.flowing = false;
    p.moved.notify_all();
}

/** Call while holding [data]. */
double Player::clock() {
    if (!flowing) return heardAt;
    // Without sound the picture runs on its own time.
    double since = seconds() - heardWhen;
    return heardAt + (hasSound ? std::min(since, 0.1) : since);
}

bool Player::waiting() {
    std::lock_guard<std::mutex> hold(data);
    return !flowing;
}

double Player::soundLevel() {
    std::lock_guard<std::mutex> hold(data);
    return level;
}

/** The picture for this moment. Goes past those that are already too old, and gives the same one again if nothing newer is due. */
std::shared_ptr<Picture> Player::picture() {
    std::lock_guard<std::mutex> hold(data);
    if (!hasSound && !flowing && ready.size() >= 3) {
        flowing = true;
        heardAt = ready.front()->at;
        heardWhen = seconds();
    }
    // The very first picture may show before the sound begins.
    if (!now && !ready.empty()) {
        now = ready.front();
        ready.pop_front();
        shown++;
        moved.notify_all();
    }
    if (flowing) {
        double time = clock() + 0.008;
        bool next = false;
        // A picture far away means the stream's own clock jumped, so don't wait for it.
        while (!ready.empty() && (ready.front()->at <= time || ready.front()->at > time + 10)) {
            if (next) dropped++;
            now = ready.front();
            ready.pop_front();
            next = true;
        }
        if (next) {
            shown++;
            moved.notify_all();
        }
    }
    return now;
}

// ---- Reading and unpacking ------------------------------------------------------------------

/** What openSafely needs to know, as FFmpeg hands on only one thing. */
struct Guard {
    std::string certificates;
    int (*open)(AVFormatContext*, AVIOContext**, const char*, int, AVDictionary**);
    std::atomic<int>* wish;
    std::atomic<bool>* quitting;
    int turn;
};

/** Every address the video asks for must be https with a trusted certificate. */
static int openSafely(AVFormatContext* format, AVIOContext** io, const char* url, int flags, AVDictionary** options) {
    auto* guard = static_cast<Guard*>(format->opaque);
    if (std::strncmp(url, "https://", 8) != 0) return AVERROR(EPERM);
    AVDictionary* own = nullptr;
    if (!options) options = &own;
    av_dict_set(options, "ca_file", guard->certificates.c_str(), 0);
    av_dict_set(options, "tls_verify", "1", 0);
    av_dict_set(options, "rw_timeout", "10000000", 0);
    av_dict_set(options, "user_agent", "DGG-PS5/0.1", 0);
    int result = guard->open(format, io, url, flags, options);
    av_dict_free(&own);
    return result;
}

/** Gets FFmpeg ready to unpack the sound or the pictures, or gives nothing if it can't. */
static AVCodecContext* unpacker(AVStream* stream, int threads) {
    const AVCodec* codec = avcodec_find_decoder(stream->codecpar->codec_id);
    AVCodecContext* context = codec ? avcodec_alloc_context3(codec) : nullptr;
    if (!context) return nullptr;
    avcodec_parameters_to_context(context, stream->codecpar);
    context->pkt_timebase = stream->time_base;
    context->thread_count = threads;
    if (avcodec_open2(context, codec, nullptr) < 0) avcodec_free_context(&context);
    return context;
}

/** Plays one address from beginning to end. Returns when the video is over, can't be opened, or isn't wanted any more. */
void Player::session(const std::string& url, int turn) {
    // Open the address. FFmpeg asks [interrupt_callback] all the time whether to give up.
    Guard guard{assets + "/ca-bundle.crt", nullptr, &wish, &quitting, turn};
    AVFormatContext* format = avformat_alloc_context();
    if (!format) return;
    guard.open = format->io_open;
    format->opaque = &guard;
    format->io_open = openSafely;
    format->interrupt_callback = {[](void* g) {
        auto* guard = static_cast<Guard*>(g);
        return int(*guard->wish != guard->turn || *guard->quitting);
    }, &guard};
    AVDictionary* options = nullptr;
    av_dict_set(&options, "http_persistent", "0", 0);
    av_dict_set(&options, "protocol_whitelist", "https,tls,tcp,crypto", 0);
    const AVInputFormat* hls = av_find_input_format("hls");
    double began = seconds();
    int result = avformat_open_input(&format, url.c_str(), hls, &options);
    av_dict_free(&options);
    if (result < 0) {
        char why[128];
        av_strerror(result, why, sizeof why);
        if (current(turn)) logLine("Couldn't open the video: %s", why);
        return;
    }
    // See what's in it, and get ready to unpack the best picture and sound.
    format->max_analyze_duration = 3 * AV_TIME_BASE;
    avformat_find_stream_info(format, nullptr);
    int v = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    int a = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    AVCodecContext* pictures = v >= 0 ? unpacker(format->streams[v], 6) : nullptr;
    AVCodecContext* sound = a >= 0 && device ? unpacker(format->streams[a], 1) : nullptr;
    SwrContext* convert = nullptr;
    {
        std::lock_guard<std::mutex> hold(data);
        hasSound = sound;
        finished = false;
        heardAt = 0;
    }
    if (pictures) logLine("Video open after %.1f s: %dx%d, sound %s", seconds() - began, pictures->width, pictures->height, sound ? "yes" : "no");

    // The pictures get a thread of their own, and this one goes on reading.
    std::thread drawer;
    if (pictures) drawer = std::thread([&] { video(pictures, av_q2d(format->streams[v]->time_base), turn); });
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    double soundTime = 0;
    int rate = 0, channels = 0, kind = -1;
    while (current(turn) && (pictures || sound)) {
        {
            // Enough of both in hand: wait until some is used.
            std::unique_lock<std::mutex> hold(data);
            moved.wait_for(hold, std::chrono::milliseconds(200), [&] {
                bool enough = (!sound || soundSize > size_t(RATE) * 2 * 4) && (!pictures || packets.size() > 240);
                return !current(turn) || (!enough && packets.size() < 3000);
            });
            if (((!sound || soundSize > size_t(RATE) * 2 * 4) && (!pictures || packets.size() > 240)) || packets.size() >= 3000) continue;
        }
        result = av_read_frame(format, packet);
        if (result == AVERROR(EAGAIN)) continue;
        if (result < 0) break;
        if (packet->stream_index == v && pictures) {
            AVPacket* mine = av_packet_alloc();
            av_packet_move_ref(mine, packet);
            std::lock_guard<std::mutex> hold(data);
            packets.push_back(mine);
            moved.notify_all();
        } else if (packet->stream_index == a && sound && avcodec_send_packet(sound, packet) >= 0) {
            while (avcodec_receive_frame(sound, frame) >= 0) {
                AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
                // A Twitch ad can have another kind of sound than the stream after it.
                if (!convert || rate != frame->sample_rate || channels != frame->ch_layout.nb_channels || kind != frame->format) {
                    swr_free(&convert);
                    rate = frame->sample_rate;
                    channels = frame->ch_layout.nb_channels;
                    kind = frame->format;
                    swr_alloc_set_opts2(&convert, &stereo, AV_SAMPLE_FMT_S16, RATE, &frame->ch_layout, AVSampleFormat(frame->format), frame->sample_rate, 0, nullptr);
                    if (!convert || swr_init(convert) < 0) break;
                }
                // Now make it 48000 a second, left and right, whatever it was, and note when it belongs.
                Sound s;
                s.used = 0;
                s.samples.resize(size_t(swr_get_out_samples(convert, frame->nb_samples)) * 2);
                auto* out = reinterpret_cast<uint8_t*>(s.samples.data());
                int count = swr_convert(convert, &out, int(s.samples.size() / 2), const_cast<const uint8_t**>(frame->extended_data), frame->nb_samples);
                if (count <= 0) continue;
                s.samples.resize(size_t(count) * 2);
                if (frame->best_effort_timestamp != AV_NOPTS_VALUE) soundTime = double(frame->best_effort_timestamp) * av_q2d(format->streams[a]->time_base);
                s.at = soundTime;
                soundTime += double(count) / RATE;
                std::lock_guard<std::mutex> hold(data);
                soundSize += s.samples.size();
                sounds.push_back(std::move(s));
            }
        }
        av_packet_unref(packet);
    }
    {
        std::unique_lock<std::mutex> hold(data);
        finished = true;
        moved.notify_all();
        // Let what's left play out.
        auto end = std::chrono::steady_clock::now() + std::chrono::seconds(12);
        while (current(turn) && (soundSize || !packets.empty() || !ready.empty()) && std::chrono::steady_clock::now() < end)
            moved.wait_for(hold, std::chrono::milliseconds(100));
        ready.clear();
        for (AVPacket*& left : packets) av_packet_free(&left);
        packets.clear();
        moved.notify_all();
    }
    if (drawer.joinable()) drawer.join();
    av_packet_free(&packet);
    av_frame_free(&frame);
    swr_free(&convert);
    avcodec_free_context(&pictures);
    avcodec_free_context(&sound);
    avformat_close_input(&format);
}

// ---- Pictures -------------------------------------------------------------------------------

/**
 * Turns packed pictures into ones that can be drawn, a few ahead of time. [unit] is how many seconds one step of the
 * video's own clock takes.
 */
void Player::video(AVCodecContext* codec, double unit, int turn) {
    SwsContext* scaler = nullptr;
    int from[3] = {0, 0, -1}, to[2] = {0, 0}, late = 0;
    AVFrame* frame = av_frame_alloc();
    while (current(turn)) {
        AVPacket* packet = nullptr;
        {
            std::unique_lock<std::mutex> hold(data);
            moved.wait_for(hold, std::chrono::milliseconds(200), [&] { return !packets.empty() || finished || !current(turn); });
            if (packets.empty()) {
                if (finished) break;
                continue;
            }
            packet = packets.front();
            packets.pop_front();
            moved.notify_all();
        }
        // One packed picture in, and none, one or more finished ones out.
        avcodec_send_packet(codec, packet);
        av_packet_free(&packet);
        while (current(turn) && avcodec_receive_frame(codec, frame) >= 0) {
            double at = double(frame->best_effort_timestamp) * unit;
            std::shared_ptr<Picture> target;
            {
                std::unique_lock<std::mutex> hold(data);
                while (current(turn) && ready.size() >= 5) moved.wait_for(hold, std::chrono::milliseconds(200));
                double behind = flowing ? clock() - at : 0;
                // Too late to be seen: skip it, but still show one now and then.
                if (behind > 0.1 && behind < 10 && ++late % 6) {
                    dropped++;
                    continue;
                }
                for (auto& old : pool) if (old.use_count() == 1) target = old;
                if (!target) pool.push_back(target = std::make_shared<Picture>());
            }
            if (!current(turn)) break;
            // Fit the space without stretching.
            int w = wide, h = high;
            if (frame->width * h > frame->height * w) h = frame->height * w / frame->width & ~1;
            else w = frame->width * h / frame->height & ~1;
            // A new kind of picture, or another size on the screen, needs a new scaler.
            if (!scaler || from[0] != frame->width || from[1] != frame->height || from[2] != frame->format || to[0] != w || to[1] != h) {
                sws_freeContext(scaler);
                scaler = sws_alloc_context();
                av_opt_set_int(scaler, "srcw", frame->width, 0);
                av_opt_set_int(scaler, "srch", frame->height, 0);
                av_opt_set_int(scaler, "src_format", frame->format, 0);
                av_opt_set_int(scaler, "dstw", w, 0);
                av_opt_set_int(scaler, "dsth", h, 0);
                av_opt_set_int(scaler, "dst_format", AV_PIX_FMT_RGBA, 0);
                av_opt_set_int(scaler, "sws_flags", SWS_BILINEAR, 0);
                av_opt_set_int(scaler, "threads", 4, 0);
                if (sws_init_context(scaler, nullptr, nullptr) < 0) {
                    logLine("Can't draw this video");
                    sws_freeContext(scaler);
                    scaler = nullptr;
                    break;
                }
                bool old = frame->colorspace == AVCOL_SPC_SMPTE170M || frame->colorspace == AVCOL_SPC_BT470BG;
                const int* colours = sws_getCoefficients(old ? SWS_CS_ITU601 : SWS_CS_ITU709);
                sws_setColorspaceDetails(scaler, colours, frame->color_range == AVCOL_RANGE_JPEG, colours, 1, 0, 1 << 16, 1 << 16);
                from[0] = frame->width; from[1] = frame->height; from[2] = frame->format;
                to[0] = w; to[1] = h;
            }
            // This one was used for another size before, or never.
            if (target->w != w || target->h != h) {
                av_frame_free(&target->frame);
                target->frame = av_frame_alloc();
                target->frame->format = AV_PIX_FMT_RGBA;
                target->frame->width = target->w = w;
                target->frame->height = target->h = h;
                if (av_frame_get_buffer(target->frame, 0) < 0) { target->w = 0; break; }
            }
            if (sws_scale_frame(scaler, target->frame, frame) < 0) continue;
            target->at = at;
            std::lock_guard<std::mutex> hold(data);
            ready.push_back(target);
        }
    }
    av_frame_free(&frame);
    sws_freeContext(scaler);
}
