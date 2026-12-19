// Apple platforms: AVAssetWriter, with VideoToolbox's encoders (ARC).

#include <campello_video/video_writer.hpp>
#include "../native.hpp"

#include "fourcc.hpp"

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#import <VideoToolbox/VideoToolbox.h>

#include <chrono>
#include <cmath>
#include <thread>

namespace systems::leal::campello_video {

namespace {

NSString* avCodec(Codec codec) {
    switch (codec) {
        case Codec::proRes422Proxy: return AVVideoCodecTypeAppleProRes422Proxy;
        case Codec::proRes422LT: return AVVideoCodecTypeAppleProRes422LT;
        case Codec::proRes422: return AVVideoCodecTypeAppleProRes422;
        case Codec::proRes422HQ: return AVVideoCodecTypeAppleProRes422HQ;
        case Codec::proRes4444: return AVVideoCodecTypeAppleProRes4444;
        case Codec::h264: return AVVideoCodecTypeH264;
        case Codec::hevc: return AVVideoCodecTypeHEVC;
        case Codec::animation: break;  // src/quicktime writes it, never AVFoundation
    }
    return AVVideoCodecTypeH264;
}

std::string describe(NSError* error, const char* fallback) {
    if (error == nil) return fallback;
    std::string text = error.localizedDescription.UTF8String;
    if (NSString* reason = error.localizedFailureReason) text += std::string(" (") + reason.UTF8String + ")";
    return text;
}

/// Frame `n`'s time, exact: n frames of denominator/numerator seconds.
CMTime frameTime(std::int64_t n, FrameRate rate) {
    return CMTimeMake(n * rate.denominator, rate.numerator);
}

class AvVideoWriter final : public VideoWriter {
public:
    AvVideoWriter(AVAssetWriter* writer, AVAssetWriterInput* input, AVAssetWriterInputPixelBufferAdaptor* adaptor,
                  AVAssetWriterInput* timecode, CMFormatDescriptionRef timecodeFormat, const VideoSettings& settings)
        : writer_(writer), input_(input), adaptor_(adaptor), timecode_(timecode), timecodeFormat_(timecodeFormat),
          settings_(settings) {}

    ~AvVideoWriter() override {
        if (!finished_) finish();
        if (timecodeFormat_ != nullptr) CFRelease(timecodeFormat_);
    }

