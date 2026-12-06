# Changelog

All notable changes to campello_video are documented here.

## [Unreleased]

## [0.1.0] - 2026-12-06

### Added
- **`VideoWriter`**: writes a video frame by frame from RGBA8 pixels (straight alpha, top row first, optional row padding). Codecs: ProRes 422 Proxy, LT, 422, HQ, ProRes 4444 with alpha, H.264 (High profile) and HEVC, in QuickTime (`.mov`) or, for H.264 and HEVC, MPEG-4 (`.mp4`). Exact rational frame rates (24000/1001), Rec.709 colour tags, an average bit rate for H.264 and HEVC, and an optional timecode track (QuickTime, one sample per frame).
- **`VideoReader`**: opens a file's first video track and decodes its frames in order to RGBA8, with `VideoInfo` (size, frame rate, frame count, codec and its four-character code, alpha, the timecode's start).
- `validate()`, `canEncode()`, `hasAlpha()`, `isProRes()`, `codecName()` / `codecFromName()`, `containerFromPath()`.
- Apple platforms (macOS, iOS): AVFoundation with VideoToolbox's encoders. Other platforms build and report that they can't encode or decode yet.
- Tests: settings everywhere; on macOS every codec round-trips 12 frames (ProRes within 3 RMSE, H.264 and HEVC within 6, alpha within 2), a half-transparent edge keeps its colour, the timecode reads back over 240 frames, H.264 in MP4, padded rows, errors.
