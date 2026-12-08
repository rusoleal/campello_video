// Windows: Media Foundation's sink writer, with the system's H.264 and HEVC
// encoders (hardware where there is one). MPEG-4 files only: Media
// Foundation has no QuickTime writer.

#include <campello_video/video_writer.hpp>

#include "media_foundation.hpp"

#include <mfreadwrite.h>
#include <mferror.h>
#include <initguid.h>  // the CODECAPI_ GUIDs below, defined here
#include <codecapi.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>

namespace systems::leal::campello_video {

namespace {

using mf::ComPtr;

/// Rec.709 tags, for the encoder's colour conversion and the file's.
void tagRec709(IMFMediaType* type) {
    type->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
    type->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
    type->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
    type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
}

/// Width, height, rate, square pixels, progressive.
HRESULT describeFrames(IMFMediaType* type, const VideoSettings& s) {
    HRESULT hr = type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    if (SUCCEEDED(hr)) hr = type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    if (SUCCEEDED(hr)) hr = MFSetAttributeSize(type, MF_MT_FRAME_SIZE, s.width, s.height);
    if (SUCCEEDED(hr)) {
        hr = MFSetAttributeRatio(type, MF_MT_FRAME_RATE, static_cast<UINT32>(s.frameRate.numerator),
                                 static_cast<UINT32>(s.frameRate.denominator));
    }
    if (SUCCEEDED(hr)) hr = MFSetAttributeRatio(type, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    return hr;
}

class MfVideoWriter final : public VideoWriter {
public:
    MfVideoWriter(std::unique_ptr<mf::Started> started, ComPtr<IMFSinkWriter> writer, DWORD stream,
                  const VideoSettings& settings)
        : started_(std::move(started)), writer_(std::move(writer)), stream_(stream), settings_(settings) {}

    ~MfVideoWriter() override {
        if (!finished_) finish();
        writer_.Reset();  // before Media Foundation stops
    }

    bool addFrame(const std::uint8_t* rgba, std::size_t bytesPerRow) override {
        if (finished_) return fail("the file is already finished");
        if (!error_.empty()) return false;
        if (rgba == nullptr) return fail("no pixels");
        const std::size_t width = settings_.width;
        const std::size_t height = settings_.height;
        if (bytesPerRow == 0) bytesPerRow = width * 4;
        if (bytesPerRow < width * 4) return fail("rows are shorter than the frame's width");

        // NV12, Rec.709 limited range: the luma plane, then Cb Cr pairs for
        // each 2x2 block (width and height are even), top row first.
        const auto size = static_cast<DWORD>(width * height * 3 / 2);
        ComPtr<IMFMediaBuffer> buffer;
        HRESULT hr = MFCreateMemoryBuffer(size, &buffer);
        if (FAILED(hr)) return fail(mf::describe(hr, "no memory for the frame"));
        BYTE* data = nullptr;
        hr = buffer->Lock(&data, nullptr, nullptr);
        if (FAILED(hr)) return fail(mf::describe(hr, "the frame's memory couldn't be written"));
        const mf::YCbCr rec709;
        BYTE* chroma = data + width * height;
        for (std::size_t y = 0; y < height; y += 2) {
            const std::uint8_t* rows[2] = {rgba + y * bytesPerRow, rgba + (y + 1) * bytesPerRow};
            for (std::size_t x = 0; x < width; x += 2) {
                double cb = 0.0, cr = 0.0;
                for (std::size_t dy = 0; dy < 2; ++dy) {
                    for (std::size_t dx = 0; dx < 2; ++dx) {
                        const std::uint8_t* p = rows[dy] + (x + dx) * 4;
                        const double luma = rec709.luma(p[0], p[1], p[2]);
                        data[(y + dy) * width + x + dx] = rec709.y(luma);
                        cb += p[2] - luma;
                        cr += p[0] - luma;
                    }
                }
                chroma[(y / 2) * width + x] = rec709.chroma(cb / 4.0, rec709.kb);
                chroma[(y / 2) * width + x + 1] = rec709.chroma(cr / 4.0, rec709.kr);
            }
        }
        buffer->Unlock();
        buffer->SetCurrentLength(size);

        ComPtr<IMFSample> sample;
        hr = MFCreateSample(&sample);
        if (SUCCEEDED(hr)) hr = sample->AddBuffer(buffer.Get());
        const std::int64_t start = mf::frameTime(frames_, settings_.frameRate);
        if (SUCCEEDED(hr)) hr = sample->SetSampleTime(start);
        if (SUCCEEDED(hr)) hr = sample->SetSampleDuration(mf::frameTime(frames_ + 1, settings_.frameRate) - start);
        if (FAILED(hr)) return fail(mf::describe(hr, "the frame couldn't be made"));
        hr = writer_->WriteSample(stream_, sample.Get());  // blocks while the encoder catches up
        if (FAILED(hr)) return fail(mf::describe(hr, "the encoder refused the frame"));
        ++frames_;
        return true;
    }

    bool finish() override {
        if (finished_) return false;
        finished_ = true;
        const HRESULT hr = writer_->Finalize();
        if (FAILED(hr)) return fail(mf::describe(hr, "the file couldn't be finished"));
        return error_.empty();
    }

    std::int64_t frames() const noexcept override { return frames_; }
    const std::string& error() const noexcept override { return error_; }
    const VideoSettings& settings() const noexcept override { return settings_; }

private:
    bool fail(std::string message) {
        if (error_.empty()) error_ = std::move(message);
        return false;
    }

    std::unique_ptr<mf::Started> started_;
    ComPtr<IMFSinkWriter> writer_;
    DWORD stream_;
    VideoSettings settings_;
    std::int64_t frames_ = 0;
    std::string error_;
    bool finished_ = false;
};

} // namespace

bool canWrite(Container container) noexcept { return container == Container::mp4; }

bool canEncode(Codec codec) noexcept {
    const auto format = mf::formatOf(codec);
    if (!format) return false;
    const mf::Started started;
    if (!started.ok()) return false;
    MFT_REGISTER_TYPE_INFO output{MFMediaType_Video, *format};
    IMFActivate** found = nullptr;
    UINT32 count = 0;
    const HRESULT hr = MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER,
                                 MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_ASYNCMFT | MFT_ENUM_FLAG_HARDWARE |
                                     MFT_ENUM_FLAG_SORTANDFILTER,
                                 nullptr, &output, &found, &count);
    for (UINT32 i = 0; i < count; ++i) found[i]->Release();
    CoTaskMemFree(found);
    return SUCCEEDED(hr) && count > 0;
}

std::unique_ptr<VideoWriter> VideoWriter::create(const std::string& path, const VideoSettings& settings,
                                                 std::string& error) {
    error = validate(settings);
    if (!error.empty()) return nullptr;
    if (!canEncode(settings.codec)) {
        error = "this device can't encode " + std::string(codecName(settings.codec));
        return nullptr;
    }
    if (!canWrite(settings.container)) {
        error = "QuickTime (.mov) files can't be written on Windows: use MPEG-4 (.mp4)";
        return nullptr;
    }
    auto started = std::make_unique<mf::Started>();
    if (!started->ok()) {
        error = "Media Foundation couldn't start";
        return nullptr;
    }
    const std::wstring file = mf::widePath(path);
    std::error_code ignored;
    std::filesystem::remove(std::filesystem::path(file), ignored);

    ComPtr<IMFAttributes> attributes;
    HRESULT hr = MFCreateAttributes(&attributes, 3);
    if (SUCCEEDED(hr)) hr = attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    if (SUCCEEDED(hr)) hr = attributes->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
    ComPtr<IMFSinkWriter> writer;
    if (SUCCEEDED(hr)) hr = MFCreateSinkWriterFromURL(file.c_str(), nullptr, attributes.Get(), &writer);
    if (FAILED(hr)) {
        error = mf::describe(hr, "the file couldn't be made");
        return nullptr;
    }

    // What the file holds.
    const double fps = settings.frameRate.fps();
    const double bits = settings.bitRate > 0 ? static_cast<double>(settings.bitRate)
                                             : static_cast<double>(settings.width) * settings.height * fps * 0.2;
    ComPtr<IMFMediaType> output;
    hr = MFCreateMediaType(&output);
    if (SUCCEEDED(hr)) hr = describeFrames(output.Get(), settings);
    if (SUCCEEDED(hr)) hr = output->SetGUID(MF_MT_SUBTYPE, *mf::formatOf(settings.codec));
    if (SUCCEEDED(hr)) {
        const double limit = static_cast<double>(std::numeric_limits<UINT32>::max());
        hr = output->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(std::clamp(bits, 1.0, limit)));
    }
    if (SUCCEEDED(hr) && settings.codec == Codec::h264) hr = output->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
    if (SUCCEEDED(hr)) tagRec709(output.Get());
    DWORD stream = 0;
    if (SUCCEEDED(hr)) hr = writer->AddStream(output.Get(), &stream);
    if (FAILED(hr)) {
        error = mf::describe(hr, "the file can't hold " + std::string(codecName(settings.codec)));
        return nullptr;
    }

