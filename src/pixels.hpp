#pragma once

// What the backends that convert colours themselves share (Windows, Android):
// Y'CbCr <-> R'G'B' at 8 bits, and frame rates told from frame times.

#include <campello_video/video.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace systems::leal::campello_video {

/// Y'CbCr to R'G'B' (8 bits), Rec.709 limited range unless told otherwise:
/// what this library writes, and HD's default.
struct YCbCr {
    double kr = 0.2126;      ///< Rec.709; Rec.601 is 0.299
    double kb = 0.0722;      ///< Rec.709; Rec.601 is 0.114
    bool fullRange = false;  ///< 0-255 rather than 16-235 (chroma 16-240)

    void useRec601() noexcept {
        kr = 0.299;
        kb = 0.114;
    }

    [[nodiscard]] static std::uint8_t byte(double v) noexcept {
        return static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, 255L));
    }

    /// R'G'B' (0-255) of a Y'CbCr sample.
    void rgb(std::uint8_t y8, std::uint8_t cb8, std::uint8_t cr8, std::uint8_t* out) const noexcept {
        const double yy = fullRange ? y8 : (y8 - 16.0) * 255.0 / 219.0;
        const double scale = fullRange ? 1.0 : 255.0 / 224.0;
        const double pb = (cb8 - 128.0) * scale;
        const double pr = (cr8 - 128.0) * scale;
        const double r = yy + 2.0 * (1.0 - kr) * pr;
        const double b = yy + 2.0 * (1.0 - kb) * pb;
        const double g = (yy - kr * r - kb * b) / (1.0 - kr - kb);
        out[0] = byte(r);
        out[1] = byte(g);
        out[2] = byte(b);
    }
};

/// Where a 4:2:0 frame's samples go. NV12: `cr` is `cb` + 1 and `chromaStep`
/// 2; three planes: `chromaStep` 1.
struct Planes420 {
    std::uint8_t* y = nullptr;
    std::size_t yStride = 0;
    std::uint8_t* cb = nullptr;
    std::uint8_t* cr = nullptr;
    std::size_t chromaStride = 0;
    std::size_t chromaStep = 2;
};

