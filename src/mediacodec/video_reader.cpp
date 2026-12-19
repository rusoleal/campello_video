// Android: MediaExtractor and MediaCodec's decoders, through the NDK, to
// 4:2:0 frames converted here. Timecode tracks aren't read.

#include <campello_video/video_reader.hpp>
#include "../native.hpp"

#include "media_codec.hpp"

#include <fcntl.h>
#include <sys/stat.h>

#include <algorithm>
#include <limits>
#include <string_view>

namespace systems::leal::campello_video {

namespace {

/// The codec a track's MIME type holds, and its four-character code.
std::optional<Codec> codecOf(std::string_view mime, std::string& fourCC) {
    if (mime == "video/avc") {
        fourCC = "avc1";
        return Codec::h264;
    }
    if (mime == "video/hevc") {
        fourCC = "hvc1";
        return Codec::hevc;
    }
    fourCC = mime == "video/av01" ? "av01" : mime == "video/x-vnd.on2.vp9" ? "vp09" : mime == "video/mp4v-es" ? "mp4v" : "";
    return std::nullopt;
}

class McVideoReader final : public VideoReader {
public:
    McVideoReader(mc::File file, mc::ExtractorPtr extractor, mc::CodecPtr codec, VideoInfo info)
        : file_(std::move(file)), extractor_(std::move(extractor)), codec_(std::move(codec)), info_(std::move(info)) {}

    ~McVideoReader() override { AMediaCodec_stop(codec_.get()); }

    const VideoInfo& info() const noexcept override { return info_; }
    const std::string& error() const noexcept override { return error_; }

    bool readFrame(std::vector<std::uint8_t>& rgba) override {
        if (ended_ || !error_.empty()) return false;
        for (int wait = 0; wait < mc::WAITS; ++wait) {
            if (!feed()) return false;
            AMediaCodecBufferInfo info{};
            const ssize_t index = AMediaCodec_dequeueOutputBuffer(codec_.get(), &info, mc::WAIT_US);
            if (index == AMEDIACODEC_INFO_TRY_AGAIN_LATER || index == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) continue;
            if (index == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
                readFormat();
                continue;
            }
            if (index < 0) return fail(mc::describe(index, "a frame couldn't be decoded"));
            if ((info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) != 0) ended_ = true;
            const bool frame = info.size > 0;
            const bool ok = !frame || copy(index, info, rgba);
            AMediaCodec_releaseOutputBuffer(codec_.get(), static_cast<std::size_t>(index), false);
            if (!ok) return false;
            if (frame) return true;
            if (ended_) return false;
        }
        return fail("the decoder stopped");
    }

private:
    bool fail(std::string message) {
        if (error_.empty()) error_ = std::move(message);
        return false;
    }

    /// Gives the decoder as much of the file as it takes now.
    bool feed() {
        while (!fed_) {
            const ssize_t index = AMediaCodec_dequeueInputBuffer(codec_.get(), 0);
            if (index == AMEDIACODEC_INFO_TRY_AGAIN_LATER) return true;
            if (index < 0) return fail(mc::describe(index, "the decoder stopped"));
            std::size_t capacity = 0;
            std::uint8_t* data = AMediaCodec_getInputBuffer(codec_.get(), static_cast<std::size_t>(index), &capacity);
            const ssize_t size = data != nullptr ? AMediaExtractor_readSampleData(extractor_.get(), data, capacity) : -1;
            fed_ = size < 0;
            const std::int64_t time = fed_ ? 0 : AMediaExtractor_getSampleTime(extractor_.get());
            const media_status_t status = AMediaCodec_queueInputBuffer(
                codec_.get(), static_cast<std::size_t>(index), 0, fed_ ? 0 : static_cast<std::size_t>(size),
                static_cast<std::uint64_t>(time), fed_ ? AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM : 0);
            if (status != AMEDIA_OK) return fail(mc::describe(status, "the decoder refused a frame"));
            if (!fed_) AMediaExtractor_advance(extractor_.get());
        }
        return true;
    }

