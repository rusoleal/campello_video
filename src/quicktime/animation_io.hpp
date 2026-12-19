#pragma once

// QuickTime Animation files, written and read by this library on every
// platform (no system encoder involved).

#include <campello_video/video_reader.hpp>
#include <campello_video/video_writer.hpp>

#include <memory>
#include <string>

namespace systems::leal::campello_video::quicktime {

[[nodiscard]] std::unique_ptr<VideoWriter> createAnimationWriter(const std::string& path,
                                                                 const VideoSettings& settings, std::string& error);

/// True if `path` is a QuickTime file whose video track is Animation.
[[nodiscard]] bool holdsAnimation(const std::string& path);

[[nodiscard]] std::unique_ptr<VideoReader> openAnimationReader(const std::string& path, std::string& error);

} // namespace systems::leal::campello_video::quicktime
