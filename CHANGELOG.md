# Changelog

All notable changes to campello_video are documented here.

## [Unreleased]

## [0.5.0] - 2026-12-19

### Added
- **QuickTime Animation** (`Codec::animation`, 'rle '): lossless, with alpha (32-bit) or without (24-bit), in a QuickTime file with a timecode track (drop-frame too). This library writes and reads it itself (`src/quicktime`: the codec, the movie index), so it's the same on every platform: Windows, Android and Linux get QuickTime files, alpha and timecode, which their system encoders don't give. Key frames only; the reader also takes delta frames. ffmpeg reads the files (pixels, rate and timecode checked); After Effects, Premiere, Resolve and Nuke read Animation. Current macOS has no Animation decoder: use ProRes there.
- `canWrite(codec, container)`: whether this platform writes that codec in that container.
- Tests: `RoundTrip.Animation*`, `EveryCodec` with Animation (exact), `AnimationCodec.*`, `QuickTimeMovie.*` (a file ffmpeg wrote, with delta frames).

### Changed
- `hasAlpha()` is also true for Animation; `validate()` takes alpha with Animation, and wants a QuickTime file for it.

## [0.4.0] - 2026-12-17

### Added
- **Android** (9 and later; MediaCodec and MediaMuxer, through the NDK): `VideoWriter` encodes H.264 and HEVC into MPEG-4 files with the device's encoder, or Android's software one for sizes it refuses; `VideoReader` decodes what the system can. Checked on a Galaxy Tab (Snapdragon): both codecs round-trip.
- Tests: `Pixels.*` (the shared conversion against the exact maths), `RoundTrip.ATallFrameOfAnOddSizeKeepsItsPlaces` (1356x1920: encoders pad its rows).

### Changed
- Windows: RGBA to Y'CbCr in fixed point (with NEON on ARM) instead of floating point, shared with Android.

## [0.3.0] - 2026-12-08

### Added
- **Windows** (Media Foundation): `VideoWriter` encodes H.264 and HEVC into MPEG-4 files through the system's encoders (hardware where there is one), and `VideoReader` decodes what the system can (H.264 and HEVC in MPEG-4 or QuickTime). Frames are converted between RGBA and Y'CbCr (Rec.709, limited range) here, not by Media Foundation, whose converters pick Rec.601 or Rec.709 by frame size: a 1080p frame came back over-saturated. Frame rates read back exact (MPEG-4 files store none: 10000000/417083 is 24000/1001). Timecode tracks aren't written or read there.
- `canWrite(Container)`: both containers on Apple platforms, MPEG-4 only on Windows.
- Tests: the round trips choose MPEG-4 where QuickTime can't be written; `RoundTrip.AnHdFrameKeepsItsColour` (1080p within 2 RMSE), `RoundTrip.QuickTimeIsRefusedWhereItCantBeWritten`; padded rows use H.264 where there is no ProRes.

## [0.2.0] - 2026-12-08

### Added
- **Drop-frame timecode tracks**: `VideoSettings::dropFrame` sets QuickTime's drop-frame flag on the timecode track, so editors label it 01:00:00;00 at 29.97 and 59.94 fps; `validate()` refuses it at other rates. `VideoInfo::dropFrame` reads it back. `timecodeStart` stays a frame count. Tests: `Settings.SaysWhatIsWrong` (the rates), `RoundTrip.ADropFrameTimecodeTrackReadsBackAsOne` (ffprobe reads its track as `01:00:00;00`).

## [0.1.0] - 2026-12-06

### Added
- **`VideoWriter`**: writes a video frame by frame from RGBA8 pixels (straight alpha, top row first, optional row padding). Codecs: ProRes 422 Proxy, LT, 422, HQ, ProRes 4444 with alpha, H.264 (High profile) and HEVC, in QuickTime (`.mov`) or, for H.264 and HEVC, MPEG-4 (`.mp4`). Exact rational frame rates (24000/1001), Rec.709 colour tags, an average bit rate for H.264 and HEVC, and an optional timecode track (QuickTime, one sample per frame).
- **`VideoReader`**: opens a file's first video track and decodes its frames in order to RGBA8, with `VideoInfo` (size, frame rate, frame count, codec and its four-character code, alpha, the timecode's start).
- `validate()`, `canEncode()`, `hasAlpha()`, `isProRes()`, `codecName()` / `codecFromName()`, `containerFromPath()`.
- Apple platforms (macOS, iOS): AVFoundation with VideoToolbox's encoders. Other platforms build and report that they can't encode or decode yet.
- Tests: settings everywhere; on macOS every codec round-trips 12 frames (ProRes within 3 RMSE, H.264 and HEVC within 6, alpha within 2), a half-transparent edge keeps its colour, the timecode reads back over 240 frames, H.264 in MP4, padded rows, errors.
