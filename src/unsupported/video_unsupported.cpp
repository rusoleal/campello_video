// Platforms without a backend yet (Linux, Android, the web): no
// encoder, no decoder. See TODO.md.

#include <campello_video/video_reader.hpp>
#include <campello_video/video_writer.hpp>

namespace systems::leal::campello_video {

bool canEncode(Codec) noexcept { return false; }

bool canWrite(Container) noexcept { return false; }

std::unique_ptr<VideoWriter> VideoWriter::create(const std::string&, const VideoSettings& settings, std::string& error) {
    error = validate(settings);
    if (error.empty()) error = "this platform can't encode video yet";
    return nullptr;
}

std::unique_ptr<VideoReader> VideoReader::open(const std::string&, std::string& error) {
    error = "this platform can't decode video yet";
    return nullptr;
}

} // namespace systems::leal::campello_video
