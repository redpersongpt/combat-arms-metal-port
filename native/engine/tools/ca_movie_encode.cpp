// ca_movie_encode - writes the QuickTime movies the native client plays instead of Bink videos
// (decision K5, WP-MEDIA; package/transcode_movies.sh runs it at packaging time).
//
// The Bink decoding itself is ffmpeg's (a CLI at packaging time only - no LGPL code in the app):
// transcode_movies.sh pipes the decoded I420 pictures in (ffmpeg -f rawvideo -pix_fmt yuv420p) and
// hands over the decoded sound as raw 16-bit PCM. This tool takes everything else from the Bink
// header, so the movie matches what binkw32 reported on Windows: size, the frame count (a stream
// with fewer pictures repeats the last one, extra ones are dropped, with a warning) and the exact
// frame rate (the track time scale is Bink's FrameRate, every frame lasts FrameRateDiv).
//
// usage:
//   ca_movie_encode --bik-info X.bik
//       prints the Bink header as shell assignments (width= height= frames= rate_num= rate_div=
//       audio_tracks= audio_rate= audio_channels=)
//   ca_movie_encode --out X.mov (--bik X.bik | --width W --height H --rate NUM/DIV [--frames N]
//                   [--audio-rate R --audio-channels C]) [--video FILE|-] [--audio FILE]
//                   [--synthetic] [--tone HZ] [--codec hevc|h264|prores] [--quality Q] [--aac] [--verify]
//       --video   raw I420 frames (- = stdin); --audio raw interleaved s16le
//       --synthetic  the test pattern of engine/sys/mac/bink_shim/movie_pattern.h instead of --video
//                    (frame numbers + colour patches), --tone a sine at half scale instead of --audio
//       --verify  reopens the result with the client's reader and checks size, rate, frame count,
//                 sound format, and (synthetic) every frame's number
#include "../sys/mac/bink_shim/movie_mac.h"
#include "../sys/mac/bink_shim/movie_pattern.h"

#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

namespace {

struct BinkInfo {
    uint32_t width = 0, height = 0, frames = 0, rateNum = 0, rateDiv = 0;
    uint32_t audioTracks = 0, audioRate = 0, audioChannels = 0;
    char marker[5] = { 0 };
};

uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

// Bink 1 header (RAD's BINKHDR): "BIK?", size-8, frames, largest frame, internal frames, width,
// height, rate, rate divisor, flags, sound tracks; then per track the largest decoded size, then
// per track (u16 sample rate, u16 flags: 0x2000 stereo, 0x4000 16-bit, 0x1000 DCT), then the ids.
bool read_bink(const char *path, BinkInfo &b, std::string &err)
{
    FILE *f = fopen(path, "rb");
    if (!f) { err = std::string(path) + ": " + strerror(errno); return false; }
    uint8_t h[44 + 3 * 4 * 16];
    size_t n = fread(h, 1, sizeof(h), f);
    fclose(f);
    if (n < 44 || h[0] != 'B' || h[1] != 'I' || h[2] != 'K') { err = std::string(path) + ": not a Bink file"; return false; }
    memcpy(b.marker, h, 4);
    b.frames = rd32(h + 8);
    b.width = rd32(h + 20);
    b.height = rd32(h + 24);
    b.rateNum = rd32(h + 28);
    b.rateDiv = rd32(h + 32);
    b.audioTracks = rd32(h + 40);
    if (b.audioTracks > 16) b.audioTracks = 16;
    if (b.audioTracks && n >= 44 + 8 * b.audioTracks) {
        const uint8_t *t = h + 44 + 4 * b.audioTracks;
        b.audioRate = (uint32_t)(t[0] | t[1] << 8);
        uint32_t flags = (uint32_t)(t[2] | t[3] << 8);
        b.audioChannels = (flags & 0x2000) ? 2 : 1;
    }
    if (!b.width || !b.height || !b.frames || !b.rateNum || !b.rateDiv) { err = std::string(path) + ": bad Bink header"; return false; }
    return true;
}

bool parse_rate(const char *s, uint32_t &num, uint32_t &div)
{
    unsigned long a = 0, d = 1;
    if (sscanf(s, "%lu/%lu", &a, &d) < 1 || !a || !d) return false;
    num = (uint32_t)a; div = (uint32_t)d;
    return true;
}

void usage()
{
    fprintf(stderr, "usage: ca_movie_encode --bik-info X.bik\n"
                    "       ca_movie_encode --out X.mov (--bik X.bik | --width W --height H --rate NUM/DIV [--frames N]\n"
                    "                       [--audio-rate R --audio-channels C]) [--video FILE|-] [--audio FILE]\n"
                    "                       [--synthetic] [--tone HZ] [--codec hevc|h264|prores] [--quality Q] [--aac] [--verify]\n");
}

} // namespace

