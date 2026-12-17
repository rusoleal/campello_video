// The colour conversion Windows and Android share: near the exact maths for
// every kind of colour, and the same however wide the frame is (the widths
// that fill a vector, and what's left over).

#include "../src/pixels.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <vector>

using namespace systems::leal::campello_video;

namespace {

/// Colours all over the cube, its corners among them.
std::vector<std::uint8_t> colours(std::size_t width, std::size_t height) {
    std::vector<std::uint8_t> rgba(width * height * 4);
    std::uint32_t state = 12345;
    for (std::size_t i = 0; i < rgba.size(); ++i) {
        state = state * 1664525U + 1013904223U;
        const auto v = static_cast<std::uint8_t>(state >> 24);
        rgba[i] = i % 3 == 0 ? v : (v & 1) != 0 ? std::uint8_t{255} : std::uint8_t{0};
    }
    return rgba;
}

} // namespace

TEST(Pixels, Rec709IsTheExactMathsRounded) {
    for (const std::size_t width : {2U, 14U, 16U, 18U, 34U, 64U, 1356U}) {
        constexpr std::size_t H = 8;
        const auto rgba = colours(width, H);
        std::vector<std::uint8_t> y(width * H), pairs(width * H / 2), cb(width * H / 4), cr(width * H / 4);
        toRec709(rgba.data(), width * 4, width, H, {y.data(), width, pairs.data(), pairs.data() + 1, width, 2});
        std::vector<std::uint8_t> y2(width * H);
        toRec709(rgba.data(), width * 4, width, H, {y2.data(), width, cb.data(), cr.data(), width / 2, 1});
        EXPECT_EQ(y, y2);
        const auto luma = [&](std::size_t px, std::size_t py) {
            const std::uint8_t* p = rgba.data() + (py * width + px) * 4;
            return 0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2];
        };
        for (std::size_t py = 0; py < H; ++py) {
            for (std::size_t px = 0; px < width; ++px) {
                ASSERT_NEAR(y[py * width + px], 16.0 + luma(px, py) * 219.0 / 255.0, 0.51) << px << "," << py << " of " << width;
            }
        }
        for (std::size_t py = 0; py < H / 2; ++py) {
            for (std::size_t px = 0; px < width / 2; ++px) {
                double blue = 0.0, red = 0.0;
                for (std::size_t k = 0; k < 4; ++k) {
                    const std::size_t qx = px * 2 + k % 2, qy = py * 2 + k / 2;
                    const std::uint8_t* p = rgba.data() + (qy * width + qx) * 4;
                    blue += (p[2] - luma(qx, qy)) / 4.0;
                    red += (p[0] - luma(qx, qy)) / 4.0;
                }
                const std::size_t i = py * width + px * 2;
                ASSERT_NEAR(pairs[i], 128.0 + blue / (2.0 * 0.9278) * 224.0 / 255.0, 0.51) << px << "," << py << " of " << width;
                ASSERT_NEAR(pairs[i + 1], 128.0 + red / (2.0 * 0.7874) * 224.0 / 255.0, 0.51) << px << "," << py << " of " << width;
                ASSERT_EQ(pairs[i], cb[py * width / 2 + px]);
                ASSERT_EQ(pairs[i + 1], cr[py * width / 2 + px]);
            }
        }
    }
}

TEST(Pixels, ARateFromRoundedTimesIsTheExactOne) {
    EXPECT_EQ(exactRate(10000000, 417083), (FrameRate{24000, 1001}));
    EXPECT_EQ(exactRate(11 * 1'000'000, 458792), (FrameRate{24000, 1001}));
    EXPECT_EQ(exactRate(4 * 1'000'000, 133333), (FrameRate{30, 1}));
    EXPECT_EQ(exactRate(1'000'000, 33367), (FrameRate{30000, 1001}));
    EXPECT_EQ(exactRate(25, 2), (FrameRate{25, 2}));
}
