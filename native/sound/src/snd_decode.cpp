// snd_decode.cpp - sound file images and file streams.
//
//   parse_sound_image: what AIL_set_sample_file accepts. RIFF WAVE with PCM (8/16/24/32-bit int,
//     32-bit float, WAVE_FORMAT_EXTENSIBLE), IMA ADPCM (0x0011, decoded here) and MPEG layer 3
//     (0x0055, decoded by AudioToolbox), and raw MP3 data. PCM is played from the image in place
//     (like Miles); compressed data is decoded once into 16-bit PCM owned by the sample.
//   FileDecoder: AIL_open_stream's files (the game's BGM are MP3s on disk) through ExtAudioFile,
//     converted to 32-bit float at the file's own rate and channel count (the mixer resamples).
#include "snd_internal.h"

#include <AudioToolbox/AudioToolbox.h>

#include "../../compat/hostpath.h"   /* ltc_resolve_path (plain C, no other compat header) */

#include <limits.h>
#include <sys/stat.h>

namespace ltsnd {

// ---- RIFF WAVE -------------------------------------------------------------------------------
namespace {

uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

struct WaveFmt {
    uint16_t tag = 0, channels = 0, blockAlign = 0, bits = 0, samplesPerBlock = 0;
    uint32_t rate = 0;
    bool present = false;
};

const int kImaIndex[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };
const int kImaStep[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
    5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
    27086, 29794, 32767 };

struct ImaState {
    int pred = 0, index = 0;
    int16_t step(int nibble)
    {
        int st = kImaStep[index];
        int diff = st >> 3;
        if (nibble & 1) diff += st >> 2;
        if (nibble & 2) diff += st >> 1;
        if (nibble & 4) diff += st;
        if (nibble & 8) pred -= diff; else pred += diff;
        if (pred > 32767) pred = 32767; else if (pred < -32768) pred = -32768;
        index += kImaIndex[nibble];
        if (index < 0) index = 0; else if (index > 88) index = 88;
        return (int16_t)pred;
    }
};

// Microsoft IMA ADPCM: per block and channel a 4-byte header (predictor, step index), then
// 4-byte groups per channel in turn, 8 nibbles each (low nibble first).
bool decode_ima_adpcm(const uint8_t *data, size_t size, const WaveFmt &f, std::vector<int16_t> &out)
{
    int ch = f.channels;
    if (ch < 1 || ch > 2 || f.blockAlign < 4 * ch || f.bits != 4)
        return false;
    size_t spb = f.samplesPerBlock ? f.samplesPerBlock : (size_t)((f.blockAlign - 4 * ch) * 8 / (4 * ch) + 1);
    size_t blocks = (size + f.blockAlign - 1) / f.blockAlign;
    out.clear();
    out.reserve(blocks * spb * ch);
    std::vector<int16_t> tmp(spb * ch);
    for (size_t b = 0; b < blocks; ++b) {
        const uint8_t *blk = data + b * f.blockAlign;
        size_t avail = std::min<size_t>(f.blockAlign, size - b * f.blockAlign);
        if (avail < (size_t)4 * ch)
            break;
        ImaState st[2];
        for (int c = 0; c < ch; ++c) {
            st[c].pred = (int16_t)rd16(blk + 4 * c);
            st[c].index = blk[4 * c + 2] > 88 ? 88 : blk[4 * c + 2];
            tmp[c] = (int16_t)st[c].pred;
        }
        size_t n = 1;   // samples per channel decoded in this block
        const uint8_t *p = blk + 4 * ch, *end = blk + avail;
        while (p + 4 * ch <= end && n < spb) {
            for (int c = 0; c < ch; ++c) {
                for (int k = 0; k < 4; ++k) {
                    uint8_t byte = p[c * 4 + k];
                    size_t i0 = n + k * 2, i1 = i0 + 1;
                    int16_t s0 = st[c].step(byte & 15), s1 = st[c].step(byte >> 4);
                    if (i0 < spb) tmp[i0 * ch + c] = s0;
                    if (i1 < spb) tmp[i1 * ch + c] = s1;
                }
            }
            p += 4 * ch;
            n += 8;
        }
        if (n > spb) n = spb;
        out.insert(out.end(), tmp.begin(), tmp.begin() + n * ch);
    }
    return !out.empty();
}

// ---- compressed data through AudioToolbox (MP3 in memory) ------------------------------------
struct MemFile {
    const uint8_t *data;
    size_t size;
};

OSStatus mem_read(void *user, SInt64 pos, UInt32 req, void *buf, UInt32 *got)
{
    MemFile *m = (MemFile *)user;
    if (pos < 0 || (size_t)pos >= m->size) { *got = 0; return noErr; }
    size_t n = std::min<size_t>(req, m->size - (size_t)pos);
    memcpy(buf, m->data + pos, n);
    *got = (UInt32)n;
    return noErr;
}
SInt64 mem_size(void *user) { return (SInt64)((MemFile *)user)->size; }

bool decode_with_audiotoolbox(const uint8_t *data, size_t size, AudioFileTypeID hint, PcmSource &out, std::string *err)
{
    MemFile mf{data, size};
    AudioFileID af = nullptr;
    OSStatus st = AudioFileOpenWithCallbacks(&mf, mem_read, nullptr, mem_size, nullptr, hint, &af);
    if (st != noErr) {
        if (err) *err = "AudioFileOpenWithCallbacks failed (" + std::to_string((int)st) + ")";
        return false;
    }
    ExtAudioFileRef ext = nullptr;
    st = ExtAudioFileWrapAudioFileID(af, false, &ext);
    if (st != noErr) {
        AudioFileClose(af);
        if (err) *err = "ExtAudioFileWrapAudioFileID failed";
        return false;
    }
    AudioStreamBasicDescription ff{};
    UInt32 sz = sizeof(ff);
    ExtAudioFileGetProperty(ext, kExtAudioFileProperty_FileDataFormat, &sz, &ff);
    int ch = ff.mChannelsPerFrame >= 2 ? 2 : 1;
    int rate = ff.mSampleRate > 0 ? (int)(ff.mSampleRate + 0.5) : 44100;
    AudioStreamBasicDescription cf{};
    cf.mSampleRate = rate;
    cf.mFormatID = kAudioFormatLinearPCM;
    cf.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
    cf.mBitsPerChannel = 16;
    cf.mChannelsPerFrame = ch;
    cf.mFramesPerPacket = 1;
    cf.mBytesPerFrame = cf.mBytesPerPacket = 2 * ch;
    st = ExtAudioFileSetProperty(ext, kExtAudioFileProperty_ClientDataFormat, sizeof(cf), &cf);
    auto pcm = std::make_shared<std::vector<int16_t>>();
    if (st == noErr) {
        std::vector<int16_t> chunk(4096 * ch);
        for (;;) {
            AudioBufferList bl;
            bl.mNumberBuffers = 1;
            bl.mBuffers[0].mNumberChannels = ch;
            bl.mBuffers[0].mDataByteSize = (UInt32)(chunk.size() * 2);
            bl.mBuffers[0].mData = chunk.data();
            UInt32 frames = 4096;
            if (ExtAudioFileRead(ext, &frames, &bl) != noErr || frames == 0)
                break;
            pcm->insert(pcm->end(), chunk.begin(), chunk.begin() + frames * ch);
        }
    }
    ExtAudioFileDispose(ext);
    AudioFileClose(af);
    if (pcm->empty()) {
        if (err) *err = "no audio decoded";
        return false;
    }
    out.owned = pcm;
    out.data = (const uint8_t *)pcm->data();
    out.channels = ch;
    out.rate = rate;
    out.fmt = SampleFmt::S16;
    out.frameBytes = 2 * ch;
    out.frames = pcm->size() / ch;
    return true;
}

bool looks_like_mp3(const uint8_t *p, size_t n)
{
    if (n >= 3 && p[0] == 'I' && p[1] == 'D' && p[2] == '3')
        return true;
    return n >= 2 && p[0] == 0xFF && (p[1] & 0xE0) == 0xE0;
}

} // namespace

bool parse_sound_image(const void *image, size_t size, PcmSource &out, std::string *err)
{
    out = PcmSource();
    const uint8_t *p = (const uint8_t *)image;
    if (!p || size < 12) {
        if (err) *err = "no data";
        return false;
    }
    if (memcmp(p, "RIFF", 4) != 0 || memcmp(p + 8, "WAVE", 4) != 0) {
        if (looks_like_mp3(p, size))
            return decode_with_audiotoolbox(p, size, kAudioFileMP3Type, out, err);
        if (err) *err = "not a RIFF WAVE / MP3 image";
        return false;
    }
    size_t riffEnd = std::min<size_t>(size, (size_t)rd32(p + 4) + 8);
    WaveFmt f;
    const uint8_t *dataPtr = nullptr;
    size_t dataSize = 0;
    for (size_t off = 12; off + 8 <= riffEnd;) {
        uint32_t id = rd32(p + off), len = rd32(p + off + 4);
        const uint8_t *body = p + off + 8;
        size_t bodyAvail = riffEnd - (off + 8);
        if (id == 0x20746d66 /*'fmt '*/ && len >= 16 && bodyAvail >= 16) {
            f.present = true;
            f.tag = rd16(body);
            f.channels = rd16(body + 2);
            f.rate = rd32(body + 4);
            f.blockAlign = rd16(body + 12);
            f.bits = rd16(body + 14);
            if (f.tag == 0xFFFE && len >= 40 && bodyAvail >= 40)   // WAVE_FORMAT_EXTENSIBLE: sub-format GUID
                f.tag = rd16(body + 24);
            if (f.tag == 0x0011 && len >= 20 && bodyAvail >= 20)
                f.samplesPerBlock = rd16(body + 18);
        } else if (id == 0x61746164 /*'data'*/) {
            dataPtr = body;
            dataSize = std::min<size_t>(len, bodyAvail);
        }
        off += 8 + (size_t)len + (len & 1);
    }
    if (!f.present || !dataPtr || f.channels == 0 || f.rate == 0) {
        if (err) *err = "RIFF WAVE without fmt/data";
        return false;
    }
    if (f.channels > 2) {
        if (err) *err = "more than 2 channels";
        return false;
    }
    out.channels = f.channels;
    out.rate = (int)f.rate;
    switch (f.tag) {
    case 0x0001:   // PCM
    case 0x0003:   // IEEE float
        if (f.tag == 0x0003 && f.bits == 32) out.fmt = SampleFmt::F32;
        else if (f.bits == 8) out.fmt = SampleFmt::U8;
        else if (f.bits == 16) out.fmt = SampleFmt::S16;
        else if (f.bits == 24) out.fmt = SampleFmt::S24;
        else if (f.bits == 32) out.fmt = SampleFmt::S32;
        else {
            if (err) *err = "unsupported PCM bit depth " + std::to_string(f.bits);
            return false;
        }
        out.frameBytes = (f.bits / 8) * f.channels;
        out.data = dataPtr;
        out.frames = dataSize / out.frameBytes;
        return out.frames > 0;
    case 0x0011: {  // IMA ADPCM
        auto pcm = std::make_shared<std::vector<int16_t>>();
        if (!decode_ima_adpcm(dataPtr, dataSize, f, *pcm)) {
            if (err) *err = "bad IMA ADPCM data";
            return false;
        }
        out.owned = pcm;
        out.data = (const uint8_t *)pcm->data();
        out.fmt = SampleFmt::S16;
        out.frameBytes = 2 * f.channels;
        out.frames = pcm->size() / f.channels;
        return true;
    }
    case 0x0055:    // MPEG layer 3 inside a WAVE: hand the raw frames to the MP3 decoder
        return decode_with_audiotoolbox(dataPtr, dataSize, kAudioFileMP3Type, out, err);
    default:
        if (err) *err = "unsupported WAVE format tag " + std::to_string(f.tag);
        return false;
    }
}

// ---- file streams ------------------------------------------------------------------------------
FileDecoder::~FileDecoder()
{
    if (ext)
        ExtAudioFileDispose((ExtAudioFileRef)ext);
}

namespace {
bool exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}
}

