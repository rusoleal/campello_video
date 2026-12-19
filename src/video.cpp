#include <campello_video/video.hpp>

#include <algorithm>
#include <array>
#include <cctype>

namespace systems::leal::campello_video {

namespace {

constexpr std::array<std::pair<Codec, std::string_view>, 8> NAMES{{
    {Codec::proRes422Proxy, "prores422proxy"},
    {Codec::proRes422LT, "prores422lt"},
    {Codec::proRes422, "prores422"},
    {Codec::proRes422HQ, "prores422hq"},
    {Codec::proRes4444, "prores4444"},
    {Codec::h264, "h264"},
    {Codec::hevc, "hevc"},
    {Codec::animation, "animation"},
}};

bool equalsIgnoringCase(std::string_view a, std::string_view b) noexcept {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

} // namespace

std::string validate(const VideoSettings& s) {
    if (s.width == 0 || s.height == 0) return "the size is empty";
    if (s.width % 2 != 0 || s.height % 2 != 0) {
        return "the size must be even (" + std::to_string(s.width) + "x" + std::to_string(s.height) + ")";
    }
    if (s.frameRate.numerator <= 0 || s.frameRate.denominator <= 0) return "the frame rate must be positive";
    if (s.alpha && !hasAlpha(s.codec)) {
        return "only ProRes 4444 and Animation keep alpha, not " + std::string(codecName(s.codec));
    }
    if (isProRes(s.codec) && s.container != Container::mov) return "ProRes goes in a QuickTime (.mov) file";
    if (s.codec == Codec::animation && s.container != Container::mov) {
        return "Animation goes in a QuickTime (.mov) file";
    }
    if (s.timecodeStart) {
        if (s.container != Container::mov) return "a timecode track needs a QuickTime (.mov) file";
        if (*s.timecodeStart < 0) return "the timecode can't start before zero";
    }
    if (s.dropFrame) {
        const auto n = static_cast<std::int64_t>(s.frameRate.numerator);
        const auto d = static_cast<std::int64_t>(s.frameRate.denominator);
        if (n * 1001 != 30000 * d && n * 1001 != 60000 * d) {
            return "drop-frame timecode is only for 29.97 and 59.94 fps";
        }
    }
    if (s.bitRate < 0) return "the bit rate can't be negative";
    return {};
}

bool hasAlpha(Codec codec) noexcept { return codec == Codec::proRes4444 || codec == Codec::animation; }

bool isProRes(Codec codec) noexcept {
    switch (codec) {
        case Codec::proRes422Proxy:
        case Codec::proRes422LT:
        case Codec::proRes422:
        case Codec::proRes422HQ:
        case Codec::proRes4444:
            return true;
        case Codec::h264:
        case Codec::hevc:
        case Codec::animation:
            return false;
    }
    return false;
}

std::string_view codecName(Codec codec) noexcept {
    for (const auto& [c, name] : NAMES) {
        if (c == codec) return name;
    }
    return {};
}

std::optional<Codec> codecFromName(std::string_view name) noexcept {
    for (const auto& [c, n] : NAMES) {
        if (equalsIgnoringCase(n, name)) return c;
    }
    return std::nullopt;
}

std::optional<Container> containerFromPath(std::string_view path) noexcept {
    const auto dot = path.find_last_of('.');
    const auto slash = path.find_last_of("/\\");
    if (dot == std::string_view::npos || (slash != std::string_view::npos && slash > dot)) return std::nullopt;
    const std::string_view ext = path.substr(dot + 1);
    if (equalsIgnoringCase(ext, "mov")) return Container::mov;
    if (equalsIgnoringCase(ext, "mp4") || equalsIgnoringCase(ext, "m4v")) return Container::mp4;
    return std::nullopt;
}

} // namespace systems::leal::campello_video
