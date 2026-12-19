// The QuickTime Animation codec and the movie index on their own, and a file
// another encoder (ffmpeg) wrote.

#include "quicktime/animation_codec.hpp"
#include "quicktime/movie.hpp"

#include <campello_video/campello_video.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace systems::leal::campello_video;
namespace qt = systems::leal::campello_video::quicktime;

namespace {

std::vector<std::uint8_t> pixels(std::uint32_t w, std::uint32_t h, int seed) {
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(w) * h * 4);
    for (std::size_t i = 0; i < rgba.size(); ++i) {
        // Flat stretches (runs) and noise (literals) mixed.
        const std::size_t px = i / 4;
        rgba[i] = px % 7 < 4 ? static_cast<std::uint8_t>(seed * 3 + static_cast<int>(i % 4))
                             : static_cast<std::uint8_t>((i * 2654435761u + static_cast<std::size_t>(seed)) >> 24);
    }
    return rgba;
}

} // namespace

TEST(AnimationCodec, LongRunsAndLongLiteralsRoundTrip) {
    // Lines wider than the longest run (128) and literal (127).
    const std::uint32_t w = 600;
    const std::uint32_t h = 4;
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(w) * h * 4, 0);
    for (std::uint32_t x = 0; x < w; ++x) {
        std::uint8_t* p = rgba.data() + x * 4;  // line 0: noise
        p[0] = static_cast<std::uint8_t>(x * 37);
        p[1] = static_cast<std::uint8_t>(x * 11);
        p[2] = static_cast<std::uint8_t>(x);
        p[3] = static_cast<std::uint8_t>(255 - x);
    }
    for (std::size_t i = w * 4; i < rgba.size(); ++i) rgba[i] = 200;  // the rest: one colour
    std::vector<std::uint8_t> sample;
    qt::encodeAnimation(rgba.data(), w * 4, w, h, true, sample);
    std::vector<std::uint8_t> back(rgba.size(), 0);
    ASSERT_TRUE(qt::decodeAnimation(sample.data(), sample.size(), w, h, 32, back));
    EXPECT_EQ(back, rgba);
    EXPECT_LT(sample.size(), w * 4 + 3 * 40) << "flat lines take a few bytes";
}

TEST(AnimationCodec, MixedContentRoundTripsIn24And32Bits) {
    const auto rgba = pixels(97, 13, 5);
    for (const bool alpha : {true, false}) {
        std::vector<std::uint8_t> sample;
        qt::encodeAnimation(rgba.data(), 97 * 4, 97, 13, alpha, sample);
        std::vector<std::uint8_t> back(rgba.size(), 0);
        ASSERT_TRUE(qt::decodeAnimation(sample.data(), sample.size(), 97, 13, alpha ? 32 : 24, back));
        for (std::size_t i = 0; i < rgba.size(); ++i) {
            if (i % 4 == 3) {
                ASSERT_EQ(back[i], alpha ? rgba[i] : 255) << i;
            } else {
                ASSERT_EQ(back[i], rgba[i]) << i;
            }
        }
    }
}

TEST(AnimationCodec, ADeltaFrameChangesOnlyItsLines) {
    // As other encoders write them: header 0x0008, line 1 only, skipping two
    // pixels, then one pixel repeated twice.
    const std::uint8_t sample[] = {0, 0, 0, 22,  0, 8,  0, 1, 0, 0,  0, 1, 0, 0,
                                   3, 0xFE, 0xFF, 10, 20, 30,  0xFF,  0};
    std::vector<std::uint8_t> frame(5 * 3 * 4, 7);
    ASSERT_TRUE(qt::decodeAnimation(sample, sizeof sample, 5, 3, 32, frame));
    const std::size_t line1 = 5 * 4;
    EXPECT_EQ(frame[line1 + 1 * 4], 7) << "skipped";
    EXPECT_EQ(frame[line1 + 2 * 4 + 0], 10);
    EXPECT_EQ(frame[line1 + 3 * 4 + 2], 30);
    EXPECT_EQ(frame[line1 + 3 * 4 + 3], 0xFF);
    EXPECT_EQ(frame[line1 + 4 * 4], 7);
    EXPECT_EQ(frame[0], 7) << "line 0 untouched";
}

