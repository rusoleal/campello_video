#pragma once

// Reading a video file's frames back, in order: for checking what was
// written, or for using a clip's frames as images.

#include <campello_video/video.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace systems::leal::campello_video {

/// What a video file holds.
struct VideoInfo {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    FrameRate frameRate;
    std::int64_t frames = 0;           ///< From the track's duration.
    std::optional<Codec> codec;        ///< Empty for codecs this library doesn't write.
    std::string fourCC;                ///< The track's codec as stored ("apch", "avc1", ...).
    bool alpha = false;                ///< The track keeps an alpha channel.
    std::optional<std::int64_t> timecodeStart;  ///< The timecode track's first frame count.
    bool dropFrame = false;            ///< The timecode track counts in drop-frame.
};

/// A video file's frames, decoded in order. Uses the platform's decoders, so
/// it reads what canEncode() writes, and more.
class VideoReader {
public:
    virtual ~VideoReader() = default;

    /// Opens `path`'s first video track. Null, with the reason in `error`,
    /// if it can't (no file, no video, or no decoder on this platform).
    [[nodiscard]] static std::unique_ptr<VideoReader> open(const std::string& path, std::string& error);

    [[nodiscard]] virtual const VideoInfo& info() const noexcept = 0;

    /// The next frame as RGBA (8 bits, straight alpha, top row first, tightly
    /// packed). False at the end, or if it couldn't (see error()).
    virtual bool readFrame(std::vector<std::uint8_t>& rgba) = 0;

    /// What went wrong, or "".
    [[nodiscard]] virtual const std::string& error() const noexcept = 0;
};

} // namespace systems::leal::campello_video
