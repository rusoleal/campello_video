// Android: MediaCodec's H.264 and HEVC encoders (hardware where there is one)
// and MediaMuxer, through the NDK. MPEG-4 files only: MediaMuxer has no
// QuickTime writer.

#include <campello_video/video_writer.hpp>
#include "../native.hpp"

#include "media_codec.hpp"

#include <fcntl.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <limits>

namespace systems::leal::campello_video {

namespace {

/// Frame `n`'s time in microseconds, rounded.
std::int64_t frameTime(std::int64_t n, FrameRate rate) noexcept {
    const std::int64_t num = rate.numerator;
    return (n * 1'000'000 * rate.denominator + num / 2) / num;
}

/// How the encoder wants its frames in memory.
struct Layout {
    bool planar = false;  ///< three planes rather than NV12
    std::size_t stride = 0;
    std::size_t rows = 0;  ///< the luma plane's, padding included
};

class McVideoWriter final : public VideoWriter {
public:
    McVideoWriter(mc::File file, mc::MuxerPtr muxer, mc::CodecPtr codec, Layout layout, const VideoSettings& settings)
        : file_(std::move(file)), muxer_(std::move(muxer)), codec_(std::move(codec)), layout_(layout), settings_(settings) {}

    ~McVideoWriter() override {
        if (!finished_) finish();
    }

    bool addFrame(const std::uint8_t* rgba, std::size_t bytesPerRow) override {
        if (finished_) return fail("the file is already finished");
        if (!error_.empty()) return false;
        if (rgba == nullptr) return fail("no pixels");
        const std::size_t width = settings_.width;
        const std::size_t height = settings_.height;
        if (bytesPerRow == 0) bytesPerRow = width * 4;
        if (bytesPerRow < width * 4) return fail("rows are shorter than the frame's width");

        const ssize_t index = input();
        if (index < 0) return false;
        std::size_t capacity = 0;
        std::uint8_t* data = AMediaCodec_getInputBuffer(codec_.get(), static_cast<std::size_t>(index), &capacity);
        const std::size_t luma = layout_.stride * layout_.rows;
        const std::size_t chromaStride = layout_.planar ? layout_.stride / 2 : layout_.stride;
        const std::size_t chroma = chromaStride * (layout_.rows / 2);  // a plane, or the pairs
        // The last row may stop at the picture's width.
        const std::size_t size = std::min(capacity, luma + chroma * (layout_.planar ? 2 : 1));
        const std::size_t needed = luma + (layout_.planar ? chroma : 0) + chromaStride * (height / 2 - 1) +
                                   (layout_.planar ? width / 2 : width);
        if (data == nullptr || capacity < needed) return fail("the encoder's memory is too small for the frame");
        Planes420 planes{data, layout_.stride, data + luma, data + luma + 1, chromaStride, 2};
        if (layout_.planar) {
            planes.cr = planes.cb + chroma;
            planes.chromaStep = 1;
        }
        toRec709(rgba, bytesPerRow, width, height, planes);
        const media_status_t status =
            AMediaCodec_queueInputBuffer(codec_.get(), static_cast<std::size_t>(index), 0, size,
                                         static_cast<std::uint64_t>(frameTime(frames_, settings_.frameRate)), 0);
        if (status != AMEDIA_OK) return fail(mc::describe(status, "the encoder refused the frame"));
        ++frames_;
        return drain(0) != Drained::failed;
    }

    bool finish() override {
        if (finished_) return false;
        finished_ = true;
        if (error_.empty()) writeRest();
        AMediaCodec_stop(codec_.get());
        if (started_) {
            const media_status_t status = AMediaMuxer_stop(muxer_.get());
            if (status != AMEDIA_OK) fail(mc::describe(status, "the file couldn't be finished"));
        }
        codec_.reset();  // the encoder is a shared, scarce thing: not kept until the destructor
        muxer_.reset();
        return error_.empty();
    }

    std::int64_t frames() const noexcept override { return frames_; }
    const std::string& error() const noexcept override { return error_; }
    const VideoSettings& settings() const noexcept override { return settings_; }

private:
    enum class Drained { nothing, some, ended, failed };

    bool fail(std::string message) {
        if (error_.empty()) error_ = std::move(message);
        return false;
    }

    /// A buffer for the next frame, waiting for the encoder; -1: error_.
    ssize_t input() {
        for (int wait = 0; wait < mc::WAITS;) {
            const ssize_t index = AMediaCodec_dequeueInputBuffer(codec_.get(), mc::WAIT_US);
            if (index >= 0) return index;
            if (index != AMEDIACODEC_INFO_TRY_AGAIN_LATER) {
                fail(mc::describe(index, "the encoder stopped"));
                return -1;
            }
            const Drained drained = drain(0);  // it may be waiting for us
            if (drained == Drained::failed) return -1;
            wait = drained == Drained::some ? 0 : wait + 1;
        }
        fail("the encoder stopped taking frames");
        return -1;
    }

