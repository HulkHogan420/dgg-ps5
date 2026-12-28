// Fetches the little pictures of streams and makes them all the same size.
#include "thumbs.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include "net.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}

static long long seconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

/** Fetches the pictures that are waited for, one at a time, until stop(). */
void Thumbs::start() {
    thread = std::thread([this] {
        while (true) {
            std::string url, file;
            {
                std::unique_lock<std::mutex> hold(lock);
                auto next = all.end();
                turned.wait(hold, [&] {
                    next = std::find_if(all.begin(), all.end(), [](const auto& e) { return e.second.waiting; });
                    return stopping || next != all.end();
                });
                if (stopping) return;
                url = next->first;
            }
            std::shared_ptr<const Dots> made;
            if (httpGet(url, file)) made = open(file);
            std::lock_guard<std::mutex> hold(lock);
            Entry& entry = all[url];
            entry.waiting = false;
            // An older picture is better than none.
            if (made) { entry.dots = made; news++; }
        }
    });
}

void Thumbs::stop() {
    {
        std::lock_guard<std::mutex> hold(lock);
        stopping = true;
    }
    turned.notify_all();
    if (thread.joinable()) thread.join();
}

/** The picture if it is there, or nothing yet. Asks for it again when it is over a minute old, and forgets old ones. */
std::shared_ptr<const Thumbs::Dots> Thumbs::get(const std::string& url) {
    if (url.compare(0, 8, "https://") || url.size() > 2000) return nullptr;
    std::lock_guard<std::mutex> hold(lock);
    const long long now = seconds();
    if (all.size() > 60 && !all.count(url)) for (auto at = all.begin(); at != all.end();) at = !at->second.waiting && now - at->second.asked > 120 ? all.erase(at) : std::next(at);
    Entry& entry = all[url];
    if (!entry.waiting && (!entry.asked || now - entry.asked > 60)) {
        entry.waiting = true;
        entry.asked = now;
        turned.notify_one();
    }
    return entry.dots;
}

/** Unpacks a JPEG, PNG or WebP and makes it [WIDE] by [HIGH]. Nothing if it can't be opened. */
std::shared_ptr<const Thumbs::Dots> Thumbs::open(const std::string& file) {
    auto starts = [&](const char* s, size_t n) { return file.size() > 16 && !file.compare(0, n, s, n); };
    AVCodecID kind = starts("\xFF\xD8", 2) ? AV_CODEC_ID_MJPEG : starts("\x89PNG", 4) ? AV_CODEC_ID_PNG : starts("RIFF", 4) ? AV_CODEC_ID_WEBP : AV_CODEC_ID_NONE;
    const AVCodec* codec = kind == AV_CODEC_ID_NONE ? nullptr : avcodec_find_decoder(kind);
    AVCodecContext* context = codec ? avcodec_alloc_context3(codec) : nullptr;
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    std::shared_ptr<Dots> out;
    if (context) { context->max_pixels = 4096 * 2304; context->thread_count = 1; }
    if (context && packet && frame && avcodec_open2(context, codec, nullptr) >= 0 && av_new_packet(packet, int(file.size())) >= 0) {
        std::memcpy(packet->data, file.data(), file.size());
        if (avcodec_send_packet(context, packet) >= 0 && (avcodec_send_packet(context, nullptr), avcodec_receive_frame(context, frame)) >= 0) {
            SwsContext* size = sws_getContext(frame->width, frame->height, AVPixelFormat(frame->format), WIDE, HIGH, AV_PIX_FMT_RGBA, SWS_AREA, nullptr, nullptr, nullptr);
            if (size) {
                // The library may write a little past the end of a row.
                std::vector<uint8_t> wide(size_t(WIDE * 4 + 64) * HIGH + 64);
                uint8_t* target[4] = {wide.data()};
                int lines[4] = {WIDE * 4 + 64};
                sws_scale(size, frame->data, frame->linesize, 0, frame->height, target, lines);
                sws_freeContext(size);
                out = std::make_shared<Dots>(size_t(WIDE * HIGH * 4));
                for (int y = 0; y < HIGH; y++) std::memcpy(&(*out)[size_t(y * WIDE * 4)], &wide[size_t(y * lines[0])], size_t(WIDE * 4));
            }
        }
    }
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&context);
    return out;
}
