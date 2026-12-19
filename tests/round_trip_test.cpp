// Encodes clips for real and reads them back. Each codec this platform can't
// encode is skipped (ProRes, off Apple platforms).

#include <campello_video/campello_video.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#define CAMPELLO_VIDEO_PID _getpid()
#else
#include <unistd.h>
#define CAMPELLO_VIDEO_PID ::getpid()
#endif

using namespace systems::leal::campello_video;
namespace fs = std::filesystem;

namespace {

constexpr std::uint32_t W = 320;
constexpr std::uint32_t H = 180;

/// Frame `n`: a soft gradient with a bright square moving across it, alpha
/// fading from opaque on the left to clear on the right.
std::vector<std::uint8_t> frameImage(int n, std::uint32_t w = W, std::uint32_t h = H) {
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(w) * h * 4);
    const auto sx = static_cast<std::uint32_t>(20 + n * 8);
    for (std::uint32_t y = 0; y < h; ++y) {
        for (std::uint32_t x = 0; x < w; ++x) {
            std::uint8_t* p = rgba.data() + (static_cast<std::size_t>(y) * w + x) * 4;
            const bool square = x >= sx && x < sx + 40 && y >= 60 && y < 100;
            p[0] = square ? 230 : static_cast<std::uint8_t>(40 + x * 120 / w);
            p[1] = square ? 200 : static_cast<std::uint8_t>(60 + y * 100 / h);
            p[2] = square ? 60 : 120;
            p[3] = static_cast<std::uint8_t>(255 - x * 255 / (w - 1));
        }
    }
    return rgba;
}

/// Root-mean-square difference of channel `c` (0-2: colour together; 3: alpha),
/// only where `where(alpha)` holds.
template <typename Where>
double rmse(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b, bool alpha, Where where) {
    double sum = 0.0;
    std::size_t count = 0;
    for (std::size_t i = 0; i + 3 < a.size() && i + 3 < b.size(); i += 4) {
        if (!where(a[i + 3])) continue;
        if (alpha) {
            const double d = static_cast<double>(a[i + 3]) - b[i + 3];
            sum += d * d;
            ++count;
        } else {
            for (std::size_t c = 0; c < 3; ++c) {
                const double d = static_cast<double>(a[i + c]) - b[i + c];
                sum += d * d;
                ++count;
            }
        }
    }
    return count > 0 ? std::sqrt(sum / static_cast<double>(count)) : 0.0;
}

class RoundTrip : public ::testing::Test {
protected:
    void TearDown() override { fs::remove_all(dir()); }

    static fs::path dir() {
        const fs::path d = fs::temp_directory_path() / ("campello_video_" + std::to_string(CAMPELLO_VIDEO_PID));
        fs::create_directories(d);
        return d;
    }

    /// Writes `frames` frames of frameImage() with `settings`.
    static std::string write(const VideoSettings& settings, int frames, const std::string& name) {
        const std::string path = (dir() / name).string();
        std::string error;
        auto writer = VideoWriter::create(path, settings, error);
        EXPECT_NE(writer, nullptr) << error;
        if (!writer) return {};
        for (int n = 0; n < frames; ++n) {
            const auto image = frameImage(n % 30, settings.width, settings.height);
            EXPECT_TRUE(writer->addFrame(image.data())) << writer->error();
        }
        EXPECT_EQ(writer->frames(), frames);
        EXPECT_TRUE(writer->finish()) << writer->error();
        return path;
    }
};

class EveryCodec : public RoundTrip, public ::testing::WithParamInterface<Codec> {};

} // namespace

