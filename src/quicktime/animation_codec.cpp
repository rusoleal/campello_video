#include "animation_codec.hpp"

#include <cstring>

namespace systems::leal::campello_video::quicktime {

namespace {

constexpr std::size_t MAX_RUN = 128;      // -128: the longest repeat
constexpr std::size_t MAX_LITERAL = 127;  // 127: the longest stretch of pixels

bool samePixel(const std::uint8_t* row, std::size_t a, std::size_t b, bool alpha) noexcept {
    const std::uint8_t* p = row + a * 4;
    const std::uint8_t* q = row + b * 4;
    return p[0] == q[0] && p[1] == q[1] && p[2] == q[2] && (!alpha || p[3] == q[3]);
}

void putPixel(std::vector<std::uint8_t>& out, const std::uint8_t* p, bool alpha) {
    if (alpha) out.push_back(p[3]);
    out.push_back(p[0]);
    out.push_back(p[1]);
    out.push_back(p[2]);
}

} // namespace

void encodeAnimation(const std::uint8_t* rgba, std::size_t bytesPerRow, std::uint32_t width, std::uint32_t height,
                     bool alpha, std::vector<std::uint8_t>& out) {
    out.clear();
    out.reserve(static_cast<std::size_t>(width) * height + 16);
    out.insert(out.end(), 4, std::uint8_t{0});  // the size, written last
    out.push_back(0);                           // header: every line
    out.push_back(0);
    const std::size_t w = width;
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint8_t* row = rgba + static_cast<std::size_t>(y) * bytesPerRow;
        out.push_back(1);  // skip nothing: start at the first pixel
        std::size_t x = 0;
        while (x < w) {
            std::size_t run = 1;
            while (x + run < w && run < MAX_RUN && samePixel(row, x, x + run, alpha)) ++run;
            if (run >= 2) {
                out.push_back(static_cast<std::uint8_t>(256 - run));
                putPixel(out, row + x * 4, alpha);
                x += run;
                continue;
            }
            // Pixels as they are, up to where two equal ones start a run.
            const std::size_t start = x;
            std::size_t n = 0;
            while (x < w && n < MAX_LITERAL) {
                if (x + 1 < w && samePixel(row, x, x + 1, alpha)) break;
                ++x;
                ++n;
            }
            out.push_back(static_cast<std::uint8_t>(n));
            for (std::size_t i = start; i < start + n; ++i) putPixel(out, row + i * 4, alpha);
        }
        out.push_back(0xFF);  // -1: the line ends
    }
    out.push_back(0);  // the frame ends
    const auto size = static_cast<std::uint32_t>(out.size());
    out[0] = static_cast<std::uint8_t>(size >> 24);
    out[1] = static_cast<std::uint8_t>((size >> 16) & 0xFFu);
    out[2] = static_cast<std::uint8_t>((size >> 8) & 0xFFu);
    out[3] = static_cast<std::uint8_t>(size & 0xFFu);
}

bool decodeAnimation(const std::uint8_t* data, std::size_t size, std::uint32_t width, std::uint32_t height, int depth,
                     std::vector<std::uint8_t>& rgba) {
    if (depth != 24 && depth != 32) return false;
    const std::size_t bpp = depth == 32 ? 4 : 3;
    if (rgba.size() != static_cast<std::size_t>(width) * height * 4) return false;
    if (size < 8) return true;  // no change
    std::size_t at = 4;         // past the size
    auto left = [&](std::size_t n) { return at + n <= size; };
    const std::uint32_t header = (std::uint32_t{data[at]} << 8) | data[at + 1];
    at += 2;
    std::size_t first = 0;
    std::size_t lines = height;
    if ((header & 0x0008u) != 0) {
        if (!left(8)) return false;
        first = (std::size_t{data[at]} << 8) | data[at + 1];
        lines = (std::size_t{data[at + 4]} << 8) | data[at + 5];
        at += 8;
        if (first + lines > height) return false;
    }
    const std::size_t w = width;
    for (std::size_t line = first; line < first + lines; ++line) {
        if (!left(1)) return false;
        const std::size_t skip = data[at++];
        if (skip == 0) break;  // the frame ends early
        std::size_t x = skip - 1;
        std::uint8_t* row = rgba.data() + line * w * 4;
        for (;;) {
            if (!left(1)) return false;
            const auto code = static_cast<std::int8_t>(data[at++]);
            if (code == -1) break;
            if (code == 0) {
                if (!left(1) || data[at] == 0) return false;
                x += data[at++] - 1u;
                continue;
            }
            const bool repeat = code < 0;
            const std::size_t n = repeat ? static_cast<std::size_t>(-code) : static_cast<std::size_t>(code);
            if (x + n > w || !left(repeat ? bpp : n * bpp)) return false;
            for (std::size_t i = 0; i < n; ++i) {
                const std::uint8_t* p = data + at + (repeat ? 0 : i * bpp);
                std::uint8_t* q = row + (x + i) * 4;
                if (bpp == 4) {
                    q[0] = p[1];
                    q[1] = p[2];
                    q[2] = p[3];
                    q[3] = p[0];
                } else {
                    q[0] = p[0];
                    q[1] = p[1];
                    q[2] = p[2];
                    q[3] = 255;
                }
            }
            at += repeat ? bpp : n * bpp;
            x += n;
        }
    }
    return true;
}

} // namespace systems::leal::campello_video::quicktime