    /// The decoded frames' layout, picture and colour.
    void readFormat() {
        const mc::FormatPtr format(AMediaCodec_getOutputFormat(codec_.get()));
        if (!format) return;
        AMediaFormat* f = format.get();
        const auto at = [&](const char* key, std::uint32_t otherwise) {
            const std::int32_t v = mc::number(f, key, 0);
            return v > 0 ? static_cast<std::size_t>(v) : static_cast<std::size_t>(otherwise);
        };
        colourFormat_ = mc::number(f, AMEDIAFORMAT_KEY_COLOR_FORMAT, 0);
        stride_ = at(AMEDIAFORMAT_KEY_STRIDE, info_.width);
        rows_ = at(AMEDIAFORMAT_KEY_SLICE_HEIGHT, info_.height);
        std::int32_t left = 0, top = 0, right = 0, bottom = 0;
        left_ = top_ = 0;
        if (AMediaFormat_getRect(f, AMEDIAFORMAT_KEY_DISPLAY_CROP, &left, &top, &right, &bottom)) {
            left_ = static_cast<std::size_t>(std::max(left, 0));
            top_ = static_cast<std::size_t>(std::max(top, 0));
        }
        colour_ = {};
        const std::int32_t standard = mc::number(f, AMEDIAFORMAT_KEY_COLOR_STANDARD, mc::COLOR_STANDARD_BT709);
        if (standard == mc::COLOR_STANDARD_BT601_PAL || standard == mc::COLOR_STANDARD_BT601_NTSC) colour_.useRec601();
        colour_.fullRange = mc::number(f, AMEDIAFORMAT_KEY_COLOR_RANGE, mc::COLOR_RANGE_LIMITED) == mc::COLOR_RANGE_FULL;
    }

    bool copy(ssize_t index, const AMediaCodecBufferInfo& info, std::vector<std::uint8_t>& rgba) {
        if (stride_ == 0) readFormat();
        const bool planar = colourFormat_ == mc::COLOR_FormatYUV420Planar;
        if (!planar && colourFormat_ != mc::COLOR_FormatYUV420SemiPlanar) {
            return fail("the decoder's frames are in a layout not known here (" + std::to_string(colourFormat_) + ")");
        }
        std::size_t capacity = 0;
        const std::uint8_t* data = AMediaCodec_getOutputBuffer(codec_.get(), static_cast<std::size_t>(index), &capacity);
        if (data == nullptr) return fail("a frame couldn't be read");
        const auto offset = static_cast<std::size_t>(std::max(info.offset, 0));
        const std::size_t width = info_.width;
        const std::size_t height = info_.height;
        // Luma, then Cb Cr pairs, or a plane of each at half the stride.
        const std::size_t luma = stride_ * rows_;
        const std::size_t chromaStride = planar ? stride_ / 2 : stride_;
        const std::size_t lastRow = (top_ + height - 1) / 2;
        const std::size_t lastColumn = (left_ + width - 1) / 2;
        const std::size_t end = offset + luma + (planar ? chromaStride * (rows_ / 2) + lastColumn : lastColumn * 2 + 1) +
                                chromaStride * lastRow + 1;
        if (left_ + width > stride_ || top_ + height > rows_ || end > capacity) {
            return fail("a decoded frame is smaller than the video");
        }
        const std::uint8_t* y = data + offset;
        const std::uint8_t* cb = y + luma;
        const std::uint8_t* cr = planar ? cb + chromaStride * (rows_ / 2) : cb + 1;
        const std::size_t step = planar ? 1 : 2;
        rgba.assign(width * height * 4, 255);
        for (std::size_t row = 0; row < height; ++row) {
            const std::size_t sy = top_ + row;
            std::uint8_t* out = rgba.data() + row * width * 4;
            for (std::size_t x = 0; x < width; ++x) {
                const std::size_t sx = left_ + x;
                const std::size_t pair = (sy / 2) * chromaStride + (sx / 2) * step;
                colour_.rgb(y[sy * stride_ + sx], cb[pair], cr[pair], out + x * 4);
            }
        }
        return true;
    }

