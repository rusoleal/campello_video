#pragma once

// Codecs as Core Media's four-character codes (Apple platforms).

#include <campello_video/video.hpp>

#include <CoreMedia/CoreMedia.h>

#include <optional>

namespace systems::leal::campello_video {

inline FourCharCode fourCC(Codec codec) noexcept {
    switch (codec) {
        case Codec::proRes422Proxy: return kCMVideoCodecType_AppleProRes422Proxy;
        case Codec::proRes422LT: return kCMVideoCodecType_AppleProRes422LT;
        case Codec::proRes422: return kCMVideoCodecType_AppleProRes422;
        case Codec::proRes422HQ: return kCMVideoCodecType_AppleProRes422HQ;
        case Codec::proRes4444: return kCMVideoCodecType_AppleProRes4444;
        case Codec::h264: return kCMVideoCodecType_H264;
        case Codec::hevc: return kCMVideoCodecType_HEVC;
        case Codec::animation: return kCMVideoCodecType_Animation;
    }
    return 0;
}

inline std::optional<Codec> codecOf(FourCharCode code) noexcept {
    for (Codec c : {Codec::proRes422Proxy, Codec::proRes422LT, Codec::proRes422, Codec::proRes422HQ, Codec::proRes4444,
                    Codec::h264, Codec::hevc, Codec::animation}) {
        if (fourCC(c) == code) return c;
    }
    return std::nullopt;
}

} // namespace systems::leal::campello_video
