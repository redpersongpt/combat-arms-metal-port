// engine/sys/mac/bink_shim/movie_mac.mm - QuickTime movies on AVFoundation for the native binkw32
// (decision K5, WP-MEDIA): reader (the client) and writer (ca_movie_encode, tests). See movie_mac.h.
//
// Reader: one AVAssetReader for the pictures (32-bit BGRA, converted by VideoToolbox from the
// movie's YCbCr with its colour tags) and a separate one for the sound (16-bit interleaved PCM at
// the track's own rate), so the two never wait on each other. Frame numbers come from the
// presentation times: index = (pts - track start) / frame duration.
// Writer: AVAssetWriter, QuickTime file. The video track's time scale is the Bink frame rate's
// numerator and every frame lasts its divisor, so the converted movie keeps Bink's rate exactly
// (10000000/333333, 5000000/208333, ...). Pictures arrive as I420 (the planes Bink decodes to,
// BT.601 video range), are stored as NV12 pixel buffers tagged BT.601 and encoded to HEVC
// (fallback H.264) or ProRes 422; sound is 16-bit LPCM (lossless; AAC on request). Sound and
// pictures are interleaved by time: whichever input the writer is ready for gets fed.
#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>

#include "movie_mac.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <vector>

namespace {

void set_err(char *err, size_t n, const char *fmt, ...)
{
    if (!err || !n)
        return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

const char *ns_err(NSError *e)
{
    return e ? e.localizedDescription.UTF8String : "unknown error";
}

void fourcc(uint32_t v, char out[8])
{
    for (int i = 0; i < 4; ++i) {
        char c = (char)((v >> (24 - 8 * i)) & 0xFF);
        out[i] = (c >= 32 && c < 127) ? c : '?';
    }
    out[4] = 0;
}

// Blocking wrappers of the asynchronous loading API (the synchronous accessors are deprecated
// and warn when used on the main thread).
NSArray<AVAssetTrack *> *load_tracks(AVAsset *asset, AVMediaType type)
{
    __block NSArray<AVAssetTrack *> *result = nil;
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    [asset loadTracksWithMediaType:type completionHandler:^(NSArray<AVAssetTrack *> *tracks, NSError *) {
        result = tracks;
        dispatch_semaphore_signal(sem);
    }];
    dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
    return result ? result : @[];
}

void load_keys(id<AVAsynchronousKeyValueLoading> obj, NSArray<NSString *> *keys)
{
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    [obj loadValuesAsynchronouslyForKeys:keys completionHandler:^{
        dispatch_semaphore_signal(sem);
    }];
    dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
}

int64_t gcd64(int64_t a, int64_t b)
{
    while (b) { int64_t t = a % b; a = b; b = t; }
    return a < 0 ? -a : a;
}

} // namespace

// ================================================================================================
// reader
// ================================================================================================
struct LTMacMovie {
    AVURLAsset *asset = nil;
    AVAssetTrack *video = nil;
    AVAssetTrack *audio = nil;
    AVAssetReader *reader = nil;
    AVAssetReaderTrackOutput *output = nil;
    CMTime start = kCMTimeZero;      // video track start
    CMTime frameDur = kCMTimeInvalid;
    int64_t nextIndex = 0;           // frame the next sample buffer is expected to be
    bool ended = false;
    LTMacMovieInfo info = {};
};

static bool start_reader(LTMacMovie *m, uint32_t index)
{
    m->reader = nil;
    m->output = nil;
    m->ended = false;
    NSError *e = nil;
    AVAssetReader *r = [[AVAssetReader alloc] initWithAsset:m->asset error:&e];
    if (!r)
        return false;
    NSDictionary *settings = @{ (id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA) };
    AVAssetReaderTrackOutput *o = [[AVAssetReaderTrackOutput alloc] initWithTrack:m->video outputSettings:settings];
    o.alwaysCopiesSampleData = NO;
    if (![r canAddOutput:o])
        return false;
    [r addOutput:o];
    if (index > 0) {
        CMTime t = CMTimeAdd(m->start, CMTimeMultiply(m->frameDur, (int32_t)index));
        r.timeRange = CMTimeRangeMake(t, kCMTimePositiveInfinity);
    }
    if (![r startReading])
        return false;
    m->reader = r;
    m->output = o;
    m->nextIndex = index;
    return true;
}

static int64_t index_of(const LTMacMovie *m, CMTime pts)
{
    CMTime rel = CMTimeSubtract(pts, m->start);
    // round(rel / frameDur) in integers: rel.value * fd.timescale / (rel.timescale * fd.value)
    double v = CMTimeGetSeconds(rel) / CMTimeGetSeconds(m->frameDur);
    return (int64_t)llround(v);
}

extern "C" LTMacMovie *ltmac_movie_open(const char *path, LTMacMovieInfo *info, char *err, size_t errSize)
{
    @autoreleasepool {
        if (!path || !*path) {
            set_err(err, errSize, "no file name");
            return NULL;
        }
        NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
        if (!url || access(path, R_OK) != 0) {
            set_err(err, errSize, "%s: not found", path);
            return NULL;
        }
        AVURLAsset *asset = [AVURLAsset URLAssetWithURL:url options:@{ AVURLAssetPreferPreciseDurationAndTimingKey: @YES }];
        NSArray<AVAssetTrack *> *videos = load_tracks(asset, AVMediaTypeVideo);
        if (videos.count == 0) {
            set_err(err, errSize, "%s: no video track (not a movie AVFoundation can read)", path);
            return NULL;
        }
        LTMacMovie *m = new LTMacMovie();
        m->asset = asset;
        m->video = videos[0];
        load_keys(m->video, @[ @"naturalSize", @"minFrameDuration", @"timeRange", @"formatDescriptions", @"nominalFrameRate" ]);
        CGSize size = m->video.naturalSize;
        m->info.width = (uint32_t)lround(size.width);
        m->info.height = (uint32_t)lround(size.height);
        CMTimeRange range = m->video.timeRange;
        m->start = range.start;
        CMTime fd = m->video.minFrameDuration;
        if (!CMTIME_IS_VALID(fd) || fd.value <= 0) {
            float fps = m->video.nominalFrameRate;
            fd = CMTimeMake(1000, (int32_t)lround((fps > 0 ? fps : 30.0f) * 1000.0f));
        }
        m->frameDur = fd;
        // rate = timescale / value (Bink's FrameRate / FrameRateDiv when the movie came from
        // ca_movie_encode); reduced only when it would not fit
        int64_t num = fd.timescale, div = fd.value;
        if (num > 0x7FFFFFFF || div > 0x7FFFFFFF) {
            int64_t g = gcd64(num, div);
            num /= g; div /= g;
        }
        m->info.rateNum = (uint32_t)num;
        m->info.rateDiv = (uint32_t)div;
        // frame count: samples in the track (sample cursor), else duration / frame duration
        uint32_t frames = 0;
        if (m->video.canProvideSampleCursors) {
            AVSampleCursor *c = [m->video makeSampleCursorAtFirstSampleInDecodeOrder];
            if (c)
                frames = (uint32_t)([c stepInDecodeOrderByCount:INT32_MAX] + 1);
        }
        if (!frames)
            frames = (uint32_t)llround(CMTimeGetSeconds(range.duration) / CMTimeGetSeconds(fd));
        m->info.frames = frames;
        NSArray *fds = m->video.formatDescriptions;
        if (fds.count)
            fourcc(CMFormatDescriptionGetMediaSubType((__bridge CMFormatDescriptionRef)fds[0]), m->info.codec);

        NSArray<AVAssetTrack *> *audios = load_tracks(asset, AVMediaTypeAudio);
        m->info.audioTracks = (uint32_t)audios.count;
        if (audios.count) {
            m->audio = audios[0];
            load_keys(m->audio, @[ @"formatDescriptions" ]);
            NSArray *afds = m->audio.formatDescriptions;
            const AudioStreamBasicDescription *asbd =
                afds.count ? CMAudioFormatDescriptionGetStreamBasicDescription((__bridge CMAudioFormatDescriptionRef)afds[0]) : NULL;
            if (asbd && asbd->mSampleRate > 0) {
                m->info.audioRate = (uint32_t)lround(asbd->mSampleRate);
                m->info.audioChannels = asbd->mChannelsPerFrame >= 2 ? 2 : 1;
            } else {
                m->audio = nil;
                m->info.audioTracks = 0;
            }
        }
        if (!m->info.width || !m->info.height || !m->info.frames || !start_reader(m, 0)) {
            set_err(err, errSize, "%s: cannot decode the video track (%ux%u, %u frames)", path, m->info.width,
                    m->info.height, m->info.frames);
            delete m;
            return NULL;
        }
        if (info)
            *info = m->info;
        return m;
    }
}

extern "C" int ltmac_movie_decode_frame(LTMacMovie *m, uint32_t index, uint8_t *dst, size_t pitch)
{
    if (!m || !dst)
        return 0;
    @autoreleasepool {
        if (!m->reader || (int64_t)index < m->nextIndex || ((int64_t)index > m->nextIndex + 120)) {
            if (!start_reader(m, index))
                return 0;
        }
        for (;;) {
            if (m->ended)
                return 0;
            CMSampleBufferRef sb = [m->output copyNextSampleBuffer];
            if (!sb) {
                m->ended = true;
                return 0;
            }
            CVImageBufferRef img = CMSampleBufferGetImageBuffer(sb);
            if (!img) {
                CFRelease(sb);
                continue;
            }
            int64_t idx = index_of(m, CMSampleBufferGetPresentationTimeStamp(sb));
            m->nextIndex = idx + 1;
            if (idx < (int64_t)index) {
                CFRelease(sb);
                continue;
            }
            CVPixelBufferLockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
            const uint8_t *src = (const uint8_t *)CVPixelBufferGetBaseAddress(img);
            size_t srcPitch = CVPixelBufferGetBytesPerRow(img);
            size_t w = std::min<size_t>(CVPixelBufferGetWidth(img), m->info.width);
            size_t h = std::min<size_t>(CVPixelBufferGetHeight(img), m->info.height);
            for (size_t y = 0; y < h; ++y)
                memcpy(dst + y * pitch, src + y * srcPitch, w * 4);
            CVPixelBufferUnlockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
            CFRelease(sb);
            return 1;
        }
    }
}

extern "C" int16_t *ltmac_movie_read_audio(LTMacMovie *m, size_t *frames)
{
    if (frames)
        *frames = 0;
    if (!m || !m->audio)
        return NULL;
    @autoreleasepool {
        NSError *e = nil;
        AVAssetReader *r = [[AVAssetReader alloc] initWithAsset:m->asset error:&e];
        if (!r)
            return NULL;
        NSDictionary *settings = @{
            AVFormatIDKey: @(kAudioFormatLinearPCM),
            AVSampleRateKey: @(m->info.audioRate),
            AVNumberOfChannelsKey: @(m->info.audioChannels),
            AVLinearPCMBitDepthKey: @16,
            AVLinearPCMIsFloatKey: @NO,
            AVLinearPCMIsBigEndianKey: @NO,
            AVLinearPCMIsNonInterleaved: @NO,
        };
        AVAssetReaderTrackOutput *o = [[AVAssetReaderTrackOutput alloc] initWithTrack:m->audio outputSettings:settings];
        if (![r canAddOutput:o])
            return NULL;
        [r addOutput:o];
        if (![r startReading])
            return NULL;
        std::vector<int16_t> pcm;
        for (;;) {
            CMSampleBufferRef sb = [o copyNextSampleBuffer];
            if (!sb)
                break;
            CMBlockBufferRef bb = CMSampleBufferGetDataBuffer(sb);
            size_t len = bb ? CMBlockBufferGetDataLength(bb) : 0;
            if (len >= 2) {
                size_t old = pcm.size();
                pcm.resize(old + len / 2);
                CMBlockBufferCopyDataBytes(bb, 0, (len / 2) * 2, pcm.data() + old);
            }
            CFRelease(sb);
        }
        if (r.status == AVAssetReaderStatusFailed || pcm.empty())
            return NULL;
        size_t n = pcm.size() / m->info.audioChannels;
        int16_t *out = (int16_t *)malloc(n * m->info.audioChannels * sizeof(int16_t));
        if (!out)
            return NULL;
        memcpy(out, pcm.data(), n * m->info.audioChannels * sizeof(int16_t));
        if (frames)
            *frames = n;
        return out;
    }
}

extern "C" void ltmac_movie_close(LTMacMovie *m)
{
    if (!m)
        return;
    @autoreleasepool {
        if (m->reader && m->reader.status == AVAssetReaderStatusReading)
            [m->reader cancelReading];
        delete m;
    }
}

// ================================================================================================
// writer
// ================================================================================================
struct LTMacMovieWriter {
    AVAssetWriter *writer = nil;
    AVAssetWriterInput *vin = nil, *ain = nil;
    AVAssetWriterInputPixelBufferAdaptor *adaptor = nil;
    CMAudioFormatDescriptionRef afmt = NULL;
    LTMacMovieWriterParams p = {};
    uint32_t frames = 0;              // frames appended
    std::vector<int16_t> audio;       // queued sound (all of it; written as time allows)
    size_t audioDone = 0;             // frames of `audio` appended
    bool audioFinished = false;       // the sound track was marked finished (see pump)
    bool failed = false;
    char codec[8] = { 0 };
    char err[256] = { 0 };

