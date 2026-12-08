// Windows: Media Foundation's source reader, which decodes with the
// system's decoders, to NV12 converted here. MPEG-4 and QuickTime files; their
// timecode tracks aren't read (Media Foundation doesn't expose them).

#include <campello_video/video_reader.hpp>

#include "media_foundation.hpp"

#include <mfreadwrite.h>
#include <mferror.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <numeric>

namespace systems::leal::campello_video {

namespace {

using mf::ComPtr;

constexpr DWORD VIDEO = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);

/// A Media Foundation subtype's four characters ("H264", "apch"...).
std::string fourCCText(const GUID& subtype) {
    std::string text(4, ' ');
    for (std::size_t i = 0; i < 4; ++i) text[i] = static_cast<char>((subtype.Data1 >> (8 * i)) & 0xFF);
    return text;
}

/// The codec a subtype holds, and its four-character code as files store it.
std::optional<Codec> codecOf(const GUID& subtype, std::string& fourCC) {
    fourCC = fourCCText(subtype);
    if (subtype == MFVideoFormat_H264) {
        fourCC = "avc1";
        return Codec::h264;
    }
    if (subtype == MFVideoFormat_HEVC) {
        fourCC = "hvc1";
        return Codec::hevc;
    }
    for (Codec c : {Codec::proRes422Proxy, Codec::proRes422LT, Codec::proRes422, Codec::proRes422HQ, Codec::proRes4444}) {
        static constexpr const char* codes[] = {"apco", "apcs", "apcn", "apch", "ap4h"};
        if (fourCC == codes[static_cast<int>(c)]) return c;
    }
    return std::nullopt;
}

/// The frame rate a file's rate stands for. MPEG-4 files store no rate:
/// Media Foundation estimates it from the samples' durations (23.976 comes
/// back as 10000000/417083), so a rate within 0.01 fps of a whole one, or of
/// a whole one's NTSC kind (N x 1000/1001), is that rate exactly.
FrameRate exactRate(UINT32 numerator, UINT32 denominator) {
    const double fps = static_cast<double>(numerator) / denominator;
    const double whole = std::round(fps);
    if (whole >= 1.0 && std::abs(fps - whole) < 0.01) return FrameRate{static_cast<std::int32_t>(whole), 1};
    const double ntsc = std::round(fps * 1.001);
    if (ntsc >= 1.0 && std::abs(fps - ntsc * 1000.0 / 1001.0) < 0.01) {
        return FrameRate{static_cast<std::int32_t>(ntsc) * 1000, 1001};
    }
    const UINT32 g = std::gcd(numerator, denominator);
    return FrameRate{static_cast<std::int32_t>(numerator / g), static_cast<std::int32_t>(denominator / g)};
}

/// The part of a frame that is the picture: its display aperture if the
/// type has one (decoders pad to whole macroblocks), else all of it.
struct Area {
    std::uint32_t x = 0, y = 0, width = 0, height = 0;
};

Area pictureOf(IMFMediaType* type) {
    Area area;
    UINT32 width = 0, height = 0;
    MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &width, &height);
    area.width = width;
    area.height = height;
    MFVideoArea aperture{};
    if (SUCCEEDED(type->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&aperture), sizeof aperture,
                                nullptr)) &&
        aperture.Area.cx > 0 && aperture.Area.cy > 0) {
        area.x = static_cast<std::uint32_t>(std::max<SHORT>(aperture.OffsetX.value, 0));
        area.y = static_cast<std::uint32_t>(std::max<SHORT>(aperture.OffsetY.value, 0));
        area.width = static_cast<std::uint32_t>(aperture.Area.cx);
        area.height = static_cast<std::uint32_t>(aperture.Area.cy);
    }
    return area;
}

class MfVideoReader final : public VideoReader {
public:
    MfVideoReader(std::unique_ptr<mf::Started> started, ComPtr<IMFSourceReader> reader, VideoInfo info)
        : started_(std::move(started)), reader_(std::move(reader)), info_(std::move(info)) {
        readFormat();
    }

    ~MfVideoReader() override { reader_.Reset(); }  // before Media Foundation stops

    const VideoInfo& info() const noexcept override { return info_; }
    const std::string& error() const noexcept override { return error_; }

    bool readFrame(std::vector<std::uint8_t>& rgba) override {
        if (ended_ || !error_.empty()) return false;
        for (;;) {
            DWORD flags = 0;
            LONGLONG time = 0;
            ComPtr<IMFSample> sample;
            const HRESULT hr = reader_->ReadSample(VIDEO, 0, nullptr, &flags, &time, &sample);
            if (FAILED(hr)) return fail(mf::describe(hr, "a frame couldn't be decoded"));
            if ((flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) != 0) readFormat();
            if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0) {
                ended_ = true;
                return false;
            }
            if (sample) return copy(sample.Get(), rgba);
        }
    }

