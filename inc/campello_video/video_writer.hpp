#pragma once

// Writing a video file frame by frame through the platform's encoders.

#include <campello_video/video.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace systems::leal::campello_video {

/// A video file written one frame at a time, in order. Not thread-safe: use
/// it from one thread (any thread, not necessarily the one that made it).
///
/// Frames are RGBA, 8 bits per channel, straight (not premultiplied) alpha,
/// top row first, in sRGB / Rec.709 colour; the file is tagged Rec.709.
class VideoWriter {
public:
    virtual ~VideoWriter() = default;

    /// Starts writing `path` (replaced if it exists). Null if the settings
    /// are invalid (validate()), the platform can't encode the codec
    /// (canEncode()) or the file can't be made, with the reason in `error`.
    [[nodiscard]] static std::unique_ptr<VideoWriter> create(const std::string& path, const VideoSettings& settings,
                                                             std::string& error);

    /// Appends the next frame: settings().width x height RGBA pixels,
    /// `bytesPerRow` apart (0: tightly packed). Blocks while the encoder
    /// catches up. False (see error()) if it couldn't; the file is then
    /// unusable, but finish() still closes it.
    virtual bool addFrame(const std::uint8_t* rgba, std::size_t bytesPerRow = 0) = 0;

    /// Finishes the file. Call once, after the last frame; a writer
    /// destroyed without it finishes in its destructor.
    virtual bool finish() = 0;

    /// Frames appended so far.
    [[nodiscard]] virtual std::int64_t frames() const noexcept = 0;

    /// What went wrong, or "".
    [[nodiscard]] virtual const std::string& error() const noexcept = 0;

    [[nodiscard]] virtual const VideoSettings& settings() const noexcept = 0;
};

} // namespace systems::leal::campello_video
