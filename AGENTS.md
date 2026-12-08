# AGENTS.md

Guidance for agents working in this repository.

## What it is

campello_video writes and reads video files through each platform's own encoders and decoders. Public headers are in `inc/campello_video/`, everything in the `systems::leal::campello_video` namespace. Platform headers never appear in the public API.

- `src/video.cpp`: settings, validation and codec names, shared by every platform.
- `src/avfoundation/`: Apple platforms (Objective-C++ with ARC): `video_writer.mm` (AVAssetWriter), `video_reader.mm` (AVAssetReader), `fourcc.hpp`.
- `src/mediafoundation/`: Windows: `video_writer.cpp` (`IMFSinkWriter`, MPEG-4 only), `video_reader.cpp` (`IMFSourceReader`), `media_foundation.hpp` (start-up, errors, Rec.709 Y'CbCr conversion done here rather than by Media Foundation).
- `src/unsupported/`: every other platform, until it has a backend: `canEncode()` is false, `create()` / `open()` say why.

## Build and test

```bash
cmake -B build && cmake --build build && ctest --test-dir build --output-on-failure
```

`tests/settings_test.cpp` runs everywhere. `tests/round_trip_test.cpp` encodes and decodes real files and skips each codec the platform can't encode; CI fails on macOS if any codec is skipped.

## Rules

- Work on a branch, open a pull request, merge after CI is green. Never commit to `main` directly.
- Never tag a release before CI is green on the release commit.
- Every change updates `CHANGELOG.md` (Unreleased) and, when it finishes or adds work, `TODO.md`.
- Frames in and out are RGBA8, straight alpha, top row first: keep one pixel contract for every backend.
- A backend change comes with round-trip tests that read back what was written.
- Version bumps: `project(... VERSION x.y.z)` in `CMakeLists.txt`, the CHANGELOG heading and the README's `GIT_TAG` example together.
