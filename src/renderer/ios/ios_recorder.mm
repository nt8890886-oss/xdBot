#import <Accelerate/Accelerate.h>
#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>

#include "ios_recorder.hpp"
#include <chrono>

static double secondsSince(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
}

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
        waitTime = convertTime = appendTime = 0.0;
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

std::string IOSRecorder::writeFrame(std::vector<uint8_t> const& rgba, int repeat) {
    @autoreleasepool {
        auto impl = m_impl;
        if (!impl) return "Recorder is not initialized";

        size_t srcStride = static_cast<size_t>(impl->width) * 4;
        if (rgba.size() != srcStride * impl->height) return "Wrong frame size";

        for (int n = 0; n < repeat; ++n) {
        // Chờ bộ mã hóa sẵn sàng, tối đa khoảng 10 giây
        auto mark = std::chrono::steady_clock::now();
        for (int i = 0; !impl->input.readyForMoreMediaData; ++i) {
            if (impl->writer.status != AVAssetWriterStatusWriting)
                return describe(@"Writer stopped", impl->writer.error);
            if (i > 10000) return "Video encoder timed out";
            [NSThread sleepForTimeInterval:0.001];
        }

        waitTime += secondsSince(mark);
        mark = std::chrono::steady_clock::now();

        CVPixelBufferPoolRef pool = impl->adaptor.pixelBufferPool;
        CVPixelBufferRef buffer = nullptr;
        if (!pool || CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, pool, &buffer) != kCVReturnSuccess)
            return describe(@"Cannot allocate pixel buffer", impl->writer.error);

        CVPixelBufferLockBaseAddress(buffer, 0);
        auto dst = static_cast<uint8_t*>(CVPixelBufferGetBaseAddress(buffer));
        size_t dstStride = CVPixelBufferGetBytesPerRow(buffer);

        // Lật dọc và đổi RGBA sang BGRA bằng Accelerate (SIMD)
        const uint8_t order[4] = { 2, 1, 0, 3 };
        for (unsigned y = 0; y < impl->height; ++y) {
            vImage_Buffer in = { const_cast<uint8_t*>(rgba.data()) + (impl->height - 1 - y) * srcStride, 1, impl->width, srcStride };
            vImage_Buffer out = { dst + y * dstStride, 1, impl->width, dstStride };
            vImagePermuteChannels_ARGB8888(&in, &out, order, kvImageDoNotTile);
        }
        CVPixelBufferUnlockBaseAddress(buffer, 0);

        convertTime += secondsSince(mark);
        mark = std::chrono::steady_clock::now();

        CMTime time = CMTimeMake(impl->frames, static_cast<int32_t>(impl->fps));
        BOOL ok = [impl->adaptor appendPixelBuffer:buffer withPresentationTime:time];
        CVPixelBufferRelease(buffer);
        appendTime += secondsSince(mark);
        if (!ok) return describe(@"Cannot append frame", impl->writer.error);

        ++impl->frames;
        }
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

std::string IOSRecorder::addSong(std::string const& video, std::string const& song, double offset, float volume) {
    @autoreleasepool {
        NSString* videoPath = [NSString stringWithUTF8String:video.c_str()];
        NSURL* videoURL = [NSURL fileURLWithPath:videoPath];
        NSURL* songURL = [NSURL fileURLWithPath:[NSString stringWithUTF8String:song.c_str()]];
        NSURL* tempURL = [NSURL fileURLWithPath:[videoPath stringByAppendingString:@".audio.mp4"]];

        AVURLAsset* videoAsset = [AVURLAsset URLAssetWithURL:videoURL options:nil];
        AVURLAsset* songAsset = [AVURLAsset URLAssetWithURL:songURL options:nil];
        AVAssetTrack* videoTrack = [videoAsset tracksWithMediaType:AVMediaTypeVideo].firstObject;
        AVAssetTrack* songTrack = [songAsset tracksWithMediaType:AVMediaTypeAudio].firstObject;
        if (!videoTrack) return "Cannot read the rendered video";
        if (!songTrack) return "Cannot read the song (iOS does not support this audio format, e.g. OGG)";

        AVMutableComposition* mix = [AVMutableComposition composition];
        AVMutableCompositionTrack* outVideo = [mix addMutableTrackWithMediaType:AVMediaTypeVideo preferredTrackID:kCMPersistentTrackID_Invalid];
        AVMutableCompositionTrack* outAudio = [mix addMutableTrackWithMediaType:AVMediaTypeAudio preferredTrackID:kCMPersistentTrackID_Invalid];

        NSError* error = nil;
        CMTime length = videoAsset.duration;
        if (![outVideo insertTimeRange:CMTimeRangeMake(kCMTimeZero, length) ofTrack:videoTrack atTime:kCMTimeZero error:&error])
            return describe(@"Cannot add video", error);

        // offset âm: nhạc bắt đầu muộn hơn video
        CMTime from = CMTimeMakeWithSeconds(offset > 0 ? offset : 0, 44100);
        CMTime at = CMTimeMakeWithSeconds(offset < 0 ? -offset : 0, 44100);
        CMTime available = CMTimeSubtract(songAsset.duration, from);
        CMTime wanted = CMTimeSubtract(length, at);
        CMTime take = CMTimeMinimum(available, wanted);
        if (CMTimeCompare(take, kCMTimeZero) <= 0) return "Song is shorter than the start position";
        if (![outAudio insertTimeRange:CMTimeRangeMake(from, take) ofTrack:songTrack atTime:at error:&error])
            return describe(@"Cannot add song", error);

        // Passthrough: chép nguyên video, không mã hóa lại (âm lượng đã trộn sẵn)
        AVAssetExportSession* session = [[AVAssetExportSession alloc] initWithAsset:mix presetName:AVAssetExportPresetPassthrough];
        if (!session) return "Cannot create export session";
        [NSFileManager.defaultManager removeItemAtURL:tempURL error:nil];
        session.outputURL = tempURL;
        session.outputFileType = AVFileTypeMPEG4;

        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        [session exportAsynchronouslyWithCompletionHandler:^{
            dispatch_semaphore_signal(done);
        }];
        dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);

        if (session.status != AVAssetExportSessionStatusCompleted) {
            [NSFileManager.defaultManager removeItemAtURL:tempURL error:nil];
            return describe(@"Cannot export with audio", session.error);
        }

        // Thay video câm bằng video có nhạc
        if (![NSFileManager.defaultManager replaceItemAtURL:videoURL withItemAtURL:tempURL
                backupItemName:nil options:0 resultingItemURL:nil error:&error])
            return describe(@"Cannot replace video file", error);
        return "";
    }
}