    // What addFrame() makes: NV12, Rec.709 limited range, top row first.
    ComPtr<IMFMediaType> input;
    hr = MFCreateMediaType(&input);
    if (SUCCEEDED(hr)) hr = describeFrames(input.Get(), settings);
    if (SUCCEEDED(hr)) hr = input->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    if (SUCCEEDED(hr)) hr = input->SetUINT32(MF_MT_DEFAULT_STRIDE, settings.width);
    if (SUCCEEDED(hr)) tagRec709(input.Get());
    // A key frame at least every two seconds, as on Apple platforms.
    ComPtr<IMFAttributes> encoding;
    if (SUCCEEDED(hr)) hr = MFCreateAttributes(&encoding, 5);
    if (SUCCEEDED(hr)) {
        hr = encoding->SetUINT32(CODECAPI_AVEncMPVGOPSize, static_cast<UINT32>(std::max(1L, std::lround(fps * 2.0))));
    }
    // Rec.709 in the stream's colour description (VUI), for players, where
    // the encoder takes it (Microsoft's and Intel's ignore it: TODO.md).
    if (SUCCEEDED(hr)) {
        encoding->SetUINT32(CODECAPI_AVEncVideoOutputColorPrimaries, eAVEncVideoColorPrimaries_BT709);
        encoding->SetUINT32(CODECAPI_AVEncVideoOutputColorTransferFunction, eAVEncVideoColorTransferFunction_22_709);
        encoding->SetUINT32(CODECAPI_AVEncVideoOutputColorTransferMatrix, eAVEncVideoColorTransferMatrix_BT709);
        encoding->SetUINT32(CODECAPI_AVEncVideoOutputColorNominalRange, eAVEncVideoColorNominalRange_16_235);
    }
    if (SUCCEEDED(hr)) hr = writer->SetInputMediaType(stream, input.Get(), encoding.Get());
    if (FAILED(hr)) {
        error = mf::describe(hr, "the encoder doesn't take " + std::to_string(settings.width) + "x" +
                                     std::to_string(settings.height) + " frames at this rate");
        return nullptr;
    }
    hr = writer->BeginWriting();
    if (FAILED(hr)) {
        error = mf::describe(hr, "the file couldn't be started");
        return nullptr;
    }
    return std::make_unique<MfVideoWriter>(std::move(started), std::move(writer), stream, settings);
}

} // namespace systems::leal::campello_video
