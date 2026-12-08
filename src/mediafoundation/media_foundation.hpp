#pragma once

// Windows: what the Media Foundation writer and reader share. COM and Media
// Foundation started for as long as an object lives, paths and errors.

#include <campello_video/video.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace systems::leal::campello_video::mf {

using Microsoft::WRL::ComPtr;

/// COM (joining the thread's apartment if it already has one) and Media
/// Foundation, started while it lives. Both count their starts.
class Started {
public:
    Started() noexcept {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        comStarted_ = SUCCEEDED(com);  // RPC_E_CHANGED_MODE: the thread's apartment is fine as it is
        ok_ = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    }
    ~Started() {
        if (ok_) MFShutdown();
        if (comStarted_) CoUninitialize();
    }
    Started(const Started&) = delete;
    Started& operator=(const Started&) = delete;

    [[nodiscard]] bool ok() const noexcept { return ok_; }

private:
    bool comStarted_ = false;
    bool ok_ = false;
};

/// A UTF-8 path as Windows wants it.
inline std::wstring widePath(const std::string& path) {
    if (path.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), out.data(), n);
    return out;
}

/// "<what> (0x8007000E: Not enough memory resources...)".
inline std::string describe(HRESULT hr, const std::string& what) {
    char code[16];
    snprintf(code, sizeof code, "0x%08lX", static_cast<unsigned long>(hr));
    std::string text = what + " (" + code;
    wchar_t* message = nullptr;
    const DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                       FORMAT_MESSAGE_IGNORE_INSERTS,
                                   nullptr, static_cast<DWORD>(hr), 0, reinterpret_cast<wchar_t*>(&message), 0, nullptr);
    if (n > 0 && message != nullptr) {
        std::wstring wide(message, n);
        while (!wide.empty() && (wide.back() == L'\n' || wide.back() == L'\r' || wide.back() == L' ')) wide.pop_back();
        const int bytes = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0,
                                              nullptr, nullptr);
        std::string utf8(static_cast<std::size_t>(bytes), '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), utf8.data(), bytes, nullptr, nullptr);
        text += ": " + utf8;
    }
    if (message != nullptr) LocalFree(message);
    return text + ")";
}

/// Frame `n`'s time in Media Foundation's units (100 ns), rounded.
inline std::int64_t frameTime(std::int64_t n, FrameRate rate) noexcept {
    const std::int64_t num = rate.numerator;
    return (n * 10'000'000 * rate.denominator + num / 2) / num;
}

/// The Media Foundation video format of a codec this backend encodes.
inline std::optional<GUID> formatOf(Codec codec) noexcept {
    switch (codec) {
        case Codec::h264: return MFVideoFormat_H264;
        case Codec::hevc: return MFVideoFormat_HEVC;
        default: return std::nullopt;  // ProRes: no encoder on Windows
    }
}

/// Y'CbCr <-> R'G'B' (8 bits). Done here rather than by Media Foundation's
/// converters, which pick Rec.601 or Rec.709 by frame size and ignore the
/// types' colour tags: a 1080p frame came back over-saturated.
struct YCbCr {
    double kr = 0.2126;  ///< Rec.709; Rec.601 is 0.299
    double kb = 0.0722;  ///< Rec.709; Rec.601 is 0.114
    bool fullRange = false;  ///< 0-255 rather than 16-235 (chroma 16-240)

    /// The coefficients and range a media type says, Rec.709 limited if it
    /// says nothing (what this library writes, and HD's default).
    static YCbCr of(IMFMediaType* type) noexcept {
        YCbCr c;
        UINT32 matrix = 0;
        if (SUCCEEDED(type->GetUINT32(MF_MT_YUV_MATRIX, &matrix)) && matrix == MFVideoTransferMatrix_BT601) {
            c.kr = 0.299;
            c.kb = 0.114;
        }
        UINT32 range = 0;
        c.fullRange = SUCCEEDED(type->GetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, &range)) && range == MFNominalRange_0_255;
        return c;
    }

    [[nodiscard]] static std::uint8_t byte(double v) noexcept {
        return static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, 255L));
    }

    /// Luma of an R'G'B' pixel, 0-255 before range scaling.
    [[nodiscard]] double luma(double r, double g, double b) const noexcept { return kr * r + (1.0 - kr - kb) * g + kb * b; }

    [[nodiscard]] std::uint8_t y(double luma) const noexcept {
        return byte(fullRange ? luma : 16.0 + luma * 219.0 / 255.0);
    }
    /// Cb from (B' - Y'), Cr from (R' - Y'), with `k` kb or kr.
    [[nodiscard]] std::uint8_t chroma(double difference, double k) const noexcept {
        const double scale = fullRange ? 1.0 : 224.0 / 255.0;
        return byte(128.0 + difference / (2.0 * (1.0 - k)) * scale);
    }

    /// R'G'B' (0-255) of a Y'CbCr sample.
    void rgb(std::uint8_t y8, std::uint8_t cb8, std::uint8_t cr8, std::uint8_t* out) const noexcept {
        const double yy = fullRange ? y8 : (y8 - 16.0) * 255.0 / 219.0;
        const double scale = fullRange ? 1.0 : 255.0 / 224.0;
        const double pb = (cb8 - 128.0) * scale;
        const double pr = (cr8 - 128.0) * scale;
        const double r = yy + 2.0 * (1.0 - kr) * pr;
        const double b = yy + 2.0 * (1.0 - kb) * pb;
        const double g = (yy - kr * r - kb * b) / (1.0 - kr - kb);
        out[0] = byte(r);
        out[1] = byte(g);
        out[2] = byte(b);
    }
};

} // namespace systems::leal::campello_video::mf