    bool addFrame(const std::uint8_t* rgba, std::size_t bytesPerRow) override {
        if (finished_) return fail("the file is already finished");
        if (!error_.empty()) return false;
        if (rgba == nullptr) return fail("no pixels");
        const std::size_t width = settings_.width;
        const std::size_t height = settings_.height;
        if (bytesPerRow == 0) bytesPerRow = width * 4;
        if (bytesPerRow < width * 4) return fail("rows are shorter than the frame's width");
        @autoreleasepool {
            while (!input_.readyForMoreMediaData) {
                if (writer_.status == AVAssetWriterStatusFailed) return fail(describe(writer_.error, "the encoder failed"));
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            CVPixelBufferRef buffer = nullptr;
            if (CVPixelBufferPoolCreatePixelBuffer(nullptr, adaptor_.pixelBufferPool, &buffer) != kCVReturnSuccess ||
                buffer == nullptr) {
                return fail(describe(writer_.error, "no pixel buffer for the frame"));
            }
            CVPixelBufferLockBaseAddress(buffer, 0);
            auto* base = static_cast<std::uint8_t*>(CVPixelBufferGetBaseAddress(buffer));
            const std::size_t stride = CVPixelBufferGetBytesPerRow(buffer);
            const bool alpha = settings_.alpha;
            for (std::size_t y = 0; y < height; ++y) {
                const std::uint8_t* src = rgba + y * bytesPerRow;
                std::uint8_t* dst = base + y * stride;
                for (std::size_t x = 0; x < width; ++x) {  // RGBA -> BGRA
                    dst[x * 4 + 0] = src[x * 4 + 2];
                    dst[x * 4 + 1] = src[x * 4 + 1];
                    dst[x * 4 + 2] = src[x * 4 + 0];
                    dst[x * 4 + 3] = alpha ? src[x * 4 + 3] : 255;
                }
            }
            CVPixelBufferUnlockBaseAddress(buffer, 0);
            // What the pixels are, so the encoder converts to Y'CbCr right.
            CVBufferSetAttachment(buffer, kCVImageBufferColorPrimariesKey, kCVImageBufferColorPrimaries_ITU_R_709_2,
                                  kCVAttachmentMode_ShouldPropagate);
            CVBufferSetAttachment(buffer, kCVImageBufferTransferFunctionKey, kCVImageBufferTransferFunction_ITU_R_709_2,
                                  kCVAttachmentMode_ShouldPropagate);
            CVBufferSetAttachment(buffer, kCVImageBufferYCbCrMatrixKey, kCVImageBufferYCbCrMatrix_ITU_R_709_2,
                                  kCVAttachmentMode_ShouldPropagate);
            const BOOL ok = [adaptor_ appendPixelBuffer:buffer withPresentationTime:frameTime(frames_, settings_.frameRate)];
            CVPixelBufferRelease(buffer);
            if (!ok) return fail(describe(writer_.error, "the encoder refused the frame"));
            // The writer interleaves its tracks: the timecode keeps pace.
            if (timecode_ != nil && !appendTimecode()) return false;
            ++frames_;
            return true;
        }
    }

    bool finish() override {
        if (finished_) return false;
        finished_ = true;
        @autoreleasepool {
            if (writer_.status != AVAssetWriterStatusWriting) {
                if (error_.empty()) error_ = describe(writer_.error, "the file wasn't being written");
                [writer_ cancelWriting];
                return false;
            }
            if (timecode_ != nil) [timecode_ markAsFinished];
            [input_ markAsFinished];
            [writer_ endSessionAtSourceTime:frameTime(frames_, settings_.frameRate)];
            dispatch_semaphore_t done = dispatch_semaphore_create(0);
            [writer_ finishWritingWithCompletionHandler:^{
                dispatch_semaphore_signal(done);
            }];
            dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
            if (writer_.status != AVAssetWriterStatusCompleted) {
                if (error_.empty()) error_ = describe(writer_.error, "the file couldn't be finished");
                return false;
            }
            return error_.empty();
        }
    }

    std::int64_t frames() const noexcept override { return frames_; }
    const std::string& error() const noexcept override { return error_; }
    const VideoSettings& settings() const noexcept override { return settings_; }

private:
    bool fail(std::string message) {
        if (error_.empty()) error_ = std::move(message);
        return false;
    }

    /// The timecode of frame frames_, one frame long: a sample per frame,
    /// as cameras write it.
    bool appendTimecode() {
        const auto start = static_cast<std::int32_t>(*settings_.timecodeStart + frames_);
        const std::uint32_t bigEndian = CFSwapInt32HostToBig(static_cast<std::uint32_t>(start));
        CMBlockBufferRef block = nullptr;
        if (CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault, nullptr, sizeof bigEndian, kCFAllocatorDefault,
                                               nullptr, 0, sizeof bigEndian, kCMBlockBufferAssureMemoryNowFlag,
                                               &block) != kCMBlockBufferNoErr) {
            return fail("no memory for the timecode");
        }
        CMBlockBufferReplaceDataBytes(&bigEndian, block, 0, sizeof bigEndian);
        CMSampleTimingInfo timing{};
        timing.duration = frameTime(1, settings_.frameRate);
        timing.presentationTimeStamp = frameTime(frames_, settings_.frameRate);
        timing.decodeTimeStamp = kCMTimeInvalid;
        const std::size_t size = sizeof bigEndian;
        CMSampleBufferRef sample = nullptr;
        const OSStatus made = CMSampleBufferCreate(kCFAllocatorDefault, block, true, nullptr, nullptr, timecodeFormat_, 1,
                                                   1, &timing, 1, &size, &sample);
        CFRelease(block);
        if (made != noErr || sample == nullptr) return fail("the timecode sample couldn't be made");
        while (!timecode_.readyForMoreMediaData) {
            if (writer_.status == AVAssetWriterStatusFailed) {
                CFRelease(sample);
                return fail(describe(writer_.error, "the encoder failed"));
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const BOOL ok = [timecode_ appendSampleBuffer:sample];
        CFRelease(sample);
        return ok ? true : fail(describe(writer_.error, "the timecode couldn't be written"));
    }

    AVAssetWriter* writer_;
    AVAssetWriterInput* input_;
    AVAssetWriterInputPixelBufferAdaptor* adaptor_;
    AVAssetWriterInput* timecode_;
    CMFormatDescriptionRef timecodeFormat_;
    VideoSettings settings_;
    std::int64_t frames_ = 0;
    std::string error_;
    bool finished_ = false;
};

} // namespace

bool detail::canWriteNative(Container) noexcept { return true; }

bool detail::canEncodeNative(Codec codec) noexcept {
    CFArrayRef list = nullptr;
    if (VTCopyVideoEncoderList(nullptr, &list) != noErr || list == nullptr) return false;
    const FourCharCode wanted = fourCC(codec);
    bool found = false;
    for (CFIndex i = 0, n = CFArrayGetCount(list); i < n && !found; ++i) {
        auto entry = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(list, i));
        auto type = static_cast<CFNumberRef>(CFDictionaryGetValue(entry, kVTVideoEncoderList_CodecType));
        SInt32 value = 0;
        if (type != nullptr && CFNumberGetValue(type, kCFNumberSInt32Type, &value)) {
            found = static_cast<FourCharCode>(value) == wanted;
        }
    }
    CFRelease(list);
    return found;
}

std::unique_ptr<VideoWriter> detail::createNativeWriter(const std::string& path, const VideoSettings& settings,
                                                 std::string& error) {
    error = validate(settings);
    if (!error.empty()) return nullptr;
    if (!canEncode(settings.codec)) {
        error = "this device can't encode " + std::string(codecName(settings.codec));
        return nullptr;
    }
    @autoreleasepool {
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
        [[NSFileManager defaultManager] removeItemAtURL:url error:nil];
        NSError* failure = nil;
        AVFileType type = settings.container == Container::mov ? AVFileTypeQuickTimeMovie : AVFileTypeMPEG4;
        AVAssetWriter* writer = [[AVAssetWriter alloc] initWithURL:url fileType:type error:&failure];
        if (writer == nil) {
            error = describe(failure, "the file couldn't be made");
            return nullptr;
        }
        writer.movieTimeScale = settings.frameRate.numerator;

        const double fps = settings.frameRate.fps();
        NSMutableDictionary* output = [@{
            AVVideoCodecKey : avCodec(settings.codec),
            AVVideoWidthKey : @(settings.width),
            AVVideoHeightKey : @(settings.height),
            AVVideoColorPropertiesKey : @{
                AVVideoColorPrimariesKey : AVVideoColorPrimaries_ITU_R_709_2,
                AVVideoTransferFunctionKey : AVVideoTransferFunction_ITU_R_709_2,
                AVVideoYCbCrMatrixKey : AVVideoYCbCrMatrix_ITU_R_709_2,
            },
        } mutableCopy];
        if (!isProRes(settings.codec)) {
            const double bits = settings.bitRate > 0
                                    ? static_cast<double>(settings.bitRate)
                                    : static_cast<double>(settings.width) * settings.height * fps * 0.2;
            NSMutableDictionary* compression = [@{
                AVVideoAverageBitRateKey : @(bits),
                AVVideoExpectedSourceFrameRateKey : @(fps),
                AVVideoMaxKeyFrameIntervalKey : @(std::max(1L, std::lround(fps * 2.0))),
            } mutableCopy];
            if (settings.codec == Codec::h264) compression[AVVideoProfileLevelKey] = AVVideoProfileLevelH264HighAutoLevel;
            output[AVVideoCompressionPropertiesKey] = compression;
        }
        AVAssetWriterInput* input = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo
                                                                       outputSettings:output];
        input.expectsMediaDataInRealTime = NO;
        input.mediaTimeScale = settings.frameRate.numerator;
        NSDictionary* pixels = @{
            (__bridge NSString*)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
            (__bridge NSString*)kCVPixelBufferWidthKey : @(settings.width),
            (__bridge NSString*)kCVPixelBufferHeightKey : @(settings.height),
        };
        AVAssetWriterInputPixelBufferAdaptor* adaptor =
            [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:input
                                                                             sourcePixelBufferAttributes:pixels];
        if (![writer canAddInput:input]) {
            error = std::string("the file can't hold ") + std::string(codecName(settings.codec));
            return nullptr;
        }
        [writer addInput:input];

        AVAssetWriterInput* timecode = nil;
        CMFormatDescriptionRef timecodeFormat = nullptr;
        if (settings.timecodeStart) {
            const auto quanta = static_cast<uint32_t>(std::lround(fps));
            if (CMTimeCodeFormatDescriptionCreate(kCFAllocatorDefault, kCMTimeCodeFormatType_TimeCode32,
                                                  frameTime(1, settings.frameRate), quanta,
                                                  kCMTimeCodeFlag_24HourMax |
                                                      (settings.dropFrame ? kCMTimeCodeFlag_DropFrame : 0),
                                                  nullptr, &timecodeFormat) != noErr) {
                error = "the timecode track couldn't be described";
                return nullptr;
            }
            timecode = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeTimecode
                                                          outputSettings:nil
                                                        sourceFormatHint:timecodeFormat];
            timecode.expectsMediaDataInRealTime = NO;
            if (![writer canAddInput:timecode]) {
                CFRelease(timecodeFormat);
                error = "the file can't hold a timecode track";
                return nullptr;
            }
            [writer addInput:timecode];
            [input addTrackAssociationWithTrackOfInput:timecode type:AVTrackAssociationTypeTimecode];
        }

        if (![writer startWriting]) {
            error = describe(writer.error, "the file couldn't be started");
            if (timecodeFormat != nullptr) CFRelease(timecodeFormat);
            return nullptr;
        }
        [writer startSessionAtSourceTime:kCMTimeZero];
        return std::make_unique<AvVideoWriter>(writer, input, adaptor, timecode, timecodeFormat, settings);
    }
}

} // namespace systems::leal::campello_video