    ~LTMacMovieWriter()
    {
        if (afmt)
            CFRelease(afmt);
    }
    CMTime frame_time(uint64_t i) const { return CMTimeMake((int64_t)(i * p.rateDiv), (int32_t)p.rateNum); }
    size_t audio_frames() const { return p.audioChannels ? audio.size() / p.audioChannels : 0; }
};

static bool append_audio_chunk(LTMacMovieWriter *w, size_t maxFrames)
{
    size_t n = std::min(maxFrames, w->audio_frames() - w->audioDone);
    if (!n)
        return true;
    size_t bytes = n * w->p.audioChannels * sizeof(int16_t);
    CMBlockBufferRef bb = NULL;
    if (CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault, NULL, bytes, kCFAllocatorDefault, NULL, 0, bytes,
                                           kCMBlockBufferAssureMemoryNowFlag, &bb) != noErr)
        return false;
    CMBlockBufferReplaceDataBytes(w->audio.data() + w->audioDone * w->p.audioChannels, bb, 0, bytes);
    CMSampleBufferRef sb = NULL;
    OSStatus st = CMAudioSampleBufferCreateReadyWithPacketDescriptions(
        kCFAllocatorDefault, bb, w->afmt, (CMItemCount)n, CMTimeMake((int64_t)w->audioDone, (int32_t)w->p.audioRate), NULL, &sb);
    CFRelease(bb);
    if (st != noErr || !sb)
        return false;
    BOOL ok = [w->ain appendSampleBuffer:sb];
    CFRelease(sb);
    if (!ok)
        return false;
    w->audioDone += n;
    return true;
}

