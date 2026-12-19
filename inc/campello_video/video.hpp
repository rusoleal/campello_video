#pragma once

// Types shared by the writer and the reader: codecs, frame rates, settings.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace systems::leal::campello_video {

/// What a video is encoded with.
enum class Codec {
    proRes422Proxy,  ///< ProRes 422 Proxy ('apco'): offline edits.
    proRes422LT,     ///< ProRes 422 LT ('apcs').
    proRes422,       ///< ProRes 422 ('apcn').
    proRes422HQ,     ///< ProRes 422 HQ ('apch'): the usual delivery for a full frame.
    proRes4444,      ///< ProRes 4444 ('ap4h'): with alpha, for compositing.
    h264,            ///< H.264 ('avc1'): review copies.
    hevc,            ///< HEVC / H.265 ('hvc1'): smaller review copies.
    /// QuickTime Animation ('rle '): lossless, with or without alpha, in
    /// QuickTime files only. Written and read by this library itself, so the
    /// same on every platform: the codec with alpha and timecode where
    /// there's no ProRes encoder. Files are large (run-length coded).
    animation,
};

/// The file a video is written in.
enum class Container {
    mov,  ///< QuickTime: every codec, and the timecode track.
    mp4,  ///< MPEG-4: H.264 and HEVC only, no timecode.
};

/// Frames per second as a fraction, so 23.976 is exactly 24000/1001.
struct FrameRate {
    std::int32_t numerator = 24;
    std::int32_t denominator = 1;

    bool operator==(const FrameRate&) const noexcept = default;
    [[nodiscard]] double fps() const noexcept { return static_cast<double>(numerator) / denominator; }
};

/// How a video is written.
struct VideoSettings {
    Codec codec = Codec::proRes422HQ;
    Container container = Container::mov;
    std::uint32_t width = 0;   ///< Even.
    std::uint32_t height = 0;  ///< Even.
    FrameRate frameRate;
    /// Keep the frames' alpha. ProRes 4444 and Animation only; other codecs
    /// drop it.
    bool alpha = false;
    /// H.264 and HEVC: average bits per second. 0 picks one from the size
    /// and rate (about 0.2 bits per pixel per frame: clean for graphics).
    /// ProRes has fixed rates per flavour and ignores it.
    std::int64_t bitRate = 0;
    /// A timecode track starting at this frame count (QuickTime only), so an
    /// editor lines the clip up: 01:00:00:00 at 24 fps is 86400.
    std::optional<std::int64_t> timecodeStart;
    /// The timecode track counts in drop-frame (29.97 and 59.94 fps only):
    /// editors label its frames 01:00:00;00, dropping labels ;00 and ;01
    /// (;00 to ;03 at 59.94) at each minute but every tenth, so the labels
    /// keep up with the clock. `timecodeStart` stays a frame count: the
    /// first frame's position, counted without the dropped labels.
    bool dropFrame = false;
};

/// Why `settings` can't be written, or "" if they can on some platform (see
/// canEncode() for this one).
[[nodiscard]] std::string validate(const VideoSettings& settings);

/// True if this platform encodes `codec`: Animation everywhere; ProRes only
/// on Apple platforms; H.264 and HEVC where the system has an encoder
/// (Windows: HEVC needs a GPU encoder or Microsoft's HEVC extension).
/// Android makes the encoder to find out, the first time it's asked about
/// each.
[[nodiscard]] bool canEncode(Codec codec) noexcept;

/// True if this platform's encoders write `container` files: both on Apple
/// platforms, MPEG-4 only on Windows and Android (neither has a QuickTime
/// writer). Animation, written by this library, is QuickTime everywhere:
/// see canWrite(codec, container).
[[nodiscard]] bool canWrite(Container container) noexcept;

/// True if this platform writes `codec` in a `container` file: it encodes
/// the codec, the codec goes in that container (validate()), and the
/// platform writes the container for it.
[[nodiscard]] bool canWrite(Codec codec, Container container) noexcept;

/// True for codecs that carry alpha (ProRes 4444, Animation).
[[nodiscard]] bool hasAlpha(Codec codec) noexcept;

/// True for the ProRes family.
[[nodiscard]] bool isProRes(Codec codec) noexcept;

/// A stable name: "prores422proxy", "prores422lt", "prores422",
/// "prores422hq", "prores4444", "h264", "hevc", "animation".
[[nodiscard]] std::string_view codecName(Codec codec) noexcept;

/// The codec named `name` (as codecName() gives it, any case), if any.
[[nodiscard]] std::optional<Codec> codecFromName(std::string_view name) noexcept;

/// The container a file name's extension implies (.mov, .mp4, .m4v), if any.
[[nodiscard]] std::optional<Container> containerFromPath(std::string_view path) noexcept;

} // namespace systems::leal::campello_video
