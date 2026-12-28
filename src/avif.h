// Reading AVIF, the kind of file some emotes come in.
#pragma once
#include <string>
#include <vector>

/** One run of AV1 pictures from an AVIF file: its colours, or its see-through part. */
struct AvifRun {
    std::string setup;
    std::vector<std::string> parts;
    /** How long each is shown, in thousandths of a second. */
    std::vector<int> lasts;
};

/** Finds the pictures in an AVIF file, at most [most]. False if there are none it understands. Damaged files are safe. */
bool readAvif(const std::string& file, size_t most, AvifRun& colour, AvifRun& alpha);
