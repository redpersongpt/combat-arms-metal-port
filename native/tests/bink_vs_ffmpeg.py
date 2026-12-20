#!/usr/bin/env python3
# tests/bink_vs_ffmpeg.py - the native Bink 1 decoder (engine/sys/mac/bink_shim/bink_decoder.cpp)
# against an ffmpeg binary as a reference, development only (nothing of ffmpeg is built or shipped).
#
#   python3 tests/bink_vs_ffmpeg.py --ffmpeg /path/to/ffmpeg [--bink-test build/bin/ca_bink_test]
#                                   [--tmp DIR] MOVIES_DIR|FILE.bik ...      (from native/; make bink-test first)
#
# Per movie: every decoded picture (I420, the planes' visible size) compared byte for byte with
# ffmpeg's yuv420p output, and the sound (float) with ffmpeg's: the scale between the two and the
# largest difference after it. Measured on the game's 24 movies with FFmpeg 8.1: all 4668 pictures
# identical; the sound identical in shape (largest difference 3.6e-5) at exactly half of ffmpeg's
# level, which peaks at up to 1.64 (beyond what the 16-bit sources can hold) - see bink_decoder.cpp.
# Exit status 1 when a picture differs or the sound's shape does not match.
import argparse
import array
import glob
import os
import shutil
import struct
import subprocess
import sys
import tempfile


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ffmpeg", required=True)
    ap.add_argument("--bink-test", default="build/bin/ca_bink_test")
    ap.add_argument("--tmp")
    ap.add_argument("paths", nargs="+")
    a = ap.parse_args()
    files = []
    for p in a.paths:
        files += sorted(glob.glob(os.path.join(p, "*.bik"))) if os.path.isdir(p) else [p]
    tmp = a.tmp or tempfile.mkdtemp(prefix="bink_vs_ffmpeg")
    bad = 0
    for bik in files:
        name = os.path.splitext(os.path.basename(bik))[0]
        for d in ("yuv", "pcm"):
            os.makedirs(os.path.join(tmp, d), exist_ok=True)
        subprocess.run([a.bink_test, "--quiet", "--yuv-dir", os.path.join(tmp, "yuv"), "--pcm-dir",
                        os.path.join(tmp, "pcm"), bik], check=False, stdout=subprocess.DEVNULL)
        h = open(bik, "rb").read(44)
        frames = struct.unpack("<I", h[8:12])[0]
        w, hgt = struct.unpack("<II", h[20:28])
        fsz = w * hgt + 2 * ((w + 1) // 2) * ((hgt + 1) // 2)
        ref = subprocess.Popen([a.ffmpeg, "-v", "error", "-i", bik, "-map", "0:v", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-"],
                               stdout=subprocess.PIPE)
        yuv = os.path.join(tmp, "yuv", name + ".yuv")
        n = differ = 0
        with open(yuv, "rb") as mine:
            while True:
                r = ref.stdout.read(fsz)
                if len(r) < fsz:
                    break
                if r != mine.read(fsz):
                    differ += 1
                n += 1
        ref.wait()
        os.remove(yuv)
        line = "%-24s pictures: %d/%d compared, %d differ" % (name, n, frames, differ)
        if differ or n != frames:
            bad += 1
        pcm = os.path.join(tmp, "pcm", name + ".f32")
        if os.path.exists(pcm):
            out = subprocess.run([a.ffmpeg, "-v", "error", "-i", bik, "-map", "0:a:0", "-f", "f32le", "-"], stdout=subprocess.PIPE).stdout
            rf = array.array("f"); rf.frombytes(out)
            me = array.array("f"); me.frombytes(open(pcm, "rb").read())
            os.remove(pcm)
            m = min(len(rf), len(me))
            num = sum(rf[k] * me[k] for k in range(0, m, 5))
            den = sum(me[k] * me[k] for k in range(0, m, 5)) or 1.0
            scale = num / den
            err = max((abs(rf[k] / scale - me[k]) for k in range(m)), default=0.0)
            line += " | sound: %d / %d samples, ffmpeg = %.6f x ours, largest difference after that %.2g" % (len(me), len(rf), scale, err)
            if len(rf) != len(me) or err > 1e-3:
                bad += 1
        print(line, flush=True)
    if not a.tmp:
        shutil.rmtree(tmp, ignore_errors=True)
    print("bink_vs_ffmpeg: %d movie(s), %d with differences" % (len(files), bad))
    return 1 if bad else 0


sys.exit(main())