TEST_P(EveryCodec, WritesFramesThatReadBackAlike) {
    const Codec codec = GetParam();
    if (!canEncode(codec)) GTEST_SKIP() << "this device can't encode " << codecName(codec);
    VideoSettings s;
    s.codec = codec;
    s.width = W;
    s.height = H;
    s.frameRate = {24000, 1001};
    s.alpha = hasAlpha(codec);
    if (!isProRes(codec)) s.bitRate = 8'000'000;  // plenty: the comparison is about colour, not rate control
    // QuickTime where the platform writes it (ProRes and Animation need it),
    // else MPEG-4.
    if (!canWrite(codec, Container::mov)) s.container = Container::mp4;
    const std::string path =
        write(s, 12, std::string(codecName(codec)) + (s.container == Container::mov ? ".mov" : ".mp4"));

    std::string error;
    auto reader = VideoReader::open(path, error);
    ASSERT_NE(reader, nullptr) << error;
    const VideoInfo& info = reader->info();
    EXPECT_EQ(info.width, W);
    EXPECT_EQ(info.height, H);
    EXPECT_EQ(info.frameRate, (FrameRate{24000, 1001}));
    EXPECT_EQ(info.frames, 12);
    EXPECT_EQ(info.codec, codec) << info.fourCC;
    EXPECT_EQ(info.alpha, hasAlpha(codec));
    EXPECT_EQ(info.timecodeStart, std::nullopt);

    // Lossy, but close: ProRes nearly exact, the review codecs a little off;
    // Animation exact.
    const double tolerance = codec == Codec::animation ? 0.001 : isProRes(codec) ? 3.0 : 6.0;
    std::vector<std::uint8_t> rgba;
    int read = 0;
    while (reader->readFrame(rgba)) {
        const auto expected = frameImage(read);
        ASSERT_EQ(rgba.size(), expected.size());
        // Colour where it's visible (without alpha, everywhere).
        const double colour = rmse(expected, rgba, false, [&](std::uint8_t a) { return !s.alpha || a > 64; });
        EXPECT_LT(colour, tolerance) << "frame " << read;
        if (s.alpha) {
            EXPECT_LT(rmse(expected, rgba, true, [](std::uint8_t) { return true; }), 2.0) << "frame " << read;
        } else {
            EXPECT_EQ(rgba[3], 255) << "no alpha: opaque";
        }
        ++read;
    }
    EXPECT_EQ(reader->error(), "");
    EXPECT_EQ(read, 12);
}

INSTANTIATE_TEST_SUITE_P(Codecs, EveryCodec,
                         ::testing::Values(Codec::proRes422Proxy, Codec::proRes422LT, Codec::proRes422,
                                           Codec::proRes422HQ, Codec::proRes4444, Codec::h264, Codec::hevc,
                                           Codec::animation),
                         [](const auto& param) { return std::string(codecName(param.param)); });

TEST_F(RoundTrip, AStraightAlphaEdgeKeepsItsColour) {
    if (!canEncode(Codec::proRes4444)) GTEST_SKIP() << "no ProRes 4444 encoder";
    // Half-transparent pure red: premultiplying anywhere would darken it.
    VideoSettings s;
    s.codec = Codec::proRes4444;
    s.width = 64;
    s.height = 64;
    s.alpha = true;
    const std::string path = (dir() / "half.mov").string();
    std::string error;
    auto writer = VideoWriter::create(path, s, error);
    ASSERT_NE(writer, nullptr) << error;
    std::vector<std::uint8_t> red(64 * 64 * 4);
    for (std::size_t i = 0; i < red.size(); i += 4) {
        red[i] = 255;
        red[i + 3] = 128;
    }
    ASSERT_TRUE(writer->addFrame(red.data()));
    ASSERT_TRUE(writer->finish());
    auto reader = VideoReader::open(path, error);
    ASSERT_NE(reader, nullptr) << error;
    std::vector<std::uint8_t> back;
    ASSERT_TRUE(reader->readFrame(back));
    const std::size_t mid = (32 * 64 + 32) * 4;
    EXPECT_NEAR(back[mid + 0], 255, 4);
    EXPECT_NEAR(back[mid + 1], 0, 4);
    EXPECT_NEAR(back[mid + 2], 0, 4);
    EXPECT_NEAR(back[mid + 3], 128, 2);
}

