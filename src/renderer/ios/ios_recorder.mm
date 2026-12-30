#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>

#include "ios_recorder.hpp"

struct IOSRecorder::Impl {
    AVAssetWriter* writer = nil;
    AVAssetWriterInput* input = nil;
    AVAssetWriterInputPixelBufferAdaptor* adaptor = nil;
    unsigned width = 0;
    unsigned height = 0;
    unsigned fps = 60;
    int64_t frames = 0;
};

static std::string describe(NSString* what, NSError* error) {
    NSString* text = error
        ? [NSString stringWithFormat:@"%@: %@ (%ld)", what, error.localizedDescription, (long)error.code]
        : what;
    return std::string(text.UTF8String);
}

IOSRecorder::~IOSRecorder() {
    this->cancel();
}

std::string IOSRecorder::init(std::string const& path, unsigned width, unsigned height, unsigned fps, int64_t bitrate) {
    @autoreleasepool {
        this->cancel();
        if (!width || !height || !fps) return "Invalid size or FPS";

        auto impl = new Impl();
        m_impl = impl;
        impl->width = width;
        impl->height = height;
        impl->fps = fps;

        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
        NSError* error = nil;
        impl->writer = [[AVAssetWriter alloc] initWithURL:url fileType:AVFileTypeMPEG4 error:&error];
        if (!impl->writer) {
            auto message = describe(@"Cannot create video file", error);
            this->cancel();
            return message;
        }

        NSDictionary* settings = @{
            AVVideoCodecKey: AVVideoCodecTypeH264,
            AVVideoWidthKey: @(width),
            AVVideoHeightKey: @(height),
            AVVideoCompressionPropertiesKey: @{
                AVVideoAverageBitRateKey: @(bitrate),
                AVVideoExpectedSourceFrameRateKey: @(fps)
            }
        };
        if (![impl->writer canApplyOutputSettings:settings forMediaType:AVMediaTypeVideo]) {
            this->cancel();
            return "This device cannot encode H.264 at the chosen size/bitrate";
        }

        impl->input = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:settings];
        impl->input.expectsMediaDataInRealTime = NO;

        NSDictionary* attributes = @{
            (id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA),
            (id)kCVPixelBufferWidthKey: @(width),
            (id)kCVPixelBufferHeightKey: @(height)
        };
        impl->adaptor = [AVAssetWriterInputPixelBufferAdaptor
            assetWriterInputPixelBufferAdaptorWithAssetWriterInput:impl->input
            sourcePixelBufferAttributes:attributes];

        if (![impl->writer canAddInput:impl->input]) {
            this->cancel();
            return "Cannot add video input";
        }
        [impl->writer addInput:impl->input];

        if (![impl->writer startWriting]) {
            auto message = describe(@"Cannot start writing", impl->writer.error);
            this->cancel();
            return message;
        }
        [impl->writer startSessionAtSourceTime:kCMTimeZero];
        return "";
    }
}

std::string IOSRecorder::writeFrame(std::vector<uint8_t> const& rgba) {
    @autoreleasepool {
        auto impl = m_impl;
        if (!impl) return "Recorder is not initialized";

        size_t srcStride = static_cast<size_t>(impl->width) * 4;
        if (rgba.size() != srcStride * impl->height) return "Wrong frame size";

        // Chờ bộ mã hóa sẵn sàng, tối đa khoảng 10 giây
        for (int i = 0; !impl->input.readyForMoreMediaData; ++i) {
            if (impl->writer.status != AVAssetWriterStatusWriting)
                return describe(@"Writer stopped", impl->writer.error);
            if (i > 10000) return "Video encoder timed out";
            [NSThread sleepForTimeInterval:0.001];
        }

        CVPixelBufferPoolRef pool = impl->adaptor.pixelBufferPool;
        CVPixelBufferRef buffer = nullptr;
        if (!pool || CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, pool, &buffer) != kCVReturnSuccess)
            return describe(@"Cannot allocate pixel buffer", impl->writer.error);

        CVPixelBufferLockBaseAddress(buffer, 0);
        auto dst = static_cast<uint8_t*>(CVPixelBufferGetBaseAddress(buffer));
        size_t dstStride = CVPixelBufferGetBytesPerRow(buffer);

        // Lật dọc và đổi RGBA sang BGRA
        for (unsigned y = 0; y < impl->height; ++y) {
            uint8_t const* in = rgba.data() + (impl->height - 1 - y) * srcStride;
            uint8_t* out = dst + y * dstStride;
            for (unsigned x = 0; x < impl->width; ++x, in += 4, out += 4) {
                out[0] = in[2];
                out[1] = in[1];
                out[2] = in[0];
                out[3] = 255;
            }
        }
        CVPixelBufferUnlockBaseAddress(buffer, 0);

        CMTime time = CMTimeMake(impl->frames, static_cast<int32_t>(impl->fps));
        BOOL ok = [impl->adaptor appendPixelBuffer:buffer withPresentationTime:time];
        CVPixelBufferRelease(buffer);
        if (!ok) return describe(@"Cannot append frame", impl->writer.error);

        ++impl->frames;
        return "";
    }
}

std::string IOSRecorder::finish() {
    @autoreleasepool {
        auto impl = m_impl;
        if (!impl) return "Recorder is not initialized";
        if (impl->frames == 0) {
            this->cancel();
            return "No frames were captured";
        }

        [impl->input markAsFinished];
        [impl->writer endSessionAtSourceTime:CMTimeMake(impl->frames, static_cast<int32_t>(impl->fps))];

        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        [impl->writer finishWritingWithCompletionHandler:^{
            dispatch_semaphore_signal(done);
        }];
        dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);

        std::string message;
        if (impl->writer.status != AVAssetWriterStatusCompleted)
            message = describe(@"Cannot finish video", impl->writer.error);

        delete impl;
        m_impl = nullptr;
        return message;
    }
}

void IOSRecorder::cancel() {
    @autoreleasepool {
        if (!m_impl) return;
        if (m_impl->writer.status == AVAssetWriterStatusWriting)
            [m_impl->writer cancelWriting];
        delete m_impl;
        m_impl = nullptr;
    }
}
