// Apple platforms: AVAssetReader (ARC).

#include <campello_video/video_reader.hpp>
#include "../native.hpp"

#include "fourcc.hpp"

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>

#include <cmath>
#include <cstring>
#include <numeric>

// The synchronous asset properties are deprecated in favour of async loads;
// a reader of a local file waits for them anyway.
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

namespace systems::leal::campello_video {

namespace {

std::string fourCCText(FourCharCode code) {
    std::string text(4, ' ');
    for (int i = 0; i < 4; ++i) text[static_cast<std::size_t>(i)] = static_cast<char>((code >> (24 - 8 * i)) & 0xFF);
    return text;
}

/// The timecode track's first frame count, if the file has one, and whether
/// it counts in drop-frame.
std::optional<std::int64_t> timecodeStartOf(AVAsset* asset, bool& dropFrame) {
    dropFrame = false;
    AVAssetTrack* track = [asset tracksWithMediaType:AVMediaTypeTimecode].firstObject;
    if (track == nil) return std::nullopt;
    NSError* error = nil;
    AVAssetReader* reader = [[AVAssetReader alloc] initWithAsset:asset error:&error];
    if (reader == nil) return std::nullopt;
    AVAssetReaderTrackOutput* output = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:track outputSettings:nil];
    if (![reader canAddOutput:output]) return std::nullopt;
    [reader addOutput:output];
    if (![reader startReading]) return std::nullopt;
    std::optional<std::int64_t> start;
    // The first buffers can be markers without data: the first with some.
    CMSampleBufferRef sample = [output copyNextSampleBuffer];
    for (int skipped = 0; sample != nullptr && CMSampleBufferGetNumSamples(sample) == 0 && skipped < 8; ++skipped) {
        CFRelease(sample);
        sample = [output copyNextSampleBuffer];
    }
    if (sample != nullptr) {
        CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription(sample);
        CMBlockBufferRef block = CMSampleBufferGetDataBuffer(sample);
        const FourCharCode type = format != nullptr ? CMFormatDescriptionGetMediaSubType(format) : 0;
        if (format != nullptr) dropFrame = (CMTimeCodeFormatDescriptionGetTimeCodeFlags(format) & kCMTimeCodeFlag_DropFrame) != 0;
        if (block != nullptr && type == kCMTimeCodeFormatType_TimeCode32) {
            std::uint32_t value = 0;
            if (CMBlockBufferCopyDataBytes(block, 0, sizeof value, &value) == kCMBlockBufferNoErr) {
                start = static_cast<std::int32_t>(CFSwapInt32BigToHost(value));
            }
        } else if (block != nullptr && type == kCMTimeCodeFormatType_TimeCode64) {
            std::uint64_t value = 0;
            if (CMBlockBufferCopyDataBytes(block, 0, sizeof value, &value) == kCMBlockBufferNoErr) {
                start = static_cast<std::int64_t>(CFSwapInt64BigToHost(value));
            }
        }
        CFRelease(sample);
    }
    [reader cancelReading];
    return start;
}

class AvVideoReader final : public VideoReader {
public:
    AvVideoReader(AVAssetReader* reader, AVAssetReaderTrackOutput* output, VideoInfo info)
        : reader_(reader), output_(output), info_(std::move(info)) {}

    ~AvVideoReader() override { [reader_ cancelReading]; }

    const VideoInfo& info() const noexcept override { return info_; }
    const std::string& error() const noexcept override { return error_; }

    bool readFrame(std::vector<std::uint8_t>& rgba) override {
        @autoreleasepool {
            CMSampleBufferRef sample = [output_ copyNextSampleBuffer];
            if (sample == nullptr) {
                if (reader_.status == AVAssetReaderStatusFailed && error_.empty()) {
                    error_ = reader_.error.localizedDescription.UTF8String;
                }
                return false;
            }
            CVImageBufferRef image = CMSampleBufferGetImageBuffer(sample);
            if (image == nullptr) {
                CFRelease(sample);
                error_ = "a sample without a picture";
                return false;
            }
            CVPixelBufferLockBaseAddress(image, kCVPixelBufferLock_ReadOnly);
            const std::size_t width = CVPixelBufferGetWidth(image);
            const std::size_t height = CVPixelBufferGetHeight(image);
            const std::size_t stride = CVPixelBufferGetBytesPerRow(image);
            const auto* base = static_cast<const std::uint8_t*>(CVPixelBufferGetBaseAddress(image));
            rgba.resize(width * height * 4);
            for (std::size_t y = 0; y < height; ++y) {
                const std::uint8_t* src = base + y * stride;
                std::uint8_t* dst = rgba.data() + y * width * 4;
                for (std::size_t x = 0; x < width; ++x) {  // BGRA -> RGBA
                    dst[x * 4 + 0] = src[x * 4 + 2];
                    dst[x * 4 + 1] = src[x * 4 + 1];
                    dst[x * 4 + 2] = src[x * 4 + 0];
                    dst[x * 4 + 3] = info_.alpha ? src[x * 4 + 3] : 255;
                }
            }
            CVPixelBufferUnlockBaseAddress(image, kCVPixelBufferLock_ReadOnly);
            CFRelease(sample);
            return true;
        }
    }

private:
    AVAssetReader* reader_;
    AVAssetReaderTrackOutput* output_;
    VideoInfo info_;
    std::string error_;
};

} // namespace