// Feeds the inputs until the pending picture (if any) is appended and the sound has reached
// `audioUntil` frames: whichever input is ready gets data. AVAssetWriter interleaves the tracks
// itself and may hold the pictures back until it has sound for the time they cover (the video input
// stays not ready while the audio input is ready), so a blocked picture lets the sound run past
// `audioUntil`; once all queued sound is in and the writer still waits for more, the sound track is
// finished (later ltmac_movie_writer_add_audio calls are refused). Returns false when the writer
// failed or nothing moves for 60 s.
static bool pump(LTMacMovieWriter *w, CVPixelBufferRef pending, CMTime pendingTime, size_t audioUntil)
{
    const size_t kChunk = 4096;
    if (audioUntil > w->audio_frames())
        audioUntil = w->audio_frames();
    struct timespec t0;
    clock_gettime(CLOCK_UPTIME_RAW, &t0);
    for (;;) {
        bool needVideo = pending != NULL;
        bool haveAudio = w->ain && !w->audioFinished && w->audioDone < w->audio_frames();
        bool needAudio = haveAudio && w->audioDone < audioUntil;
        if (!needVideo && !needAudio)
            return true;
        if (w->writer.status == AVAssetWriterStatusFailed) {
            set_err(w->err, sizeof(w->err), "writer failed: %s", ns_err(w->writer.error));
            return false;
        }
        bool progressed = false;
        bool videoReady = needVideo && w->vin.readyForMoreMediaData;
        bool audioReady = w->ain && !w->audioFinished && w->ain.readyForMoreMediaData;
        if (videoReady) {
            if (![w->adaptor appendPixelBuffer:pending withPresentationTime:pendingTime]) {
                set_err(w->err, sizeof(w->err), "appending frame %u failed: %s", w->frames, ns_err(w->writer.error));
                return false;
            }
            pending = NULL;
            progressed = true;
        } else if (audioReady && (needAudio || (needVideo && haveAudio))) {
            size_t limit = needAudio ? audioUntil - w->audioDone : w->audio_frames() - w->audioDone;
            if (!append_audio_chunk(w, std::min(kChunk, limit))) {
                set_err(w->err, sizeof(w->err), "appending sound failed: %s", ns_err(w->writer.error));
                return false;
            }
            progressed = true;
        } else if (audioReady && needVideo && !haveAudio) {
            // the writer waits for sound past the end of what was queued: there is no more
            [w->ain markAsFinished];
            w->audioFinished = true;
            progressed = true;
        }
        if (progressed) {
            clock_gettime(CLOCK_UPTIME_RAW, &t0);
            continue;
        }
        usleep(1000);
        struct timespec t1;
        clock_gettime(CLOCK_UPTIME_RAW, &t1);
        if (t1.tv_sec - t0.tv_sec > 60) {
            set_err(w->err, sizeof(w->err), "writer stalled (no input ready for 60 s; %u frames, %zu/%zu sound frames)", w->frames,
                    w->audioDone, w->audio_frames());
            return false;
        }
    }
}

