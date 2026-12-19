#pragma once

// What each platform's backend provides (src/avfoundation, src/mediafoundation,
// src/mediacodec, src/unsupported). The public entry points (src/video_io.cpp)
// send QuickTime Animation to src/quicktime, which is the same everywhere, and
// everything else here.

#include <campello_video/video_reader.hpp>
#include <campello_video/video_writer.hpp>

#include <memory>
#include <string>

namespace systems::leal::campello_video::detail {

[[nodiscard]] bool canEncodeNative(Codec codec) noexcept;
[[nodiscard]] bool canWriteNative(Container container) noexcept;
[[nodiscard]] std::unique_ptr<VideoWriter> createNativeWriter(const std::string& path, const VideoSettings& settings,
                                                              std::string& error);
[[nodiscard]] std::unique_ptr<VideoReader> openNativeReader(const std::string& path, std::string& error);

} // namespace systems::leal::campello_video::detail