int main(int argc, char **argv)
{
    std::string out, bik, videoPath, audioPath, bikInfo;
    BinkInfo b;
    bool synthetic = false, verify = false, aac = false, haveFrames = false;
    double tone = 0.0;
    float quality = 0.0f;
    int codec = LTMAC_MOVIE_HEVC;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> const char * { if (i + 1 >= argc) { usage(); exit(2); } return argv[++i]; };
        if (a == "--bik-info") bikInfo = next();
        else if (a == "--out") out = next();
        else if (a == "--bik") bik = next();
        else if (a == "--width") b.width = (uint32_t)atoi(next());
        else if (a == "--height") b.height = (uint32_t)atoi(next());
        else if (a == "--rate") { if (!parse_rate(next(), b.rateNum, b.rateDiv)) { usage(); return 2; } }
        else if (a == "--frames") { b.frames = (uint32_t)atoi(next()); haveFrames = true; }
        else if (a == "--audio-rate") b.audioRate = (uint32_t)atoi(next());
        else if (a == "--audio-channels") b.audioChannels = (uint32_t)atoi(next());
        else if (a == "--video") videoPath = next();
        else if (a == "--audio") audioPath = next();
        else if (a == "--synthetic") synthetic = true;
        else if (a == "--tone") tone = atof(next());
        else if (a == "--quality") quality = (float)atof(next());
        else if (a == "--aac") aac = true;
        else if (a == "--verify") verify = true;
        else if (a == "--codec") {
            std::string c = next();
            codec = c == "h264" ? LTMAC_MOVIE_H264 : c == "prores" ? LTMAC_MOVIE_PRORES : LTMAC_MOVIE_HEVC;
        } else { usage(); return 2; }
    }
    std::string err;
    if (!bikInfo.empty()) {
        if (!read_bink(bikInfo.c_str(), b, err)) { fprintf(stderr, "ca_movie_encode: %s\n", err.c_str()); return 1; }
        printf("marker=%s\nwidth=%u\nheight=%u\nframes=%u\nrate_num=%u\nrate_div=%u\naudio_tracks=%u\naudio_rate=%u\naudio_channels=%u\n",
               b.marker, b.width, b.height, b.frames, b.rateNum, b.rateDiv, b.audioTracks, b.audioRate, b.audioChannels);
        return 0;
    }
    if (out.empty()) { usage(); return 2; }
    if (!bik.empty()) {
        uint32_t keepFrames = b.frames;
        if (!read_bink(bik.c_str(), b, err)) { fprintf(stderr, "ca_movie_encode: %s\n", err.c_str()); return 1; }
        if (haveFrames) b.frames = keepFrames;
        if (!b.audioTracks || (audioPath.empty() && tone <= 0.0)) b.audioRate = b.audioChannels = 0;
    } else if (tone > 0.0 && !b.audioRate) {
        b.audioRate = 44100;
        b.audioChannels = 2;
    }
    if (!b.width || !b.height || !b.rateNum || !b.rateDiv || (synthetic && !b.frames)) { usage(); return 2; }
    if (!synthetic && videoPath.empty()) { fprintf(stderr, "ca_movie_encode: --video or --synthetic needed\n"); return 2; }
    if (b.audioRate && audioPath.empty() && tone <= 0.0) b.audioRate = b.audioChannels = 0;

    LTMacMovieWriterParams p = {};
    p.width = b.width; p.height = b.height;
    p.rateNum = b.rateNum; p.rateDiv = b.rateDiv;
    p.audioRate = b.audioRate; p.audioChannels = b.audioChannels;
    p.codec = codec; p.quality = quality; p.aac = aac ? 1 : 0;
    char werr[512] = { 0 };
    LTMacMovieWriter *w = ltmac_movie_writer_open(out.c_str(), &p, werr, sizeof(werr));
    if (!w) { fprintf(stderr, "ca_movie_encode: %s\n", werr); return 1; }

    // sound first: the writer interleaves it with the pictures by time
    size_t audioFrames = 0;
    if (p.audioRate) {
        std::vector<int16_t> pcm;
        if (!audioPath.empty()) {
            FILE *f = fopen(audioPath.c_str(), "rb");
            if (!f) { fprintf(stderr, "ca_movie_encode: %s: %s\n", audioPath.c_str(), strerror(errno)); ltmac_movie_writer_finish(w, NULL, 0, NULL); return 1; }
            int16_t buf[8192];
            size_t n;
            while ((n = fread(buf, sizeof(int16_t), 8192, f)) > 0)
                pcm.insert(pcm.end(), buf, buf + n);
            fclose(f);
        } else {
            size_t n = (size_t)((double)b.frames * b.rateDiv / b.rateNum * p.audioRate);
            pcm.resize(n * p.audioChannels);
            for (size_t i = 0; i < n; ++i) {
                int16_t s = (int16_t)lrint(16384.0 * sin(2.0 * M_PI * tone * (double)i / p.audioRate));
                for (uint32_t c = 0; c < p.audioChannels; ++c)
                    pcm[i * p.audioChannels + c] = s;
            }
        }
        audioFrames = pcm.size() / p.audioChannels;
        ltmac_movie_writer_add_audio(w, pcm.data(), audioFrames);
    }

    // pictures
    const size_t ySize = (size_t)p.width * p.height, cSize = (size_t)((p.width + 1) / 2) * ((p.height + 1) / 2);
    std::vector<uint8_t> frame(ySize + 2 * cSize), next(frame.size());
    uint8_t *Y = frame.data(), *U = Y + ySize, *V = U + cSize;
    FILE *vf = NULL;
    if (!synthetic) {
        vf = videoPath == "-" ? stdin : fopen(videoPath.c_str(), "rb");
        if (!vf) { fprintf(stderr, "ca_movie_encode: %s: %s\n", videoPath.c_str(), strerror(errno)); ltmac_movie_writer_finish(w, NULL, 0, NULL); return 1; }
    }
    uint32_t written = 0, read = 0;
    bool haveFrame = false;
    for (;;) {
        if (b.frames && written >= b.frames)
            break;
        if (synthetic) {
            ltmac_pattern::make_frame(written, p.width, p.height, Y, U, V);
        } else {
            size_t n = read == written ? fread(next.data(), 1, next.size(), vf) : 0;
            if (n == next.size()) {
                frame.swap(next);
                Y = frame.data(); U = Y + ySize; V = U + cSize;
                ++read;
                haveFrame = true;
            } else {
                if (!b.frames || !haveFrame)
                    break;
                // fewer pictures than the header says: the last one stays (Bink holds its last frame)
                if (written == read)
                    fprintf(stderr, "ca_movie_encode: %s: %u pictures decoded, header says %u - repeating the last\n",
                            out.c_str(), read, b.frames);
            }
        }
        if (!ltmac_movie_writer_add_frame_i420(w, Y, U, V))
            break;
        ++written;
    }
    if (vf && !synthetic) {
        size_t extra = 0;
        while (fread(next.data(), 1, next.size(), vf) == next.size()) ++extra;
        if (extra)
            fprintf(stderr, "ca_movie_encode: %s: %zu pictures past the header's %u dropped\n", out.c_str(), extra, b.frames);
        if (vf != stdin) fclose(vf);
    }
    char codecUsed[8] = { 0 };
    if (!ltmac_movie_writer_finish(w, werr, sizeof(werr), codecUsed)) {
        fprintf(stderr, "ca_movie_encode: %s: %s\n", out.c_str(), werr);
        return 1;
    }
    printf("ca_movie_encode: %s: %ux%u, %u frames at %u/%u (%.3f fps), %s video%s", out.c_str(), p.width, p.height,
           written, p.rateNum, p.rateDiv, (double)p.rateNum / p.rateDiv, codecUsed, p.audioRate ? ", " : "\n");
    if (p.audioRate)
        printf("%s %u Hz %u ch, %.3f s\n", aac ? "AAC" : "16-bit PCM", p.audioRate, p.audioChannels, (double)audioFrames / p.audioRate);

    if (!verify)
        return 0;
    // ---- read it back the way the client does ----
    LTMacMovieInfo mi;
    LTMacMovie *m = ltmac_movie_open(out.c_str(), &mi, werr, sizeof(werr));
    if (!m) { fprintf(stderr, "ca_movie_encode: verify: %s\n", werr); return 1; }
    int fails = 0;
    if (mi.width != p.width || mi.height != p.height || mi.frames != written || mi.rateNum != p.rateNum ||
        mi.rateDiv != p.rateDiv || mi.audioRate != p.audioRate || (p.audioRate && mi.audioChannels != p.audioChannels)) {
        fprintf(stderr, "ca_movie_encode: verify: read back %ux%u, %u frames at %u/%u, sound %u Hz %u ch\n", mi.width,
                mi.height, mi.frames, mi.rateNum, mi.rateDiv, mi.audioRate, mi.audioChannels);
        ++fails;
    }
    if (synthetic) {
        std::vector<uint8_t> bgra((size_t)mi.width * mi.height * 4);
        for (uint32_t i = 0; i < mi.frames; ++i) {
            int got = ltmac_movie_decode_frame(m, i, bgra.data(), (size_t)mi.width * 4)
                ? ltmac_pattern::read_index(bgra.data(), mi.width, mi.height, (size_t)mi.width * 4) : -2;
            if (got != (int)(i & 1023)) {
                fprintf(stderr, "ca_movie_encode: verify: frame %u decodes as %d\n", i, got);
                if (++fails > 5) break;
            }
        }
    }
    ltmac_movie_close(m);
    if (fails)
        return 1;
    printf("ca_movie_encode: verified (%u frames%s)\n", mi.frames, synthetic ? ", every frame number read back" : "");
    return 0;
}
