// snd_stream.cpp - progressive decoding of AIL_open_stream files into their ring buffers.
//
// Live mode: a streamer thread keeps every started stream ~1 s ahead of the mixer (the ring holds
// 2 s). Offline mode: ltmac_sound_render() calls fill_stream() for exactly what the next block
// needs, so offline renders never underrun regardless of speed. Loops are seamless: at the end of
// the file the decoder seeks back to frame 0 and keeps filling the same ring.
#include "snd_internal.h"

#include <chrono>

namespace ltsnd {

std::vector<std::shared_ptr<_STREAM>> snapshot_streams_locked()
{
    std::vector<std::shared_ptr<_STREAM>> v;
    for (_DIG_DRIVER *d : G().drivers)
        for (auto &s : d->streams)
            v.push_back(s);
    return v;
}

void fill_stream(const std::shared_ptr<_STREAM> &s, size_t wantFrames)
{
    const int kChunk = 4096;
    std::lock_guard<std::mutex> dl(s->decMutex);
    if (!s->dec)
        return;
    std::vector<float> tmp((size_t)kChunk * s->channels);
    for (int guard = 0; guard < 64; ++guard) {
        size_t space;
        {
            std::lock_guard<std::mutex> gl(G().lock);
            if (s->closed || !s->started || s->decodeEof || s->ring.count >= wantFrames)
                return;
            space = s->ring.space();
        }
        if (space == 0)
            return;
        int n = decoder_read(*s->dec, tmp.data(), (int)std::min<size_t>(space, kChunk));
        std::lock_guard<std::mutex> gl(G().lock);
        if (s->closed)
            return;
        if (n > 0) {
            s->ring.push(tmp.data(), (size_t)n);
            s->decodedFrames += n;
            continue;
        }
        // end of file: loop or finish (loop count 0 = forever, n = play n times)
        if (s->loopCount == 0 || s->decodeLoops + 1 < s->loopCount) {
            if (s->decodedFrames == 0 || !decoder_seek(*s->dec, 0)) {   // empty/unseekable: stop
                s->decodeEof = true;
                return;
            }
            ++s->decodeLoops;
            s->decodedFrames = 0;
        } else {
            s->decodeEof = true;
            return;
        }
    }
}

static void streamer_main()
{
    Global &g = G();
    for (;;) {
        std::vector<std::shared_ptr<_STREAM>> streams;
        {
            std::unique_lock<std::mutex> l(g.lock);
            g.streamerCv.wait_for(l, std::chrono::milliseconds(20));
            if (g.streamerQuit)
                return;
            streams = snapshot_streams_locked();
        }
        for (auto &s : streams) {
            size_t target = (size_t)s->rate;   // ~1 s ahead
            fill_stream(s, target);
        }
    }
}

void start_streamer()
{
    Global &g = G();
    if (g.offline || g.streamer.joinable())
        return;
    g.streamerQuit = false;
    g.streamer = std::thread(streamer_main);
}

void stop_streamer()
{
    Global &g = G();
    if (!g.streamer.joinable())
        return;
    {
        std::lock_guard<std::mutex> l(g.lock);
        g.streamerQuit = true;
    }
    g.streamerCv.notify_all();
    g.streamer.join();
}

} // namespace ltsnd