TEST_F(RoundTrip, TheTimecodeTrackGivesTheStart) {
    if (!canEncode(Codec::proRes422)) GTEST_SKIP() << "no ProRes encoder";
    VideoSettings s;
    s.codec = Codec::proRes422;
    s.width = 64;
    s.height = 36;
    s.frameRate = {25, 1};
    s.timecodeStart = 10 * 3600 * 25;  // 10:00:00:00
    // Long enough that a writer waiting to interleave the timecode would stall.
    const std::string path = write(s, 240, "timecode.mov");
    std::string error;
    auto reader = VideoReader::open(path, error);
    ASSERT_NE(reader, nullptr) << error;
    EXPECT_EQ(reader->info().timecodeStart, 10 * 3600 * 25);
    EXPECT_FALSE(reader->info().dropFrame);
    EXPECT_EQ(reader->info().frames, 240);
    EXPECT_EQ(reader->info().frameRate, (FrameRate{25, 1}));
}

TEST_F(RoundTrip, ADropFrameTimecodeTrackReadsBackAsOne) {
    if (!canEncode(Codec::proRes422)) GTEST_SKIP() << "no ProRes encoder";
    VideoSettings s;
    s.codec = Codec::proRes422;
    s.width = 64;
    s.height = 36;
    s.frameRate = {30000, 1001};
    s.timecodeStart = 107892;  // 01:00:00;00 in drop-frame
    s.dropFrame = true;
    const std::string path = write(s, 30, "drop_frame.mov");
    std::string error;
    auto reader = VideoReader::open(path, error);
    ASSERT_NE(reader, nullptr) << error;
    EXPECT_EQ(reader->info().timecodeStart, 107892);
    EXPECT_TRUE(reader->info().dropFrame);
}

TEST_F(RoundTrip, H264GoesInAnMp4) {
    if (!canEncode(Codec::h264)) GTEST_SKIP() << "no H.264 encoder";
    VideoSettings s;
    s.codec = Codec::h264;
    s.container = Container::mp4;
    s.width = W;
    s.height = H;
    s.frameRate = {30, 1};
    const std::string path = write(s, 30, "review.mp4");
    std::string error;
    auto reader = VideoReader::open(path, error);
    ASSERT_NE(reader, nullptr) << error;
    EXPECT_EQ(reader->info().codec, Codec::h264);
    EXPECT_EQ(reader->info().frames, 30);
}

TEST_F(RoundTrip, AnHdFrameKeepsItsColour) {
    // Encoders pick Rec.601 or Rec.709 by size when nothing says which: at HD
    // sizes too, the colours come back as written.
    if (!canEncode(Codec::h264)) GTEST_SKIP() << "no H.264 encoder";
    VideoSettings s;
    s.codec = Codec::h264;
    s.container = Container::mp4;
    s.width = 1920;
    s.height = 1080;
    s.bitRate = 40'000'000;
    const std::string path = write(s, 2, "hd.mp4");
    std::string error;
    auto reader = VideoReader::open(path, error);
    ASSERT_NE(reader, nullptr) << error;
    EXPECT_EQ(reader->info().width, 1920u);
    EXPECT_EQ(reader->info().height, 1080u);
    std::vector<std::uint8_t> rgba;
    ASSERT_TRUE(reader->readFrame(rgba));
    const auto expected = frameImage(0, 1920, 1080);
    EXPECT_LT(rmse(expected, rgba, false, [](std::uint8_t) { return true; }), 2.0);
    // Inside the bright square: one matrix for encoding and another for
    // decoding moved it by 19 levels (230 200 60 came back 249 214 55).
    const std::size_t square = (80 * 1920 + 40) * 4;
    EXPECT_NEAR(rgba[square + 0], 230, 4);
    EXPECT_NEAR(rgba[square + 1], 200, 4);
    EXPECT_NEAR(rgba[square + 2], 60, 4);
}

TEST_F(RoundTrip, ATallFrameOfAnOddSizeKeepsItsPlaces) {
    // 1356 isn't a multiple of 8: encoders pad its rows, and a wrong stride
    // would shear the picture or shift its colours.
    if (!canEncode(Codec::h264)) GTEST_SKIP() << "no H.264 encoder";
    VideoSettings s;
    s.codec = Codec::h264;
    s.container = Container::mp4;
    s.width = 1356;
    s.height = 1920;
    s.frameRate = {30, 1};
    s.bitRate = 40'000'000;
    const std::string path = write(s, 5, "tall.mp4");
    std::string error;
    auto reader = VideoReader::open(path, error);
    ASSERT_NE(reader, nullptr) << error;
    EXPECT_EQ(reader->info().width, 1356u);
    EXPECT_EQ(reader->info().height, 1920u);
    EXPECT_EQ(reader->info().frames, 5);
    EXPECT_EQ(reader->info().frameRate, (FrameRate{30, 1}));
    std::vector<std::uint8_t> rgba;
    int read = 0;
    for (; reader->readFrame(rgba); ++read) {
        EXPECT_LT(rmse(frameImage(read, 1356, 1920), rgba, false, [](std::uint8_t) { return true; }), 2.0) << "frame " << read;
    }
    EXPECT_EQ(read, 5) << reader->error();
}