// The game's Windows-style relative path ("Game\BGM\Map_Loading.mp3") -> the file on disk, found
// the way NTFS would: '\' separators, case-insensitive components on case-sensitive volumes too.
// That is compat's ltc_resolve_path (the WP-CRT contract, compat/hostpath.h), which replaced the
// walk this file used to do itself.
std::string resolve_game_path(const char *path)
{
    if (!path || !*path)
        return std::string();
    char host[PATH_MAX];
    if (ltc_resolve_path(path, host, sizeof(host), 0) != 0)
        return std::string();
    return exists(host) ? std::string(host) : std::string();
}

std::unique_ptr<FileDecoder> open_file_decoder(const char *path, int &channels, int &rate, int64_t &totalFrames)
{
    std::string host = resolve_game_path(path);
    if (host.empty())
        return nullptr;
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(kCFAllocatorDefault, (const UInt8 *)host.c_str(),
                                                           (CFIndex)host.size(), false);
    if (!url)
        return nullptr;
    ExtAudioFileRef ext = nullptr;
    OSStatus st = ExtAudioFileOpenURL(url, &ext);
    CFRelease(url);
    if (st != noErr || !ext)
        return nullptr;
    AudioStreamBasicDescription ff{};
    UInt32 sz = sizeof(ff);
    ExtAudioFileGetProperty(ext, kExtAudioFileProperty_FileDataFormat, &sz, &ff);
    channels = ff.mChannelsPerFrame >= 2 ? 2 : 1;
    rate = ff.mSampleRate > 0 ? (int)(ff.mSampleRate + 0.5) : 44100;
    AudioStreamBasicDescription cf{};
    cf.mSampleRate = rate;
    cf.mFormatID = kAudioFormatLinearPCM;
    cf.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    cf.mBitsPerChannel = 32;
    cf.mChannelsPerFrame = channels;
    cf.mFramesPerPacket = 1;
    cf.mBytesPerFrame = cf.mBytesPerPacket = 4 * channels;
    if (ExtAudioFileSetProperty(ext, kExtAudioFileProperty_ClientDataFormat, sizeof(cf), &cf) != noErr) {
        ExtAudioFileDispose(ext);
        return nullptr;
    }
    SInt64 len = 0;
    sz = sizeof(len);
    ExtAudioFileGetProperty(ext, kExtAudioFileProperty_FileLengthFrames, &sz, &len);
    totalFrames = len;
    auto d = std::make_unique<FileDecoder>();
    d->ext = ext;
    d->channels = channels;
    return d;
}

int decoder_read(FileDecoder &d, float *out, int frames)
{
    AudioBufferList bl;
    bl.mNumberBuffers = 1;
    bl.mBuffers[0].mNumberChannels = d.channels;
    bl.mBuffers[0].mDataByteSize = (UInt32)(frames * d.channels * 4);
    bl.mBuffers[0].mData = out;
    UInt32 n = (UInt32)frames;
    if (ExtAudioFileRead((ExtAudioFileRef)d.ext, &n, &bl) != noErr)
        return 0;
    return (int)n;
}

bool decoder_seek(FileDecoder &d, int64_t frame)
{
    return ExtAudioFileSeek((ExtAudioFileRef)d.ext, frame) == noErr;
}

void close_file_decoder(std::unique_ptr<FileDecoder> &d)
{
    d.reset();
}

void FloatRing::push(const float *src, size_t n)
{
    if (n > space()) n = space();
    size_t wr = (rd + count) % capFrames;
    for (size_t i = 0; i < n; ++i) {
        memcpy(&buf[wr * ch], src + i * ch, sizeof(float) * ch);
        wr = wr + 1 == capFrames ? 0 : wr + 1;
    }
    count += n;
}

} // namespace ltsnd
