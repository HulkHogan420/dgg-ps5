// Takes an AVIF picture file apart, so that dav1d can unpack the AV1 pictures inside it.
#include "avif.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>

/** Part of the file. Reading past its end gives zeros. */
struct Span {
    const char* at = nullptr;
    size_t size = 0;
    uint64_t number(size_t from, size_t bytes) const {
        uint64_t n = 0;
        if (from > size || bytes > size - from) return 0;
        for (size_t i = 0; i < bytes; i++) n = n << 8 | uint8_t(at[from + i]);
        return n;
    }
    Span from(size_t skip) const { return skip >= size ? Span{} : Span{at + skip, size - skip}; }
    bool named(size_t from, const char* name) const { return from <= size && size - from >= 4 && !std::memcmp(at + from, name, 4); }
    std::string text() const { return at ? std::string(at, size) : std::string(); }
};

/** Calls [each] with the name and contents of every box in [in]. */
template <class F> static void boxes(Span in, F each) {
    while (in.size >= 8) {
        uint64_t whole = in.number(0, 4);
        size_t head = 8;
        if (whole == 1) { whole = in.number(8, 8); head = 16; }
        if (whole == 0) whole = in.size;
        if (whole < head || whole > in.size) return;
        each(std::string(in.at + 4, 4), Span{in.at + head, size_t(whole) - head});
        in = in.from(size_t(whole));
    }
}

/** The first box called [name] in [in]. */
static Span box(Span in, const char* name) {
    Span found;
    boxes(in, [&](const std::string& n, Span s) { if (!found.at && n == name) found = s; });
    return found;
}

static std::string setupIn(Span properties) { return box(properties, "av1C").from(4).text(); }

/** An animation is kept like a film. */
static bool readFilm(Span track, Span file, size_t most, AvifRun& run, bool& seeThrough) {
    const Span media = box(track, "mdia"), table = box(box(media, "minf"), "stbl");
    const Span head = box(media, "mdhd"), about = box(table, "stsd");
    seeThrough = box(media, "hdlr").named(8, "auxv");
    const uint64_t scale = head.number(head.number(0, 1) == 1 ? 20 : 12, 4);
    if (!scale || !about.named(12, "av01")) return false;
    run.setup = setupIn(about.from(8 + 86));
    const Span sizes = box(table, "stsz"), groups = box(table, "stsc"), times = box(table, "stts");
    Span places = box(table, "stco");
    size_t wide = 4;
    if (!places.at) { places = box(table, "co64"); wide = 8; }
    const uint64_t same = sizes.number(4, 4), count = std::min<uint64_t>(sizes.number(8, 4), most), chunks = places.number(4, 4), kinds = groups.number(4, 4);
    uint64_t kind = 0, timeRow = 0, timeLeft = times.number(8, 4);
    for (uint64_t chunk = 0; chunk < chunks && run.parts.size() < count && 8 + (chunk + 1) * wide <= places.size; chunk++) {
        while (kind + 1 < kinds && 8 + (kind + 2) * 12 <= groups.size && groups.number(size_t(8 + (kind + 1) * 12), 4) <= chunk + 1) kind++;
        uint64_t place = places.number(size_t(8 + chunk * wide), wide);
        for (uint64_t i = groups.number(size_t(8 + kind * 12 + 4), 4); i && run.parts.size() < count; i--) {
            const uint64_t size = same ? same : sizes.number(12 + run.parts.size() * 4, 4);
            if (!size || place > file.size || size > file.size - place) return !run.parts.empty();
            run.parts.emplace_back(file.at + place, size_t(size));
            place += size;
            while (!timeLeft && 8 + (timeRow + 2) * 8 <= times.size) timeLeft = times.number(size_t(8 + ++timeRow * 8), 4);
            if (timeLeft) timeLeft--;
            run.lasts.push_back(int(std::min<uint64_t>(times.number(size_t(8 + timeRow * 8 + 4), 4) * 1000 / scale, 10000)));
        }
    }
    return !run.parts.empty();
}