std::unique_ptr<VideoReader> detail::openNativeReader(const std::string& path, std::string& error) {
    @autoreleasepool {
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
        if (![[NSFileManager defaultManager] fileExistsAtPath:url.path]) {
            error = "no file " + path;
            return nullptr;
        }
        AVURLAsset* asset = [AVURLAsset URLAssetWithURL:url options:@{AVURLAssetPreferPreciseDurationAndTimingKey : @YES}];
        AVAssetTrack* track = [asset tracksWithMediaType:AVMediaTypeVideo].firstObject;
        if (track == nil) {
            error = "no video in " + path;
            return nullptr;
        }

        VideoInfo info;
        info.width = static_cast<std::uint32_t>(std::lround(track.naturalSize.width));
        info.height = static_cast<std::uint32_t>(std::lround(track.naturalSize.height));
        const CMTime frame = track.minFrameDuration;
        if (CMTIME_IS_VALID(frame) && frame.value > 0) {
            // A frame lasts value/timescale seconds: timescale/value per second.
            const std::int64_t g = std::gcd(static_cast<std::int64_t>(frame.timescale), frame.value);
            info.frameRate = FrameRate{static_cast<std::int32_t>(frame.timescale / g), static_cast<std::int32_t>(frame.value / g)};
        } else if (track.nominalFrameRate > 0.0f) {
            info.frameRate = FrameRate{static_cast<std::int32_t>(std::lround(track.nominalFrameRate * 1000.0f)), 1000};
        }
        const CMTime duration = track.timeRange.duration;
        if (CMTIME_IS_VALID(duration) && duration.timescale > 0) {
            // duration seconds x frames per second, rounded.
            const double frames = static_cast<double>(duration.value) * info.frameRate.numerator /
                                  (static_cast<double>(duration.timescale) * info.frameRate.denominator);
            info.frames = std::llround(frames);
        }
        if (auto format = static_cast<CMFormatDescriptionRef>((__bridge CFTypeRef)track.formatDescriptions.firstObject)) {
            const FourCharCode code = CMFormatDescriptionGetMediaSubType(format);
            info.fourCC = fourCCText(code);
            info.codec = codecOf(code);
            if (auto depth = static_cast<CFNumberRef>(
                    CMFormatDescriptionGetExtension(format, kCMFormatDescriptionExtension_Depth))) {
                int bits = 0;
                CFNumberGetValue(depth, kCFNumberIntType, &bits);
                info.alpha = bits == 32;
            }
        }
        info.timecodeStart = timecodeStartOf(asset, info.dropFrame);

        NSError* failure = nil;
        AVAssetReader* reader = [[AVAssetReader alloc] initWithAsset:asset error:&failure];
        if (reader == nil) {
            error = failure != nil ? failure.localizedDescription.UTF8String : "the file can't be read";
            return nullptr;
        }
        NSDictionary* pixels = @{(__bridge NSString*)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA)};
        AVAssetReaderTrackOutput* output = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:track
                                                                                      outputSettings:pixels];
        output.alwaysCopiesSampleData = NO;
        if (![reader canAddOutput:output]) {
            error = "the video can't be decoded here (" + info.fourCC + ")";
            return nullptr;
        }
        [reader addOutput:output];
        if (![reader startReading]) {
            error = reader.error != nil ? reader.error.localizedDescription.UTF8String : "the file can't be read";
            return nullptr;
        }
        return std::make_unique<AvVideoReader>(reader, output, std::move(info));
    }
}

} // namespace systems::leal::campello_video