private:
    bool fail(std::string message) {
        if (error_.empty()) error_ = std::move(message);
        return false;
    }

    /// The decoded frames' size, picture and row order.
    void readFormat() {
        ComPtr<IMFMediaType> type;
        if (FAILED(reader_->GetCurrentMediaType(VIDEO, &type))) return;
        UINT32 width = 0, height = 0;
        MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height);
        frameWidth_ = width;
        frameHeight_ = height;
        picture_ = pictureOf(type.Get());
        colour_ = mf::YCbCr::of(type.Get());
        stride_ = static_cast<LONG>(width);
        UINT32 stride = 0;
        if (SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride))) stride_ = static_cast<LONG>(stride);
    }

    bool copy(IMFSample* sample, std::vector<std::uint8_t>& rgba) {
        ComPtr<IMFMediaBuffer> buffer;
        HRESULT hr = sample->ConvertToContiguousBuffer(&buffer);
        if (FAILED(hr)) return fail(mf::describe(hr, "a frame couldn't be read"));
        // A 2D buffer knows its own pitch, and points at the top row.
        ComPtr<IMF2DBuffer> buffer2d;
        BYTE* top = nullptr;
        LONG pitch = 0;
        BYTE* data = nullptr;
        const bool locked2d = SUCCEEDED(buffer.As(&buffer2d)) && SUCCEEDED(buffer2d->Lock2D(&top, &pitch));
        if (!locked2d) {
            buffer2d.Reset();
            DWORD length = 0;
            hr = buffer->Lock(&data, nullptr, &length);
            if (FAILED(hr)) return fail(mf::describe(hr, "a frame couldn't be read"));
            pitch = stride_;
            top = data;
        }
        // NV12: the luma plane, then Cb Cr pairs for each 2x2 block, both
        // `pitch` bytes a row; the chroma plane follows the luma's last row.
        const BYTE* chroma = top + static_cast<std::ptrdiff_t>(pitch) * frameHeight_;
        const std::uint32_t width = info_.width;
        const std::uint32_t height = info_.height;
        rgba.assign(static_cast<std::size_t>(width) * height * 4, 255);
        const std::uint32_t columns = std::min(width, frameWidth_ - std::min(picture_.x, frameWidth_));
        const std::uint32_t rows = std::min(height, frameHeight_ - std::min(picture_.y, frameHeight_));
        for (std::uint32_t y = 0; y < rows; ++y) {
            const std::uint32_t sy = picture_.y + y;
            const BYTE* luma = top + static_cast<std::ptrdiff_t>(pitch) * sy;
            const BYTE* pairs = chroma + static_cast<std::ptrdiff_t>(pitch) * (sy / 2);
            std::uint8_t* dst = rgba.data() + static_cast<std::size_t>(y) * width * 4;
            for (std::uint32_t x = 0; x < columns; ++x) {
                const std::uint32_t sx = picture_.x + x;
                const std::uint32_t pair = (sx / 2) * 2;
                colour_.rgb(luma[sx], pairs[pair], pairs[pair + 1], dst + x * 4);
            }
        }
        if (buffer2d) {
            buffer2d->Unlock2D();
        } else {
            buffer->Unlock();
        }
        return true;
    }

    std::unique_ptr<mf::Started> started_;
    ComPtr<IMFSourceReader> reader_;
    VideoInfo info_;
    std::string error_;
    std::uint32_t frameWidth_ = 0;
    std::uint32_t frameHeight_ = 0;
    Area picture_;
    mf::YCbCr colour_;
    LONG stride_ = 0;
    bool ended_ = false;
};

} // namespace

std::unique_ptr<VideoReader> VideoReader::open(const std::string& path, std::string& error) {
    const std::wstring file = mf::widePath(path);
    std::error_code missing;
    if (!std::filesystem::exists(std::filesystem::path(file), missing)) {
        error = "no file " + path;
        return nullptr;
    }
    auto started = std::make_unique<mf::Started>();
    if (!started->ok()) {
        error = "Media Foundation couldn't start";
        return nullptr;
    }
    ComPtr<IMFAttributes> attributes;
    HRESULT hr = MFCreateAttributes(&attributes, 1);
    // Other 4:2:0 layouts (P010...) become NV12; the colours are converted
    // here (mf::YCbCr), not by Media Foundation.
    if (SUCCEEDED(hr)) hr = attributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
    ComPtr<IMFSourceReader> reader;
    if (SUCCEEDED(hr)) hr = MFCreateSourceReaderFromURL(file.c_str(), attributes.Get(), &reader);
    if (FAILED(hr)) {
        error = mf::describe(hr, "the file can't be read");
        return nullptr;
    }
    reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    ComPtr<IMFMediaType> native;
    hr = reader->SetStreamSelection(VIDEO, TRUE);
    if (SUCCEEDED(hr)) hr = reader->GetNativeMediaType(VIDEO, 0, &native);
    if (FAILED(hr)) {
        error = "no video in " + path;
        return nullptr;
    }

    VideoInfo info;
    const Area picture = pictureOf(native.Get());
    info.width = picture.width;
    info.height = picture.height;
    UINT32 numerator = 0, denominator = 0;
    if (SUCCEEDED(MFGetAttributeRatio(native.Get(), MF_MT_FRAME_RATE, &numerator, &denominator)) && numerator > 0 &&
        denominator > 0) {
        info.frameRate = exactRate(numerator, denominator);
    }
    PROPVARIANT duration;
    PropVariantInit(&duration);
    if (SUCCEEDED(reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION,
                                                   &duration)) &&
        duration.vt == VT_UI8) {
        // Its length (100 ns units) times frames per second, rounded.
        info.frames = std::llround(static_cast<double>(duration.uhVal.QuadPart) * info.frameRate.numerator /
                                   (10'000'000.0 * info.frameRate.denominator));
    }
    PropVariantClear(&duration);
    GUID subtype{};
    if (SUCCEEDED(native->GetGUID(MF_MT_SUBTYPE, &subtype))) info.codec = codecOf(subtype, info.fourCC);

    ComPtr<IMFMediaType> nv12;
    hr = MFCreateMediaType(&nv12);
    if (SUCCEEDED(hr)) hr = nv12->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    if (SUCCEEDED(hr)) hr = nv12->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    if (SUCCEEDED(hr)) hr = reader->SetCurrentMediaType(VIDEO, nullptr, nv12.Get());
    if (FAILED(hr)) {
        error = mf::describe(hr, "the video can't be decoded here (" + info.fourCC + ")");
        return nullptr;
    }
    return std::make_unique<MfVideoReader>(std::move(started), std::move(reader), std::move(info));
}

} // namespace systems::leal::campello_video