TEST_F(RoundTrip, RowsCanBePadded) {
    // ProRes where there is some, else H.264 in an MPEG-4 file.
    VideoSettings s;
    s.codec = canEncode(Codec::proRes422HQ) ? Codec::proRes422HQ : Codec::h264;
    if (!canEncode(s.codec)) GTEST_SKIP() << "no encoder";
    if (!canWrite(Container::mov)) s.container = Container::mp4;
    s.width = W;
    s.height = H;
    const auto tight = frameImage(3);
    const std::size_t stride = W * 4 + 64;
    std::vector<std::uint8_t> padded(stride * H, 7);
    for (std::uint32_t y = 0; y < H; ++y) {
        std::copy_n(tight.data() + y * W * 4, W * 4, padded.data() + y * stride);
    }
    const std::string path = (dir() / (s.container == Container::mov ? "padded.mov" : "padded.mp4")).string();
    std::string error;
    auto writer = VideoWriter::create(path, s, error);
    ASSERT_NE(writer, nullptr) << error;
    ASSERT_TRUE(writer->addFrame(padded.data(), stride));
    EXPECT_FALSE(writer->addFrame(padded.data(), W)) << "rows shorter than the frame";
    EXPECT_EQ(writer->error(), "rows are shorter than the frame's width");
    writer->finish();
}

TEST_F(RoundTrip, QuickTimeIsRefusedWhereItCantBeWritten) {
    if (canWrite(Container::mov) || !canEncode(Codec::h264)) GTEST_SKIP() << "QuickTime is written here, or nothing is";
    VideoSettings s;
    s.codec = Codec::h264;
    s.width = 64;
    s.height = 64;
    std::string error;
    EXPECT_EQ(VideoWriter::create((dir() / "review.mov").string(), s, error), nullptr);
#if defined(__ANDROID__)
    EXPECT_EQ(error, "QuickTime (.mov) files can't be written on Android: use MPEG-4 (.mp4)");
#else
    EXPECT_EQ(error, "QuickTime (.mov) files can't be written on Windows: use MPEG-4 (.mp4)");
#endif
}

TEST_F(RoundTrip, SaysWhyItCantWriteOrRead) {
    std::string error;
    VideoSettings s;
    s.codec = Codec::proRes422HQ;
    s.width = 64;
    s.height = 64;
    s.container = Container::mp4;
    EXPECT_EQ(VideoWriter::create((dir() / "x.mp4").string(), s, error), nullptr);
    EXPECT_EQ(error, "ProRes goes in a QuickTime (.mov) file");

    EXPECT_EQ(VideoReader::open((dir() / "missing.mov").string(), error), nullptr);
    EXPECT_FALSE(error.empty());

    if (!canEncode(Codec::proRes422HQ)) return;
    s.container = Container::mov;
    auto writer = VideoWriter::create((dir() / "done.mov").string(), s, error);
    ASSERT_NE(writer, nullptr) << error;
    ASSERT_TRUE(writer->finish());
    std::vector<std::uint8_t> black(64 * 64 * 4);
    EXPECT_FALSE(writer->addFrame(black.data()));
    EXPECT_EQ(writer->error(), "the file is already finished");
    EXPECT_FALSE(writer->finish()) << "only once";
}

// --- QuickTime Animation: this library's own, on every platform ---------------