    /// Writes what the encoder has ready to the file, waiting `us` for the
    /// first of it.
    Drained drain(std::int64_t us) {
        Drained result = Drained::nothing;
        for (;;) {
            AMediaCodecBufferInfo info{};
            const ssize_t index = AMediaCodec_dequeueOutputBuffer(codec_.get(), &info, us);
            us = 0;
            if (index == AMEDIACODEC_INFO_TRY_AGAIN_LATER) return result;
            if (index == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) continue;
            result = Drained::some;
            if (index == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
                if (!start()) return Drained::failed;
                continue;
            }
            if (index < 0) {
                fail(mc::describe(index, "the encoder stopped"));
                return Drained::failed;
            }
            const bool ended = (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) != 0;
            bool ok = true;
            // The codec's configuration is in the format start() gave the file.
            if (info.size > 0 && (info.flags & AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG) == 0) ok = writeSample(index, info);
            AMediaCodec_releaseOutputBuffer(codec_.get(), static_cast<std::size_t>(index), false);
            if (!ok) return Drained::failed;
            if (ended) return Drained::ended;
        }
    }

    /// The encoder has said what it makes: the file's track.
    bool start() {
        if (started_) return true;  // only once
        const mc::FormatPtr format(AMediaCodec_getOutputFormat(codec_.get()));
        const ssize_t track = format ? AMediaMuxer_addTrack(muxer_.get(), format.get()) : -1;
        if (track < 0) return fail(mc::describe(track, "the file can't hold the encoder's video"));
        track_ = static_cast<std::size_t>(track);
        const media_status_t status = AMediaMuxer_start(muxer_.get());
        if (status != AMEDIA_OK) return fail(mc::describe(status, "the file couldn't be started"));
        started_ = true;
        return true;
    }

    bool writeSample(ssize_t index, AMediaCodecBufferInfo info) {
        if (!started_) return fail("the encoder gave a frame before its format");
        std::size_t capacity = 0;
        const std::uint8_t* data = AMediaCodec_getOutputBuffer(codec_.get(), static_cast<std::size_t>(index), &capacity);
        if (data == nullptr) return fail("an encoded frame couldn't be read");
        info.flags &= ~static_cast<std::uint32_t>(AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);  // ours follows
        const media_status_t status = AMediaMuxer_writeSampleData(muxer_.get(), track_, data, &info);
        if (status != AMEDIA_OK) return fail(mc::describe(status, "the file couldn't be written"));
        return true;
    }

    /// The frames still in the encoder, then the end.
    bool writeRest() {
        if (frames_ == 0) return fail("no frames were added");
        const ssize_t index = input();
        if (index < 0) return false;
        const std::int64_t end = frameTime(frames_, settings_.frameRate);
        media_status_t status = AMediaCodec_queueInputBuffer(codec_.get(), static_cast<std::size_t>(index), 0, 0,
                                                             static_cast<std::uint64_t>(end),
                                                             AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
        if (status != AMEDIA_OK) return fail(mc::describe(status, "the encoder couldn't be finished"));
        Drained drained = Drained::nothing;
        for (int wait = 0; wait < mc::WAITS && drained != Drained::ended;) {
            drained = drain(mc::WAIT_US);
            if (drained == Drained::failed) return false;
            wait = drained == Drained::some ? 0 : wait + 1;
        }
        if (drained != Drained::ended) return fail("the encoder didn't finish");
        if (!started_) return fail("the encoder made nothing");
        // An empty sample at the end: how long the last frame lasts.
        AMediaCodecBufferInfo info{0, 0, end, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM};
        const std::uint8_t none = 0;
        status = AMediaMuxer_writeSampleData(muxer_.get(), track_, &none, &info);
        if (status != AMEDIA_OK) return fail(mc::describe(status, "the file's end couldn't be written"));
        return true;
    }

    // In this order: the encoder goes first, the file last.
    mc::File file_;
    mc::MuxerPtr muxer_;
    mc::CodecPtr codec_;
    Layout layout_;
    VideoSettings settings_;
    std::size_t track_ = 0;
    std::int64_t frames_ = 0;
    std::string error_;
    bool started_ = false;
    bool finished_ = false;
};

/// `codec` set up for `settings` and started, if it takes them, and how it
/// wants its frames.
bool startEncoder(AMediaCodec* codec, const VideoSettings& s, std::int32_t colourFormat, bool highProfile, Layout& layout) {
    const double fps = s.frameRate.fps();
    const double bits =
        s.bitRate > 0 ? static_cast<double>(s.bitRate) : static_cast<double>(s.width) * s.height * fps * 0.2;
    const mc::FormatPtr format(AMediaFormat_new());
    AMediaFormat* f = format.get();
    AMediaFormat_setString(f, AMEDIAFORMAT_KEY_MIME, mc::mimeOf(s.codec));
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_WIDTH, static_cast<std::int32_t>(s.width));
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_HEIGHT, static_cast<std::int32_t>(s.height));
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_BIT_RATE,
                          static_cast<std::int32_t>(std::clamp(bits, 1.0, static_cast<double>(std::numeric_limits<std::int32_t>::max()))));
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_FRAME_RATE, static_cast<std::int32_t>(std::max(1L, std::lround(fps))));
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_I_FRAME_INTERVAL, 2);  // seconds, as on the other platforms
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_COLOR_FORMAT, colourFormat);
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_COLOR_STANDARD, mc::COLOR_STANDARD_BT709);
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_COLOR_RANGE, mc::COLOR_RANGE_LIMITED);
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_COLOR_TRANSFER, mc::COLOR_TRANSFER_SDR_VIDEO);
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_PRIORITY, 1);  // not in real time
    if (highProfile) AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_PROFILE, mc::AVCProfileHigh);
    if (AMediaCodec_configure(codec, f, nullptr, nullptr, AMEDIACODEC_CONFIGURE_FLAG_ENCODE) != AMEDIA_OK) return false;

    layout = {colourFormat == mc::COLOR_FormatYUV420Planar, s.width, s.height};
    if (const mc::FormatPtr input(AMediaCodec_getInputFormat(codec)); input) {
        const std::int32_t stride = mc::number(input.get(), AMEDIAFORMAT_KEY_STRIDE, 0);
        const std::int32_t rows = mc::number(input.get(), AMEDIAFORMAT_KEY_SLICE_HEIGHT, 0);
        layout.stride = std::max(layout.stride, static_cast<std::size_t>(std::max(stride, 0)));
        layout.rows = std::max(layout.rows, static_cast<std::size_t>(std::max(rows, 0)));
    }
    return AMediaCodec_start(codec) == AMEDIA_OK;
}

} // namespace