extern "C" LTMacMovieWriter *ltmac_movie_writer_open(const char *path, const LTMacMovieWriterParams *p, char *err, size_t errSize)
{
    @autoreleasepool {
        if (!path || !p || !p->width || !p->height || !p->rateNum || !p->rateDiv || p->rateNum > 0x7FFFFFFF ||
            (p->audioRate && (p->audioChannels < 1 || p->audioChannels > 2))) {
            set_err(err, errSize, "bad movie parameters");
            return NULL;
        }
        unlink(path);
        NSError *e = nil;
        NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
        AVAssetWriter *writer = [[AVAssetWriter alloc] initWithURL:url fileType:AVFileTypeQuickTimeMovie error:&e];
        if (!writer) {
            set_err(err, errSize, "%s: %s", path, ns_err(e));
            return NULL;
        }
        LTMacMovieWriter *w = new LTMacMovieWriter();
        w->writer = writer;
        w->p = *p;
        double fps = (double)p->rateNum / p->rateDiv;
        float q = p->quality > 0.0f && p->quality <= 1.0f ? p->quality : 0.85f;

        // Bink's planes are BT.601 (SMPTE 170M) video range
        NSDictionary *color = @{
            AVVideoColorPrimariesKey: AVVideoColorPrimaries_SMPTE_C,
            AVVideoTransferFunctionKey: AVVideoTransferFunction_ITU_R_709_2,
            AVVideoYCbCrMatrixKey: AVVideoYCbCrMatrix_ITU_R_601_4,
        };
        NSDictionary *settings = nil;
        int codecs[3] = { p->codec, p->codec == LTMAC_MOVIE_HEVC ? LTMAC_MOVIE_H264 : -1, -1 };
        for (int k = 0; k < 3 && codecs[k] >= 0; ++k) {
            NSMutableDictionary *s = [@{
                AVVideoWidthKey: @(p->width),
                AVVideoHeightKey: @(p->height),
                AVVideoColorPropertiesKey: color,
            } mutableCopy];
            if (codecs[k] == LTMAC_MOVIE_PRORES) {
                s[AVVideoCodecKey] = AVVideoCodecTypeAppleProRes422;
            } else {
                s[AVVideoCodecKey] = codecs[k] == LTMAC_MOVIE_HEVC ? AVVideoCodecTypeHEVC : AVVideoCodecTypeH264;
                s[AVVideoCompressionPropertiesKey] = @{
                    AVVideoQualityKey: @(q),
                    AVVideoExpectedSourceFrameRateKey: @(fps),
                    AVVideoMaxKeyFrameIntervalKey: @((int)lround(fps)),   // one key frame a second (BinkGoto)
                };
            }
            if ([writer canApplyOutputSettings:s forMediaType:AVMediaTypeVideo]) {
                settings = s;
                break;
            }
        }
        if (!settings) {
            set_err(err, errSize, "no usable video encoder (HEVC/H.264/ProRes) for %ux%u", p->width, p->height);
            delete w;
            return NULL;
        }
        w->vin = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:settings];
        w->vin.expectsMediaDataInRealTime = NO;
        w->vin.mediaTimeScale = (CMTimeScale)p->rateNum;   // frame durations stay exact
        NSDictionary *pbAttrs = @{
            (id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange),
            (id)kCVPixelBufferWidthKey: @(p->width),
            (id)kCVPixelBufferHeightKey: @(p->height),
        };
        w->adaptor = [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:w->vin
                                                                                  sourcePixelBufferAttributes:pbAttrs];
        if (![writer canAddInput:w->vin]) {
            set_err(err, errSize, "cannot add the video track");
            delete w;
            return NULL;
        }
        [writer addInput:w->vin];

        if (p->audioRate) {
            AudioChannelLayout layout = {};
            layout.mChannelLayoutTag = p->audioChannels == 2 ? kAudioChannelLayoutTag_Stereo : kAudioChannelLayoutTag_Mono;
            NSData *layoutData = [NSData dataWithBytes:&layout length:sizeof(layout)];
            NSDictionary *as;
            if (p->aac)
                as = @{
                    AVFormatIDKey: @(kAudioFormatMPEG4AAC),
                    AVSampleRateKey: @(p->audioRate),
                    AVNumberOfChannelsKey: @(p->audioChannels),
                    AVEncoderBitRateKey: @(p->audioChannels == 2 ? 192000 : 96000),
                    AVChannelLayoutKey: layoutData,
                };
            else
                as = @{
                    AVFormatIDKey: @(kAudioFormatLinearPCM),
                    AVSampleRateKey: @(p->audioRate),
                    AVNumberOfChannelsKey: @(p->audioChannels),
                    AVLinearPCMBitDepthKey: @16,
                    AVLinearPCMIsFloatKey: @NO,
                    AVLinearPCMIsBigEndianKey: @NO,
                    AVLinearPCMIsNonInterleaved: @NO,
                    AVChannelLayoutKey: layoutData,
                };
            w->ain = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeAudio outputSettings:as];
            w->ain.expectsMediaDataInRealTime = NO;
            if (![writer canAddInput:w->ain]) {
                set_err(err, errSize, "cannot add the sound track (%u Hz, %u ch)", p->audioRate, p->audioChannels);
                delete w;
                return NULL;
            }
            [writer addInput:w->ain];
            AudioStreamBasicDescription asbd = {};
            asbd.mSampleRate = p->audioRate;
            asbd.mFormatID = kAudioFormatLinearPCM;
            asbd.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
            asbd.mBitsPerChannel = 16;
            asbd.mChannelsPerFrame = p->audioChannels;
            asbd.mFramesPerPacket = 1;
            asbd.mBytesPerFrame = asbd.mBytesPerPacket = 2 * p->audioChannels;
            if (CMAudioFormatDescriptionCreate(kCFAllocatorDefault, &asbd, sizeof(layout), &layout, 0, NULL, NULL, &w->afmt) != noErr) {
                set_err(err, errSize, "cannot describe the sound format");
                delete w;
                return NULL;
            }
        }
        if (![writer startWriting]) {
            set_err(err, errSize, "%s: %s", path, ns_err(writer.error));
            delete w;
            return NULL;
        }
        [writer startSessionAtSourceTime:kCMTimeZero];
        NSString *codecKey = settings[AVVideoCodecKey];
        snprintf(w->codec, sizeof(w->codec), "%s", [codecKey isEqual:AVVideoCodecTypeHEVC] ? "hvc1" :
                 [codecKey isEqual:AVVideoCodecTypeH264] ? "avc1" : "apcn");
        return w;
    }
}

