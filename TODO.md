# TODO

## Backends
- [x] Apple (macOS, iOS): AVFoundation + VideoToolbox: ProRes, H.264, HEVC; reading
- [x] Windows: Media Foundation (`IMFSinkWriter`): H.264 and HEVC to MP4, hardware where there is some; reading with `IMFSourceReader`
- [ ] Windows: a colour description (Rec.709) in the stream's VUI. Microsoft's software encoder and Intel's ignore `CODECAPI_AVEncVideoOutputColor*`, so files carry none and players guess from the size (Rec.709 at HD, maybe Rec.601 below): write it into the SPS ourselves
- [x] QuickTime files with timecode, and an alpha-capable codec, on every platform: QuickTime Animation, written and read by this library (`src/quicktime`, 0.5.0)
- [ ] Windows: `canEncode(Codec::hevc)` can be true with no HEVC decoder (an Intel GPU encodes, but reading needs Microsoft's HEVC extension): the HEVC round trip fails on such a machine (Intel Iris 550, 2026-12-19). Say so in `open()`'s error, and skip the read in the test when there's no decoder
- [ ] Windows: H.264 and HEVC in QuickTime files (with timecode): Media Foundation's encoders into this library's own QuickTime writer
- [ ] Animation: delta frames when writing (only the lines that changed), for smaller files of mostly still graphics
- [ ] Linux: an optional FFmpeg backend (LGPL, dynamically linked): H.264 / HEVC, DNxHR for an alpha-capable editing codec
- [x] Android: MediaCodec + MediaMuxer: H.264 and HEVC to MP4, hardware where there is some; reading with MediaExtractor
- [ ] Android: frames from a GPU surface (`AMediaCodec_createInputSurface`), no readback

## Writing
- [ ] Zero copy on Apple platforms: frames drawn straight into IOSurface-backed `CVPixelBuffer`s (campello_gpu's external images), no readback
- [ ] 16-bit and float input (RGBA16 / RGBA16F) for ProRes 4444 XQ and HDR
- [ ] ProRes 4444 XQ
- [x] Drop-frame timecode (29.97 / 59.94)
- [ ] Audio tracks
- [ ] HEVC with alpha (Apple)
- [ ] Colour tags other than Rec.709 (P3, Rec.2020, PQ / HLG)

## Reading
- [ ] Seeking to a frame
- [ ] Frames as GPU textures
