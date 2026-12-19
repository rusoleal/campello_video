#include <campello_video/campello_video.hpp>

#include <gtest/gtest.h>

using namespace systems::leal::campello_video;

namespace {

VideoSettings hd(Codec codec) {
    VideoSettings s;
    s.codec = codec;
    s.width = 1920;
    s.height = 1080;
    return s;
}

} // namespace

TEST(Settings, ACommonSetupIsValid) {
    EXPECT_EQ(validate(hd(Codec::proRes422HQ)), "");
    VideoSettings review = hd(Codec::h264);
    review.container = Container::mp4;
    EXPECT_EQ(validate(review), "");
    VideoSettings matte = hd(Codec::proRes4444);
    matte.alpha = true;
    matte.timecodeStart = 86400;
    matte.frameRate = {24000, 1001};
    EXPECT_EQ(validate(matte), "");
}

TEST(Settings, SaysWhatIsWrong) {
    VideoSettings s = hd(Codec::h264);
    s.width = 0;
    EXPECT_EQ(validate(s), "the size is empty");
    s.width = 1921;
    EXPECT_EQ(validate(s), "the size must be even (1921x1080)");
    s = hd(Codec::h264);
    s.frameRate = {0, 1};
    EXPECT_EQ(validate(s), "the frame rate must be positive");
    s = hd(Codec::h264);
    s.alpha = true;
    EXPECT_EQ(validate(s), "only ProRes 4444 and Animation keep alpha, not h264");
    s = hd(Codec::proRes422);
    s.container = Container::mp4;
    EXPECT_EQ(validate(s), "ProRes goes in a QuickTime (.mov) file");
    s = hd(Codec::h264);
    s.container = Container::mp4;
    s.timecodeStart = 0;
    EXPECT_EQ(validate(s), "a timecode track needs a QuickTime (.mov) file");
    s.container = Container::mov;
    s.timecodeStart = -1;
    EXPECT_EQ(validate(s), "the timecode can't start before zero");
    s.timecodeStart = 0;
    s.dropFrame = true;  // at hd()'s rate
    EXPECT_EQ(validate(s), "drop-frame timecode is only for 29.97 and 59.94 fps");
    s.frameRate = {30000, 1001};
    EXPECT_EQ(validate(s), "");
    s.frameRate = {60000, 1001};
    EXPECT_EQ(validate(s), "");
    s.frameRate = {2997, 100};  // not exactly 29.97
    EXPECT_EQ(validate(s), "drop-frame timecode is only for 29.97 and 59.94 fps");
    s = hd(Codec::hevc);
    s.bitRate = -5;
    EXPECT_EQ(validate(s), "the bit rate can't be negative");
}

TEST(Settings, CodecsHaveStableNames) {
    for (Codec c : {Codec::proRes422Proxy, Codec::proRes422LT, Codec::proRes422, Codec::proRes422HQ, Codec::proRes4444,
                    Codec::h264, Codec::hevc, Codec::animation}) {
        EXPECT_EQ(codecFromName(codecName(c)), c) << codecName(c);
    }
    EXPECT_EQ(codecName(Codec::proRes4444), "prores4444");
    EXPECT_EQ(codecFromName("ProRes422HQ"), Codec::proRes422HQ);
    EXPECT_EQ(codecName(Codec::animation), "animation");
    EXPECT_EQ(codecFromName("mpeg2"), std::nullopt);
}

TEST(Settings, ProRes4444AndAnimationKeepAlpha) {
    EXPECT_TRUE(hasAlpha(Codec::proRes4444));
    EXPECT_TRUE(hasAlpha(Codec::animation));
    EXPECT_FALSE(isProRes(Codec::animation));
    EXPECT_FALSE(hasAlpha(Codec::proRes422HQ));
    EXPECT_FALSE(hasAlpha(Codec::h264));
    EXPECT_TRUE(isProRes(Codec::proRes422Proxy));
    EXPECT_FALSE(isProRes(Codec::hevc));
}

TEST(Settings, AnimationIsQuickTimeEverywhere) {
    EXPECT_TRUE(canEncode(Codec::animation));
    EXPECT_TRUE(canWrite(Codec::animation, Container::mov));
    EXPECT_FALSE(canWrite(Codec::animation, Container::mp4));
    EXPECT_FALSE(canWrite(Codec::proRes422HQ, Container::mp4));
    VideoSettings s = hd(Codec::animation);
    s.alpha = true;
    EXPECT_EQ(validate(s), "");
    s.container = Container::mp4;
    EXPECT_EQ(validate(s), "Animation goes in a QuickTime (.mov) file");
}

TEST(Settings, TheExtensionNamesTheContainer) {
    EXPECT_EQ(containerFromPath("out/take.MOV"), Container::mov);
    EXPECT_EQ(containerFromPath("review.mp4"), Container::mp4);
    EXPECT_EQ(containerFromPath("review.m4v"), Container::mp4);
    EXPECT_EQ(containerFromPath("frames.png"), std::nullopt);
    EXPECT_EQ(containerFromPath("a.dir/take"), std::nullopt);
}

TEST(Settings, ProResIsOnlyOnApplePlatforms) {
#if defined(__APPLE__)
    GTEST_SKIP() << "Apple platforms: the round-trip tests cover what encodes";
#else
    EXPECT_FALSE(canEncode(Codec::proRes422HQ));
    std::string error;
    EXPECT_EQ(VideoWriter::create("x.mov", hd(Codec::proRes422HQ), error), nullptr);
#if defined(_WIN32) || defined(__ANDROID__)
    EXPECT_EQ(error, "this device can't encode prores422hq");
#else
    EXPECT_EQ(error, "this platform can't encode video yet");
#endif
    VideoSettings bad = hd(Codec::h264);
    bad.height = 3;
    EXPECT_EQ(VideoWriter::create("x.mov", bad, error), nullptr);
    EXPECT_EQ(error, "the size must be even (1920x3)") << "invalid settings come first";
#endif
}