extern "C" int ltmac_movie_writer_add_audio(LTMacMovieWriter *w, const int16_t *pcm, size_t frames)
{
    if (!w || !w->ain || !pcm || w->failed || w->audioFinished)
        return 0;
    w->audio.insert(w->audio.end(), pcm, pcm + frames * w->p.audioChannels);
    return 1;
}

extern "C" int ltmac_movie_writer_add_frame_i420(LTMacMovieWriter *w, const uint8_t *y, const uint8_t *u, const uint8_t *v)
{
    if (!w || w->failed || !y || !u || !v)
        return 0;
    @autoreleasepool {
        CVPixelBufferPoolRef pool = w->adaptor.pixelBufferPool;
        CVPixelBufferRef pb = NULL;
        if (!pool || CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, pool, &pb) != kCVReturnSuccess || !pb) {
            set_err(w->err, sizeof(w->err), "no pixel buffer for frame %u (%s)", w->frames, ns_err(w->writer.error));
            w->failed = true;
            return 0;
        }
        const size_t W = w->p.width, H = w->p.height, CW = (W + 1) / 2, CH = (H + 1) / 2;
        CVPixelBufferLockBaseAddress(pb, 0);
        uint8_t *py = (uint8_t *)CVPixelBufferGetBaseAddressOfPlane(pb, 0);
        size_t sy = CVPixelBufferGetBytesPerRowOfPlane(pb, 0);
        for (size_t r = 0; r < H; ++r)
            memcpy(py + r * sy, y + r * W, W);
        uint8_t *pc = (uint8_t *)CVPixelBufferGetBaseAddressOfPlane(pb, 1);
        size_t sc = CVPixelBufferGetBytesPerRowOfPlane(pb, 1);
        for (size_t r = 0; r < CH; ++r) {
            uint8_t *d = pc + r * sc;
            const uint8_t *su = u + r * CW, *sv = v + r * CW;
            for (size_t c = 0; c < CW; ++c) {
                d[2 * c] = su[c];
                d[2 * c + 1] = sv[c];
            }
        }
        CVPixelBufferUnlockBaseAddress(pb, 0);
        CVBufferSetAttachment(pb, kCVImageBufferYCbCrMatrixKey, kCVImageBufferYCbCrMatrix_ITU_R_601_4, kCVAttachmentMode_ShouldPropagate);
        CVBufferSetAttachment(pb, kCVImageBufferColorPrimariesKey, kCVImageBufferColorPrimaries_SMPTE_C, kCVAttachmentMode_ShouldPropagate);
        CVBufferSetAttachment(pb, kCVImageBufferTransferFunctionKey, kCVImageBufferTransferFunction_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);

        CMTime t = w->frame_time(w->frames);
        // sound up to half a second past this frame goes first (interleaving by time)
        double tSec = CMTimeGetSeconds(t) + 0.5;
        size_t audioUntil = w->ain ? (size_t)(tSec * w->p.audioRate) : 0;
        bool ok = pump(w, pb, t, audioUntil);
        CVPixelBufferRelease(pb);
        if (!ok) {
            w->failed = true;
            return 0;
        }
        ++w->frames;
        return 1;
    }
}