TEST_F(RoundTrip, AnimationIsLossless) {
    for (const bool alpha : {true, false}) {
        VideoSettings s;
        s.codec = Codec::animation;
        s.width = W;
        s.height = H;
        s.frameRate = {24, 1};
        s.alpha = alpha;
        const std::string path = write(s, 6, alpha ? "animation_alpha.mov" : "animation.mov");
        std::string error;
        auto reader = VideoReader::open(path, error);
        ASSERT_NE(reader, nullptr) << error;
        EXPECT_EQ(reader->info().codec, Codec::animation);
        EXPECT_EQ(reader->info().fourCC, "rle ");
        EXPECT_EQ(reader->info().alpha, alpha);
        EXPECT_EQ(reader->info().frames, 6);
        EXPECT_EQ(reader->info().frameRate, (FrameRate{24, 1}));
        std::vector<std::uint8_t> rgba;
        for (int n = 0; n < 6; ++n) {
            ASSERT_TRUE(reader->readFrame(rgba)) << reader->error();
            auto expected = frameImage(n);
            if (!alpha) {
                for (std::size_t i = 3; i < expected.size(); i += 4) expected[i] = 255;
            }
            EXPECT_EQ(rgba, expected) << "frame " << n << (alpha ? " with alpha" : "");
        }
        EXPECT_FALSE(reader->readFrame(rgba));
        EXPECT_EQ(reader->error(), "");
    }
}

TEST_F(RoundTrip, AnimationCarriesATimecodeTrack) {
    VideoSettings s;
    s.codec = Codec::animation;
    s.width = 64;
    s.height = 36;
    s.frameRate = {25, 1};
    s.timecodeStart = 10 * 3600 * 25;  // 10:00:00:00
    const std::string path = write(s, 50, "animation_timecode.mov");
    std::string error;
    auto reader = VideoReader::open(path, error);
    ASSERT_NE(reader, nullptr) << error;
    EXPECT_EQ(reader->info().timecodeStart, 10 * 3600 * 25);
    EXPECT_FALSE(reader->info().dropFrame);
    EXPECT_EQ(reader->info().frames, 50);
}

TEST_F(RoundTrip, AnimationCarriesADropFrameTimecode) {
    VideoSettings s;
    s.codec = Codec::animation;
    s.width = 64;
    s.height = 36;
    s.frameRate = {30000, 1001};
    s.timecodeStart = 107892;  // 01:00:00;00 in drop-frame
    s.dropFrame = true;
    const std::string path = write(s, 30, "animation_drop_frame.mov");
    std::string error;
    auto reader = VideoReader::open(path, error);
    ASSERT_NE(reader, nullptr) << error;
    EXPECT_EQ(reader->info().timecodeStart, 107892);
    EXPECT_TRUE(reader->info().dropFrame);
    EXPECT_EQ(reader->info().frameRate, (FrameRate{30000, 1001}));
}

TEST_F(RoundTrip, AnimationTakesPaddedRows) {
    VideoSettings s;
    s.codec = Codec::animation;
    s.width = 64;
    s.height = 36;
    s.alpha = true;
    const std::size_t stride = 64 * 4 + 32;
    const auto tight = frameImage(3, 64, 36);
    std::vector<std::uint8_t> padded(stride * 36, 0xAB);
    for (std::size_t y = 0; y < 36; ++y) {
        std::copy_n(tight.data() + y * 64 * 4, 64 * 4, padded.data() + y * stride);
    }
    const std::string path = (dir() / "animation_padded.mov").string();
    std::string error;
    auto writer = VideoWriter::create(path, s, error);
    ASSERT_NE(writer, nullptr) << error;
    ASSERT_TRUE(writer->addFrame(padded.data(), stride));
    ASSERT_TRUE(writer->finish());
    auto reader = VideoReader::open(path, error);
    ASSERT_NE(reader, nullptr) << error;
    std::vector<std::uint8_t> rgba;
    ASSERT_TRUE(reader->readFrame(rgba));
    EXPECT_EQ(rgba, tight);
}

TEST_F(RoundTrip, AnimationWontGoInAnMp4) {
    VideoSettings s;
    s.codec = Codec::animation;
    s.container = Container::mp4;
    s.width = 64;
    s.height = 36;
    std::string error;
    EXPECT_EQ(VideoWriter::create((dir() / "x.mp4").string(), s, error), nullptr);
    EXPECT_EQ(error, "Animation goes in a QuickTime (.mov) file");
}
