// The public entry points: QuickTime Animation is written and read by this
// library's own QuickTime code on every platform (src/quicktime), everything
// else by the platform's backend (native.hpp).

#include <campello_video/video_reader.hpp>
#include <campello_video/video_writer.hpp>

#include "native.hpp"
#include "quicktime/animation_io.hpp"

namespace systems::leal::campello_video {

bool canEncode(Codec codec) noexcept { return codec == Codec::animation || detail::canEncodeNative(codec); }

bool canWrite(Container container) noexcept { return detail::canWriteNative(container); }

bool canWrite(Codec codec, Container container) noexcept {
    if (codec == Codec::animation) return container == Container::mov;
    if (isProRes(codec) && container != Container::mov) return false;
    return detail::canEncodeNative(codec) && detail::canWriteNative(container);
}

std::unique_ptr<VideoWriter> VideoWriter::create(const std::string& path, const VideoSettings& settings,
                                                 std::string& error) {
    if (settings.codec == Codec::animation) return quicktime::createAnimationWriter(path, settings, error);
    return detail::createNativeWriter(path, settings, error);
}

std::unique_ptr<VideoReader> VideoReader::open(const std::string& path, std::string& error) {
    if (quicktime::holdsAnimation(path)) return quicktime::openAnimationReader(path, error);
    return detail::openNativeReader(path, error);
}

} // namespace systems::leal::campello_video