bool detail::canWriteNative(Container container) noexcept { return container == Container::mp4; }

bool detail::canEncodeNative(Codec codec) noexcept {
    const auto has = [](Codec c) { return mc::CodecPtr(AMediaCodec_createEncoderByType(mc::mimeOf(c))) != nullptr; };
    // Asked once: it makes the encoder.
    if (codec == Codec::h264) {
        static const bool h264 = has(Codec::h264);
        return h264;
    }
    if (codec == Codec::hevc) {
        static const bool hevc = has(Codec::hevc);
        return hevc;
    }
    return false;
}

std::unique_ptr<VideoWriter> detail::createNativeWriter(const std::string& path, const VideoSettings& settings,
                                                 std::string& error) {
    error = validate(settings);
    if (!error.empty()) return nullptr;
    if (!canEncode(settings.codec)) {
        error = "this device can't encode " + std::string(codecName(settings.codec));
        return nullptr;
    }
    if (!canWrite(settings.container)) {
        error = "QuickTime (.mov) files can't be written on Android: use MPEG-4 (.mp4)";
        return nullptr;
    }

    // The device's own encoder first, then Android's software one, which
    // takes sizes hardware doesn't (64x64). One that refuses a setup can't be
    // asked again: a new one each time.
    const char* software = settings.codec == Codec::h264 ? "c2.android.avc.encoder" : "c2.android.hevc.encoder";
    mc::CodecPtr codec;
    Layout layout;
    for (const bool own : {true, false}) {
        for (const std::int32_t colour : {mc::COLOR_FormatYUV420SemiPlanar, mc::COLOR_FormatYUV420Planar}) {
            for (const bool high : {true, false}) {
                if (codec || (high && settings.codec != Codec::h264)) continue;
                mc::CodecPtr next(own ? AMediaCodec_createEncoderByType(mc::mimeOf(settings.codec))
                                      : AMediaCodec_createCodecByName(software));
                if (next && startEncoder(next.get(), settings, colour, high, layout)) codec = std::move(next);
            }
        }
    }
    if (!codec) {
        error = "the encoder doesn't take " + std::to_string(settings.width) + "x" + std::to_string(settings.height) +
                " frames at this rate";
        return nullptr;
    }

    mc::File file(::open(path.c_str(), O_CREAT | O_TRUNC | O_RDWR | O_CLOEXEC, 0644));
    if (file.get() < 0) {
        error = std::string("the file couldn't be made (") + std::strerror(errno) + ")";
        return nullptr;
    }
    mc::MuxerPtr muxer(AMediaMuxer_new(file.get(), AMEDIAMUXER_OUTPUT_FORMAT_MPEG_4));
    if (!muxer) {
        error = "the file couldn't be made";
        return nullptr;
    }
    return std::make_unique<McVideoWriter>(std::move(file), std::move(muxer), std::move(codec), layout, settings);
}

} // namespace systems::leal::campello_video
