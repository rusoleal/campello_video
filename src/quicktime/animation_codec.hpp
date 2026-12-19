#pragma once

// QuickTime Animation ('rle '): each frame a run-length coded picture,
// lossless. 32-bit frames are A, R, G, B bytes (straight alpha); 24-bit ones
// R, G, B.
//
// A sample: its size (4 bytes), a header (2 bytes; 0x0008: only some lines
// follow, then the first line and the number of lines, each 2 bytes followed
// by 2 unused), then per line a skip byte (pixels to keep from the previous
// frame, plus one) and codes until -1: 0 another skip byte, -n a pixel
// repeated n times, n that many pixels. A sample under 8 bytes keeps the
// previous frame.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace systems::leal::campello_video::quicktime {

/// Codes one RGBA frame (`bytesPerRow` apart) as a key frame, every line,
/// 32-bit with `alpha`, else 24-bit. Replaces `out`.
void encodeAnimation(const std::uint8_t* rgba, std::size_t bytesPerRow, std::uint32_t width, std::uint32_t height,
                     bool alpha, std::vector<std::uint8_t>& out);

/// Decodes one sample of `depth` bits (24 or 32) onto `rgba` (width x height,
/// tightly packed RGBA, holding the previous frame: lines and pixels the
/// sample skips keep it). 24-bit pixels come out opaque. False if the sample
/// is malformed.
[[nodiscard]] bool decodeAnimation(const std::uint8_t* data, std::size_t size, std::uint32_t width,
                                   std::uint32_t height, int depth, std::vector<std::uint8_t>& rgba);

} // namespace systems::leal::campello_video::quicktime
