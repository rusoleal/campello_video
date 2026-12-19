#pragma once

// A QuickTime movie's index (the 'moov' box): one video track and an optional
// timecode track, built for writing and parsed for reading. The samples
// themselves live in the 'mdat' box; the index says where.

#include "bytes.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace systems::leal::campello_video::quicktime {

/// The timecode track: its one sample, a frame count, starts the clip.
struct Timecode {
    std::uint32_t flags = 0;          ///< 0x1 drop-frame, 0x2 wraps at 24 hours.
    std::uint32_t timescale = 0;      ///< Ticks per second (the video's).
    std::uint32_t frameDuration = 0;  ///< Ticks per frame.
    std::uint8_t framesPerSecond = 0; ///< Rounded: 24, 25, 30, 60...
    std::uint64_t sampleOffset = 0;   ///< Where its 4-byte sample is in the file.
    std::uint32_t startFrame = 0;     ///< The sample's value (reading).
};

/// What a movie holds, as far as this library writes or reads it.
struct Movie {
    std::uint32_t timescale = 0;       ///< The video's ticks per second.
    std::uint32_t sampleDuration = 0;  ///< Ticks per frame (the first, reading).
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::string fourCC;                ///< The video sample description's codec.
    std::uint16_t depth = 0;           ///< Bits per pixel, from the description.
    /// The video sample description (writing): its whole entry, from its size.
    Bytes sampleEntry;
    std::vector<std::uint64_t> offsets;  ///< Per video sample.
    std::vector<std::uint32_t> sizes;    ///< Per video sample.
    std::optional<Timecode> timecode;
};

/// The sample description of a QuickTime Animation track, tagged Rec.709.
[[nodiscard]] Bytes animationSampleEntry(std::uint32_t width, std::uint32_t height, bool alpha);

/// The 'moov' box for `movie` (offsets and sizes of every sample filled in).
[[nodiscard]] Bytes buildMovie(const Movie& movie);

/// Reads `path`'s index: its first video track (and its timecode, read from
/// the file). False with the reason in `error` if it isn't a movie this can
/// read.
[[nodiscard]] bool readMovie(const std::string& path, Movie& movie, std::string& error);

} // namespace systems::leal::campello_video::quicktime