    // In this order: the decoder goes first, the file last.
    mc::File file_;
    mc::ExtractorPtr extractor_;
    mc::CodecPtr codec_;
    VideoInfo info_;
    std::string error_;
    std::int32_t colourFormat_ = 0;
    std::size_t stride_ = 0, rows_ = 0;
    std::size_t left_ = 0, top_ = 0;
    YCbCr colour_;
    bool fed_ = false;
    bool ended_ = false;
};

} // namespace

std::unique_ptr<VideoReader> detail::openNativeReader(const std::string& path, std::string& error) {
    mc::File file(::open(path.c_str(), O_RDONLY | O_CLOEXEC));
    struct stat about{};
    if (file.get() < 0 || ::fstat(file.get(), &about) != 0) {
        error = "no file " + path;
        return nullptr;
    }
    mc::ExtractorPtr extractor(AMediaExtractor_new());
    const media_status_t status =
        extractor ? AMediaExtractor_setDataSourceFd(extractor.get(), file.get(), 0, about.st_size) : AMEDIA_ERROR_UNKNOWN;
    if (status != AMEDIA_OK) {
        error = mc::describe(status, "the file can't be read");
        return nullptr;
    }
    mc::FormatPtr format;
    std::string mime;
    for (std::size_t i = 0; i < AMediaExtractor_getTrackCount(extractor.get()); ++i) {
        mc::FormatPtr track(AMediaExtractor_getTrackFormat(extractor.get(), i));
        const char* kind = nullptr;
        if (!track || !AMediaFormat_getString(track.get(), AMEDIAFORMAT_KEY_MIME, &kind)) continue;
        if (!std::string_view(kind).starts_with("video/")) continue;
        mime = kind;
        format = std::move(track);
        AMediaExtractor_selectTrack(extractor.get(), i);
        break;
    }
    if (!format) {
        error = "no video in " + path;
        return nullptr;
    }

    VideoInfo info;
    info.width = static_cast<std::uint32_t>(std::max(0, mc::number(format.get(), AMEDIAFORMAT_KEY_WIDTH, 0)));
    info.height = static_cast<std::uint32_t>(std::max(0, mc::number(format.get(), AMEDIAFORMAT_KEY_HEIGHT, 0)));
    info.codec = codecOf(mime, info.fourCC);
    if (info.width == 0 || info.height == 0) {
        error = "no video in " + path;
        return nullptr;
    }
    // The frames and their rate, from the frames' times: the track's own
    // rate is a whole number (24 for 23.976).
    std::int64_t first = std::numeric_limits<std::int64_t>::max();
    std::int64_t last = 0;
    for (std::int64_t t = AMediaExtractor_getSampleTime(extractor.get()); t >= 0;
         t = AMediaExtractor_getSampleTime(extractor.get())) {
        first = std::min(first, t);
        last = std::max(last, t);
        ++info.frames;
        if (!AMediaExtractor_advance(extractor.get())) break;
    }
    if (info.frames > 1 && last > first) {
        info.frameRate = exactRate((info.frames - 1) * 1'000'000, last - first);
    } else if (const std::int32_t fps = mc::number(format.get(), AMEDIAFORMAT_KEY_FRAME_RATE, 0); fps > 0) {
        info.frameRate = {fps, 1};
    }
    AMediaExtractor_seekTo(extractor.get(), 0, AMEDIAEXTRACTOR_SEEK_PREVIOUS_SYNC);

    AMediaFormat_setInt32(format.get(), AMEDIAFORMAT_KEY_COLOR_FORMAT, mc::COLOR_FormatYUV420SemiPlanar);
    mc::CodecPtr codec(AMediaCodec_createDecoderByType(mime.c_str()));
    if (!codec || AMediaCodec_configure(codec.get(), format.get(), nullptr, nullptr, 0) != AMEDIA_OK ||
        AMediaCodec_start(codec.get()) != AMEDIA_OK) {
        error = "the video can't be decoded here (" + mime + ")";
        return nullptr;
    }
    return std::make_unique<McVideoReader>(std::move(file), std::move(extractor), std::move(codec), std::move(info));
}

} // namespace systems::leal::campello_video
