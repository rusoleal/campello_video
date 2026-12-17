#pragma once

// Android: what the MediaCodec writer and reader share: owners for the NDK's
// objects, MediaFormat's numbers (the NDK only has the keys) and errors.

#include <campello_video/video.hpp>

#include "../pixels.hpp"

#include <media/NdkMediaCodec.h>
#include <media/NdkMediaExtractor.h>
#include <media/NdkMediaFormat.h>
#include <media/NdkMediaMuxer.h>

#include <unistd.h>

#include <cstdint>
#include <memory>
#include <string>

namespace systems::leal::campello_video::mc {

struct Deleter {
    void operator()(AMediaCodec* codec) const noexcept { AMediaCodec_delete(codec); }
    void operator()(AMediaFormat* format) const noexcept { AMediaFormat_delete(format); }
    void operator()(AMediaMuxer* muxer) const noexcept { AMediaMuxer_delete(muxer); }
    void operator()(AMediaExtractor* extractor) const noexcept { AMediaExtractor_delete(extractor); }
};
using CodecPtr = std::unique_ptr<AMediaCodec, Deleter>;
using FormatPtr = std::unique_ptr<AMediaFormat, Deleter>;
using MuxerPtr = std::unique_ptr<AMediaMuxer, Deleter>;
using ExtractorPtr = std::unique_ptr<AMediaExtractor, Deleter>;

/// A file descriptor, closed with it.
class File {
public:
    explicit File(int fd = -1) noexcept : fd_(fd) {}
    ~File() {
        if (fd_ >= 0) ::close(fd_);
    }
    File(File&& other) noexcept : fd_(other.fd_) { other.fd_ = -1; }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    File& operator=(File&&) = delete;
    [[nodiscard]] int get() const noexcept { return fd_; }

private:
    int fd_;
};

// MediaCodecInfo.CodecCapabilities and MediaFormat, as Java names them.
constexpr std::int32_t COLOR_FormatYUV420Planar = 19;      // I420
constexpr std::int32_t COLOR_FormatYUV420SemiPlanar = 21;  // NV12
constexpr std::int32_t COLOR_STANDARD_BT709 = 1;
constexpr std::int32_t COLOR_STANDARD_BT601_PAL = 2;
constexpr std::int32_t COLOR_STANDARD_BT601_NTSC = 4;
constexpr std::int32_t COLOR_RANGE_FULL = 1;
constexpr std::int32_t COLOR_RANGE_LIMITED = 2;
constexpr std::int32_t COLOR_TRANSFER_SDR_VIDEO = 3;
constexpr std::int32_t AVCProfileHigh = 8;

/// How long one wait for the codec lasts, and how many in a row without
/// anything happening mean it has stopped (10 s).
constexpr std::int64_t WAIT_US = 10'000;
constexpr int WAITS = 1000;

/// The MIME type of a codec this backend encodes, or null.
inline const char* mimeOf(Codec codec) noexcept {
    switch (codec) {
        case Codec::h264: return "video/avc";
        case Codec::hevc: return "video/hevc";
        default: return nullptr;  // ProRes: no encoder on Android
    }
}

inline std::int32_t number(AMediaFormat* format, const char* key, std::int32_t otherwise) noexcept {
    std::int32_t value = 0;
    return AMediaFormat_getInt32(format, key, &value) ? value : otherwise;
}

/// "<what> (media error -10000)".
inline std::string describe(std::int64_t status, const std::string& what) {
    return what + " (media error " + std::to_string(status) + ")";
}

} // namespace systems::leal::campello_video::mc