TEST(AnimationCodec, DamagedSamplesAreRefused) {
    std::vector<std::uint8_t> frame(4 * 2 * 4, 0);
    const std::uint8_t tooLong[] = {0, 0, 0, 12, 0, 0, 1, 9, 1, 2, 3, 4};  // 9 pixels on a line of 4
    EXPECT_FALSE(qt::decodeAnimation(tooLong, sizeof tooLong, 4, 2, 32, frame));
    const std::uint8_t cut[] = {0, 0, 0, 9, 0, 0, 1, 2, 1};  // ends inside a pixel
    EXPECT_FALSE(qt::decodeAnimation(cut, sizeof cut, 4, 2, 32, frame));
}

TEST(QuickTimeMovie, TheIndexReadsBack) {
    const auto dir = std::filesystem::temp_directory_path() / "campello_video_qt_index";
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "index.mov").string();
    VideoSettings s;
    s.codec = Codec::animation;
    s.width = 32;
    s.height = 16;
    s.frameRate = {24000, 1001};
    s.timecodeStart = 86400;
    std::string error;
    auto writer = VideoWriter::create(path, s, error);
    ASSERT_NE(writer, nullptr) << error;
    const auto rgba = pixels(32, 16, 1);
    for (int i = 0; i < 3; ++i) ASSERT_TRUE(writer->addFrame(rgba.data()));
    ASSERT_TRUE(writer->finish());
    qt::Movie m;
    ASSERT_TRUE(qt::readMovie(path, m, error)) << error;
    EXPECT_EQ(m.fourCC, "rle ");
    EXPECT_EQ(m.depth, 24);
    EXPECT_EQ(m.timescale, 24000u);
    EXPECT_EQ(m.sampleDuration, 1001u);
    ASSERT_EQ(m.sizes.size(), 3u);
    EXPECT_EQ(m.offsets[0], 36u) << "right after ftyp, wide and the mdat header";
    EXPECT_EQ(m.offsets[1], m.offsets[0] + m.sizes[0]);
    ASSERT_TRUE(m.timecode.has_value());
    EXPECT_EQ(m.timecode->startFrame, 86400u);
    EXPECT_EQ(m.timecode->framesPerSecond, 24);
    std::filesystem::remove_all(dir);
}

TEST(QuickTimeMovie, ReadsAnimationFfmpegWrote) {
    // Another encoder's file, with delta frames (key frames every 4), decoded
    // as ffmpeg decodes it (tests/data/ffmpeg_animation.rgba). The other way,
    // ffmpeg reads this library's files (checked by hand: pixels, rate,
    // timecode). macOS has no Animation decoder (AVFoundation: "the decoder
    // required for this media cannot be found"), so it can't be the check.
    const std::string dir = CAMPELLO_VIDEO_TEST_DATA;
    if (!std::filesystem::exists(dir + "/ffmpeg_animation.mov")) GTEST_SKIP() << "no test data here (a device)";
    std::string error;
    auto reader = VideoReader::open(dir + "/ffmpeg_animation.mov", error);
    ASSERT_NE(reader, nullptr) << error;
    EXPECT_EQ(reader->info().codec, Codec::animation);
    EXPECT_EQ(reader->info().width, 64u);
    EXPECT_EQ(reader->info().height, 36u);
    EXPECT_EQ(reader->info().frames, 6);
    EXPECT_EQ(reader->info().frameRate, (FrameRate{25, 1}));
    EXPECT_TRUE(reader->info().alpha);
    EXPECT_EQ(reader->info().timecodeStart, 10 * 3600 * 25);
    std::ifstream raw(dir + "/ffmpeg_animation.rgba", std::ios::binary);
    std::vector<std::uint8_t> expected(64 * 36 * 4);
    std::vector<std::uint8_t> rgba;
    for (int n = 0; n < 6; ++n) {
        ASSERT_TRUE(raw.read(reinterpret_cast<char*>(expected.data()), static_cast<std::streamsize>(expected.size())));
        ASSERT_TRUE(reader->readFrame(rgba)) << reader->error();
        EXPECT_EQ(rgba, expected) << "frame " << n;
    }
    EXPECT_FALSE(reader->readFrame(rgba));
}