extern "C" int ltmac_movie_writer_finish(LTMacMovieWriter *w, char *err, size_t errSize, char *codecUsed)
{
    if (!w)
        return 0;
    int ok = 0;
    @autoreleasepool {
        if (codecUsed)
            memcpy(codecUsed, w->codec, sizeof(w->codec));
        if (!w->failed && w->frames == 0)
            set_err(w->err, sizeof(w->err), "no frames");
        else if (!w->failed) {
            [w->vin markAsFinished];
            if (w->ain && !w->audioFinished) {
                if (pump(w, NULL, kCMTimeZero, w->audio_frames())) {
                    [w->ain markAsFinished];
                    w->audioFinished = true;
                } else
                    w->failed = true;
            }
            if (!w->failed) {
                [w->writer endSessionAtSourceTime:w->frame_time(w->frames)];
                dispatch_semaphore_t sem = dispatch_semaphore_create(0);
                [w->writer finishWritingWithCompletionHandler:^{
                    dispatch_semaphore_signal(sem);
                }];
                dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
                if (w->writer.status == AVAssetWriterStatusCompleted)
                    ok = 1;
                else
                    set_err(w->err, sizeof(w->err), "finishing failed: %s", ns_err(w->writer.error));
            }
        }
        if (!ok) {
            if (w->writer.status == AVAssetWriterStatusWriting)
                [w->writer cancelWriting];
            set_err(err, errSize, "%s", w->err[0] ? w->err : "writer failed");
        }
        delete w;
    }
    return ok;
}
