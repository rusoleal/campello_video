# campello_video

Video files for C++20, through the platform's own encoders: **ProRes** (422 Proxy, LT, 422, HQ and 4444 with alpha), **H.264** and **HEVC**, and **QuickTime Animation** (lossless, with alpha) on every platform, written frame by frame from RGBA pixels and read back the same way.

Made for rendering: a renderer hands it frames in order, and it writes a QuickTime or MPEG-4 file that editing, compositing and grading tools take in directly, tagged Rec.709, at an exact frame rate (23.976 is 24000/1001), with an optional timecode track.

## 🚀 Part of the Campello Engine

This project is a module within the **Campello** ecosystem.

👉 Main repository: https://github.com/rusoleal/campello

Campello is a modular, composable game engine built as a collection of independent libraries.
Each module is designed to work standalone, but integrates seamlessly into the engine runtime.

## Platforms

| Platform | Writes | Reads | Backend |
|---|---|---|---|
| macOS, iOS | ProRes (all five), H.264, HEVC | anything AVFoundation decodes | AVFoundation + VideoToolbox |
| Windows | H.264, HEVC (MPEG-4 only; HEVC needs a GPU encoder or Microsoft's HEVC extension) | MPEG-4, QuickTime (what the system decodes; no timecode) | Media Foundation |
| Android 9 and later | H.264, HEVC (MPEG-4 only) | what the system decodes (no timecode) | MediaCodec + MediaMuxer |
| Linux, web | Animation | Animation | |
| Every platform | **Animation** (QuickTime, with alpha and timecode) | Animation (24- and 32-bit) | this library's own (`src/quicktime`) |

ProRes is encoded on Apple platforms only: Apple licenses ProRes encoding, and only its own encoder is official. `canEncode(codec)` says what this device encodes; elsewhere `VideoWriter::create()` returns null with the reason.

**Animation** ('rle ') is where there's no ProRes: lossless, with or without alpha, in a QuickTime file with a timecode track, written and read the same on every platform by this library's own code (no system encoder). After Effects, Premiere, DaVinci Resolve, Nuke and ffmpeg read it. Files are large (run-length coded, so flat graphics shrink and noise doesn't), and **current macOS can't decode it** (AVFoundation, QuickTime Player, Final Cut Pro): on a Mac, use ProRes.

## Writing

```cpp
#include <campello_video/campello_video.hpp>

using namespace systems::leal::campello_video;

VideoSettings settings;
settings.codec = Codec::proRes4444;      // with alpha, for compositing
settings.width = 1920;
settings.height = 1080;
settings.frameRate = {24000, 1001};      // 23.976, exact
settings.alpha = true;
settings.timecodeStart = 86400;          // 01:00:00:00 at 24 fps

std::string error;
auto writer = VideoWriter::create("take.mov", settings, error);
if (!writer) { /* error says why */ }
for (const auto& frame : frames) {       // RGBA8, straight alpha, top row first
    if (!writer->addFrame(frame.data())) break;   // writer->error()
}
writer->finish();
```

- Frames are RGBA, 8 bits per channel, **straight** (not premultiplied) alpha, top row first, in sRGB / Rec.709 colour. `addFrame(pixels, bytesPerRow)` takes padded rows.
- Width and height must be even. ProRes, Animation and timecode need a QuickTime file (`Container::mov`); H.264 and HEVC also go in `Container::mp4` (on Windows and Android, only there). `validate(settings)` gives the reason a setup can't be written, `canWrite(codec, container)` whether this platform writes it.
- H.264 and HEVC take an average `bitRate` (bits per second); 0 picks about 0.2 bits per pixel per frame, which is clean for graphics. ProRes has fixed rates per flavour.
- `addFrame()` blocks while the encoder catches up. A writer is used from one thread at a time.

## Reading

```cpp
auto reader = VideoReader::open("take.mov", error);
const VideoInfo& info = reader->info();  // size, frame rate, frames, codec, alpha, timecode
std::vector<std::uint8_t> rgba;
while (reader->readFrame(rgba)) { /* ... */ }
```

## Building

```bash
cmake -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

As a dependency:

```cmake
FetchContent_Declare(campello_video
    GIT_REPOSITORY https://github.com/rusoleal/campello_video.git
    GIT_TAG        v0.5.0)
FetchContent_MakeAvailable(campello_video)
target_link_libraries(my_app PRIVATE campello::video)
```

On Apple platforms the library compiles Objective-C++. A project that uses Objective-C++ itself should `enable_language(OBJCXX)` in its own top-level `CMakeLists.txt` before fetching it.

### Tests on Android

They run on a device or an emulator:

```bash
cmake -B build-android -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-28 -DANDROID_STL=c++_static
cmake --build build-android
adb push build-android/tests/campello_video_tests /data/local/tmp/
adb shell "TMPDIR=/data/local/tmp /data/local/tmp/campello_video_tests"
```

## License

MIT, see [LICENSE](LICENSE).