#include <algorithm>
#include <cstdio>
#include <map>

// Đọc một tệp âm thanh thành PCM stereo 44,1 kHz
static std::string loadSound(std::string const& path, std::vector<float>& out) {
    NSError* error = nil;
    NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
    AVAudioFile* file = [[AVAudioFile alloc] initForReading:url error:&error];
    if (!file) return describe(@"Cannot read click sound", error);

    AVAudioPCMBuffer* input = [[AVAudioPCMBuffer alloc] initWithPCMFormat:file.processingFormat
        frameCapacity:(AVAudioFrameCount)file.length];
    if (!input || ![file readIntoBuffer:input error:&error]) return describe(@"Cannot decode click sound", error);

    AVAudioFormat* format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:44100 channels:2];
    AVAudioConverter* converter = [[AVAudioConverter alloc] initFromFormat:file.processingFormat toFormat:format];
    AVAudioFrameCount capacity = (AVAudioFrameCount)(file.length * 44100.0 / file.processingFormat.sampleRate) + 4096;
    AVAudioPCMBuffer* result = [[AVAudioPCMBuffer alloc] initWithPCMFormat:format frameCapacity:capacity];
    if (!converter || !result) return "Cannot convert click sound";

    __block BOOL sent = NO;
    AVAudioConverterOutputStatus status = [converter convertToBuffer:result error:&error
        withInputFromBlock:^AVAudioBuffer*(AVAudioPacketCount, AVAudioConverterInputStatus* state) {
            if (sent) {
                *state = AVAudioConverterInputStatus_EndOfStream;
                return nil;
            }
            sent = YES;
            *state = AVAudioConverterInputStatus_HaveData;
            return input;
        }];
    if (status == AVAudioConverterOutputStatus_Error) return describe(@"Cannot convert click sound", error);

    out.resize(static_cast<size_t>(result.frameLength) * 2);
    for (AVAudioFrameCount i = 0; i < result.frameLength; ++i) {
        out[i * 2] = result.floatChannelData[0][i];
        out[i * 2 + 1] = result.floatChannelData[1][i];
    }
    return "";
}

std::string IOSRecorder::mixClicks(std::string const& wav, std::vector<IOSClick> const& clicks, double duration) {
    @autoreleasepool {
        size_t total = static_cast<size_t>(duration * 44100.0);
        if (!total) return "Video is empty";
        std::vector<float> mix(total * 2, 0.f);
        std::map<std::string, std::vector<float>> sounds;

        for (auto const& click : clicks) {
            auto& sound = sounds[click.path];
            if (sound.empty()) {
                auto error = loadSound(click.path, sound);
                if (!error.empty()) return error;
            }
            size_t start = static_cast<size_t>(std::max(0.0, click.time) * 44100.0) * 2;
            for (size_t i = 0; i < sound.size() && start + i < mix.size(); ++i)
                mix[start + i] += sound[i] * click.gain;
        }

        NSError* error = nil;
        @autoreleasepool {
            NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:wav.c_str()]];
            NSDictionary* settings = @{
                AVFormatIDKey: @(kAudioFormatMPEG4AAC),
                AVSampleRateKey: @44100,
                AVNumberOfChannelsKey: @2,
                AVEncoderBitRateKey: @192000
            };
            AVAudioFile* file = [[AVAudioFile alloc] initForWriting:url settings:settings error:&error];
            if (!file) return describe(@"Cannot create click track", error);

            AVAudioFrameCount block = 44100;
            AVAudioPCMBuffer* buffer = [[AVAudioPCMBuffer alloc] initWithPCMFormat:file.processingFormat frameCapacity:block];
            if (!buffer) return "Cannot allocate audio buffer";
            for (size_t pos = 0; pos < total; pos += block) {
                buffer.frameLength = (AVAudioFrameCount)std::min<size_t>(block, total - pos);
                for (AVAudioFrameCount i = 0; i < buffer.frameLength; ++i) {
                    buffer.floatChannelData[0][i] = std::clamp(mix[(pos + i) * 2], -1.f, 1.f);
                    buffer.floatChannelData[1][i] = std::clamp(mix[(pos + i) * 2 + 1], -1.f, 1.f);
                }
                if (![file writeFromBuffer:buffer error:&error]) return describe(@"Cannot write click track", error);
            }
        }
        return "";
    }
}
