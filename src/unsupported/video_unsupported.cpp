// Platforms without a backend yet (Linux, the web): no
// encoder, no decoder. See TODO.md.

#include <campello_video/video_reader.hpp>
#include <campello_video/video_writer.hpp>
#include "../native.hpp"

namespace systems::leal::campello_video {

bool detail::canEncodeNative(Codec) noexcept { return false; }

bool detail::canWriteNative(Container) noexcept { return false; }

std::unique_ptr<VideoWriter> detail::createNativeWriter(const std::string&, const VideoSettings& settings, std::string& error) {
    error = validate(settings);
    if (error.empty()) error = "this platform can't encode video yet";
    return nullptr;
}

std::unique_ptr<VideoReader> detail::openNativeReader(const std::string&, std::string& error) {
    error = "this platform can't decode video yet";
    return nullptr;
}

} // namespace systems::leal::campello_video