/// An RGBA frame (even width and height, alpha dropped) as Y'CbCr 4:2:0,
/// Rec.709 limited range; chroma is the mean of each 2x2 block. In 16.16
/// fixed point, the coefficients of each row summing to what grey needs.
inline void toRec709(const std::uint8_t* rgba, std::size_t bytesPerRow, std::size_t width, std::size_t height,
                     const Planes420& out) noexcept {
    // 65536 x 219/255 x (0.2126, 0.7152, 0.0722), and 65536 x 224/255 over
    // 2 x (1 - 0.0722) for Cb, 2 x (1 - 0.2126) for Cr.
    constexpr std::int32_t YR = 11966, YG = 40254, YB = 4064;
    constexpr std::int32_t BR = -6596, BG = -22189, BB = 28785;
    constexpr std::int32_t RR = 28785, RG = -26145, RB = -2640;
    constexpr std::int32_t HALF = 1 << 15;
    for (std::size_t y = 0; y < height; ++y) {
        const std::uint8_t* from = rgba + y * bytesPerRow;
        std::uint8_t* to = out.y + y * out.yStride;
        std::size_t x = 0;
#if defined(__ARM_NEON)
        // 16 pixels at once, to the same values: a 1356x1920 frame took
        // 33 ms on a Galaxy Tab one at a time.
        for (; x + 16 <= width; x += 16) {
            const uint8x16x4_t p = vld4q_u8(from + x * 4);
            const auto four = [](uint16x4_t r, uint16x4_t g, uint16x4_t b) {
                uint32x4_t sum = vdupq_n_u32((16U << 16) + static_cast<std::uint32_t>(HALF));
                sum = vmlal_n_u16(sum, r, static_cast<std::uint16_t>(YR));
                sum = vmlal_n_u16(sum, g, static_cast<std::uint16_t>(YG));
                sum = vmlal_n_u16(sum, b, static_cast<std::uint16_t>(YB));
                return vshrn_n_u32(sum, 16);
            };
            const auto eight = [&](uint8x8_t r8, uint8x8_t g8, uint8x8_t b8) {
                const uint16x8_t r = vmovl_u8(r8), g = vmovl_u8(g8), b = vmovl_u8(b8);
                return vmovn_u16(vcombine_u16(four(vget_low_u16(r), vget_low_u16(g), vget_low_u16(b)),
                                              four(vget_high_u16(r), vget_high_u16(g), vget_high_u16(b))));
            };
            vst1q_u8(to + x, vcombine_u8(eight(vget_low_u8(p.val[0]), vget_low_u8(p.val[1]), vget_low_u8(p.val[2])),
                                         eight(vget_high_u8(p.val[0]), vget_high_u8(p.val[1]), vget_high_u8(p.val[2]))));
        }
#endif
        for (; x < width; ++x) {
            const std::uint8_t* p = from + x * 4;
            to[x] = static_cast<std::uint8_t>((YR * p[0] + YG * p[1] + YB * p[2] + (16 << 16) + HALF) >> 16);
        }
    }
    const std::size_t step = out.chromaStep;
    for (std::size_t y = 0; y < height / 2; ++y) {
        const std::uint8_t* a = rgba + 2 * y * bytesPerRow;
        const std::uint8_t* b = a + bytesPerRow;
        std::uint8_t* cb = out.cb + y * out.chromaStride;
        std::uint8_t* cr = out.cr + y * out.chromaStride;
        std::size_t x = 0;
#if defined(__ARM_NEON)
        for (; step == 2 && x + 8 <= width / 2; x += 8) {  // 8 blocks, as NV12's pairs
            const uint8x16x4_t p = vld4q_u8(a + x * 8);
            const uint8x16x4_t q = vld4q_u8(b + x * 8);
            const auto blocks = [&](int c) {
                return vreinterpretq_s16_u16(vpadalq_u8(vpaddlq_u8(p.val[c]), q.val[c]));
            };
            const int16x8_t red = blocks(0), green = blocks(1), blue = blocks(2);
            const auto eight = [&](std::int32_t kr, std::int32_t kg, std::int32_t kb) {
                const auto four = [&](int16x4_t r, int16x4_t g, int16x4_t bl) {
                    int32x4_t sum = vdupq_n_s32((128 << 18) + 4 * HALF);
                    sum = vmlal_n_s16(sum, r, static_cast<std::int16_t>(kr));
                    sum = vmlal_n_s16(sum, g, static_cast<std::int16_t>(kg));
                    sum = vmlal_n_s16(sum, bl, static_cast<std::int16_t>(kb));
                    return vmovn_s32(vshrq_n_s32(sum, 18));
                };
                return vqmovun_s16(vcombine_s16(four(vget_low_s16(red), vget_low_s16(green), vget_low_s16(blue)),
                                                four(vget_high_s16(red), vget_high_s16(green), vget_high_s16(blue))));
            };
            uint8x8x2_t pairs;
            pairs.val[0] = eight(BR, BG, BB);
            pairs.val[1] = eight(RR, RG, RB);
            vst2_u8(cb + x * 2, pairs);
        }
#endif
        for (; x < width / 2; ++x) {
            const std::uint8_t* p = a + x * 8;
            const std::uint8_t* q = b + x * 8;
            const std::int32_t red = p[0] + p[4] + q[0] + q[4];
            const std::int32_t green = p[1] + p[5] + q[1] + q[5];
            const std::int32_t blue = p[2] + p[6] + q[2] + q[6];
            cb[x * step] = static_cast<std::uint8_t>((BR * red + BG * green + BB * blue + (128 << 18) + 4 * HALF) >> 18);
            cr[x * step] = static_cast<std::uint8_t>((RR * red + RG * green + RB * blue + (128 << 18) + 4 * HALF) >> 18);
        }
    }
}

/// The frame rate a measured one stands for. MPEG-4 files store no rate, so
/// it is told from frame times, rounded ones (23.976 comes back as
/// 10000000/417083 on Windows): a rate within 0.01 fps of a whole one, or of
/// a whole one's NTSC kind (N x 1000/1001), is that rate exactly.
inline FrameRate exactRate(std::int64_t numerator, std::int64_t denominator) noexcept {
    const double fps = static_cast<double>(numerator) / static_cast<double>(denominator);
    const double whole = std::round(fps);
    if (whole >= 1.0 && std::abs(fps - whole) < 0.01) return FrameRate{static_cast<std::int32_t>(whole), 1};
    const double ntsc = std::round(fps * 1.001);
    if (ntsc >= 1.0 && std::abs(fps - ntsc * 1000.0 / 1001.0) < 0.01) {
        return FrameRate{static_cast<std::int32_t>(ntsc) * 1000, 1001};
    }
    const std::int64_t g = std::gcd(numerator, denominator);
    return FrameRate{static_cast<std::int32_t>(numerator / g), static_cast<std::int32_t>(denominator / g)};
}

} // namespace systems::leal::campello_video
