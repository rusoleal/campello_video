#pragma once

// Windows: what the Media Foundation writer and reader share. COM and Media
// Foundation started for as long as an object lives, paths and errors.

#include <campello_video/video.hpp>

#include "../pixels.hpp"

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

/// The coefficients and range a media type says, Rec.709 limited if it says
/// nothing. Converted here (pixels.hpp) rather than by Media Foundation's
/// converters, which pick Rec.601 or Rec.709 by frame size and ignore the
/// types' colour tags: a 1080p frame came back over-saturated.
inline YCbCr colourOf(IMFMediaType* type) noexcept {
    YCbCr c;
    UINT32 matrix = 0;
    if (SUCCEEDED(type->GetUINT32(MF_MT_YUV_MATRIX, &matrix)) && matrix == MFVideoTransferMatrix_BT601) c.useRec601();
    UINT32 range = 0;
    c.fullRange = SUCCEEDED(type->GetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, &range)) && range == MFNominalRange_0_255;
    return c;
}

} // namespace systems::leal::campello_video::mf