/** A still picture is a numbered item, with another item for its see-through part. */
static void readStill(Span meta, Span file, AvifRun& colour, AvifRun& alpha) {
    const Span chosen = box(meta, "pitm"), list = box(meta, "iinf"), where = box(meta, "iloc"), links = box(meta, "iref"), about = box(meta, "iprp"), inside = box(meta, "idat");
    const uint64_t main = chosen.number(4, chosen.number(0, 1) ? 4 : 2);
    std::map<uint64_t, bool> pictures;
    boxes(list.from(list.number(0, 1) ? 8 : 6), [&](const std::string& name, Span s) {
        const size_t wide = s.number(0, 1) == 3 ? 4 : 2;
        if (name == "infe" && s.number(0, 1) >= 2) pictures[s.number(4, wide)] = s.named(4 + wide + 2, "av01");
    });
    uint64_t other = 0;
    boxes(links.from(4), [&](const std::string& name, Span s) {
        const size_t wide = links.number(0, 1) ? 4 : 2;
        const uint64_t from = s.number(0, wide);
        if (name != "auxl" || other || from == main) return;
        for (size_t i = 0; i < s.number(wide, 2) && wide + 2 + (i + 1) * wide <= s.size; i++) if (s.number(wide + 2 + i * wide, wide) == main) other = from;
    });
    // Which descriptions belong to an item.
    std::vector<Span> kinds;
    boxes(box(about, "ipco"), [&](const std::string& name, Span s) { kinds.push_back(name == "av1C" ? s : Span{}); });
    const Span ties = box(about, "ipma");
    auto setup = [&](uint64_t id) {
        const size_t wide = ties.number(0, 1) ? 4 : 2, each = ties.number(3, 1) & 1 ? 2 : 1;
        size_t at = 8;
        for (uint64_t i = ties.number(4, 4); i && at < ties.size; i--) {
            const bool ours = ties.number(at, wide) == id;
            const size_t many = size_t(ties.number(at + wide, 1));
            at += wide + 1;
            for (size_t k = 0; k < many; k++, at += each) {
                const size_t which = size_t(ties.number(at, each) & (each == 2 ? 0x7FFF : 0x7F));
                if (ours && which && which <= kinds.size() && kinds[which - 1].at) return kinds[which - 1].from(4).text();
            }
        }
        return std::string();
    };
    const uint64_t version = where.number(0, 1);
    const size_t offsetSize = size_t(where.number(4, 1) >> 4), lengthSize = size_t(where.number(4, 1) & 15), baseSize = size_t(where.number(5, 1) >> 4), indexSize = version ? size_t(where.number(5, 1) & 15) : 0;
    if (offsetSize > 8 || lengthSize > 8 || baseSize > 8 || indexSize > 8) return;
    const size_t wide = version == 2 ? 4 : 2;
    size_t at = 6 + wide;
    for (uint64_t i = where.number(6, wide); i && at < where.size; i--) {
        const uint64_t id = where.number(at, wide);
        at += wide;
        const bool within = version && (where.number(at, 2) & 15) == 1;
        at += version ? 4 : 2;
        const uint64_t base = where.number(at, baseSize);
        at += baseSize;
        const uint64_t many = where.number(at, 2);
        at += 2;
        std::string bytes;
        const Span& source = within ? inside : file;
        for (uint64_t k = 0; k < many && at < where.size; k++) {
            at += indexSize;
            const uint64_t place = base + where.number(at, offsetSize);
            at += offsetSize;
            uint64_t length = where.number(at, lengthSize);
            at += lengthSize;
            if (place > source.size) continue;
            length = std::min<uint64_t>(length ? length : source.size, source.size - place);
            if (bytes.size() + length > file.size) break;
            bytes.append(source.at ? source.at + place : "", size_t(length));
        }
        if (bytes.empty() || !pictures[id] || (id != main && (!other || id != other))) continue;
        AvifRun& run = id == main ? colour : alpha;
        run.setup = setup(id);
        run.parts.assign(1, bytes);
        run.lasts.assign(1, 0);
    }
}

bool readAvif(const std::string& bytes, size_t most, AvifRun& colour, AvifRun& alpha) {
    const Span file{bytes.data(), bytes.size()};
    boxes(box(file, "moov"), [&](const std::string& name, Span track) {
        AvifRun run;
        bool seeThrough = false;
        if (name != "trak" || !readFilm(track, file, most, run, seeThrough)) return;
        AvifRun& to = seeThrough ? alpha : colour;
        if (to.parts.empty()) to = run;
    });
    if (colour.parts.empty()) {
        alpha = AvifRun();
        readStill(box(file, "meta").from(4), file, colour, alpha);
    }
    return !colour.parts.empty();
}
