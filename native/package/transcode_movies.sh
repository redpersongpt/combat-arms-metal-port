#!/bin/sh
# native/package/transcode_movies.sh - the game's Bink videos as QuickTime movies for the native client
# (WP-MEDIA, B27). Optional since the client decodes Bink 1 itself (bink_shim/bink_decoder.cpp,
# decision K5): it only plays an X.mov when there is no Bink 1 X.bik. package/build_app.sh runs this
# script for Game/MOVIES with CA_TRANSCODE_MOVIES=1; it can also run alone.
#
#   sh package/transcode_movies.sh [--force] [--strict] [--codec hevc|h264|prores] [--quality Q] SRC DST
#      (run from native/)  SRC: a Game/MOVIES directory with X.bik   DST: where X.mov goes (created)
#
# The client's binkw32 (engine/sys/mac/bink_shim) opens "Game\MOVIES\X.bik" as Game/MOVIES/X.mov
# through AVFoundation when there is no Bink 1 X.bik (build_app.sh leaves the .bik out when it
# converts). Per movie, the first that applies:
#   1. SRC/X.mov already exists (converted before, e.g. on a machine with ffmpeg)   -> cloned to DST
#   2. $CA_MOVIE_CACHE/X.mov (default build/movies) made from this very X.bik (size, mtime, codec)
#                                                                                   -> cloned to DST
#   3. ffmpeg ($FFMPEG, else on PATH) decodes X.bik: the pictures as raw I420 into ca_movie_encode
#      (make movie-encode), the first sound track as 16-bit PCM at the Bink header's rate and
#      channel count. ca_movie_encode takes size, frame count and the exact frame rate
#      (FrameRate/FrameRateDiv, e.g. 10000000/333333) from the Bink header, writes HEVC + 16-bit
#      PCM (lossless sound) and reads the result back (--verify). Into the cache, then cloned.
#      ffmpeg only runs here, at packaging time: nothing of it is in the app (no LGPL code, K5).
#   4. otherwise X.bik is copied as it is: the client skips that movie, exactly like a missing one
#      on Windows (BinkOpen fails, RenderMovie / StartVideo go on without it).
# --force converts again (ignores 1 and 2), --strict exits 1 when a movie was left as .bik.
# Exit status: 0, or 1 on bad arguments / --strict; a failed conversion falls back to 4.
set -eu

HERE=$(cd "$(dirname "$0")/.." && pwd)      # native/
FORCE=0
STRICT=0
CODEC=hevc
QUALITY=
while [ $# -gt 0 ]; do
    case "$1" in
        --force) FORCE=1; shift;;
        --strict) STRICT=1; shift;;
        --codec) CODEC="$2"; shift 2;;
        --quality) QUALITY="$2"; shift 2;;
        -*) echo "usage: $0 [--force] [--strict] [--codec hevc|h264|prores] [--quality Q] SRC DST" >&2; exit 1;;
        *) break;;
    esac
done
[ $# -eq 2 ] || { echo "usage: $0 [--force] [--strict] [--codec hevc|h264|prores] [--quality Q] SRC DST" >&2; exit 1; }
SRC=$1
DST=$2
case "$CODEC" in hevc|h264|prores) ;; *) echo "transcode_movies: --codec hevc|h264|prores" >&2; exit 1;; esac
[ -d "$SRC" ] || { echo "transcode_movies: $SRC is not a directory" >&2; exit 1; }
mkdir -p "$DST"
SRC=$(cd "$SRC" && pwd)
DST=$(cd "$DST" && pwd)
case "${CA_MOVIE_CACHE:-}" in ""|/*) ;; *) CA_MOVIE_CACHE="$(pwd)/$CA_MOVIE_CACHE";; esac
case "${FFMPEG:-}" in ""|/*) ;; */*) FFMPEG="$(pwd)/$FFMPEG";; esac
cd "$HERE"
CACHE=${CA_MOVIE_CACHE:-build/movies}
ENC=build/bin/ca_movie_encode

FFMPEG=${FFMPEG:-$(command -v ffmpeg 2>/dev/null || true)}
if [ -n "$FFMPEG" ] && [ ! -x "$FFMPEG" ]; then FFMPEG=; fi
FPSMODE=
if [ -n "$FFMPEG" ]; then
    [ -x "$ENC" ] || make movie-encode >/dev/null
    mkdir -p "$CACHE"
    # every decoded picture exactly once (no frame rate conversion): -fps_mode since ffmpeg 5.1
    if "$FFMPEG" -hide_banner -h full 2>/dev/null | grep -q -- '-fps_mode'; then FPSMODE="-fps_mode passthrough"
    else FPSMODE="-vsync passthrough"; fi
fi

clone() { cp -c "$1" "$2" 2>/dev/null || cp "$1" "$2"; }

# X.bik -> $CACHE/X.mov ; returns 1 when it could not be converted
convert() {   # $1 bik  $2 base name
    bik=$1; base=$2
    info=$("$ENC" --bik-info "$bik") || return 1
    audio_tracks=0; audio_rate=0; audio_channels=0; frames=0
    eval "$info"
    tmp=$(mktemp -d "${TMPDIR:-/tmp}/ca_movie.XXXXXX")
    audioarg=
    if [ "$audio_tracks" -gt 0 ] && [ "$audio_rate" -gt 0 ]; then
        if "$FFMPEG" -nostdin -v error -i "$bik" -map 0:a:0 -vn -ac "$audio_channels" -ar "$audio_rate" \
               -c:a pcm_s16le -f s16le -y "$tmp/sound.pcm" && [ -s "$tmp/sound.pcm" ]; then
            audioarg="--audio $tmp/sound.pcm"
        else
            echo "transcode_movies: $base.bik: the sound track could not be decoded - movie without sound" >&2
        fi
    fi
    qarg=
    [ -n "$QUALITY" ] && qarg="--quality $QUALITY"
    # shellcheck disable=SC2086
    if { "$FFMPEG" -nostdin -v error -i "$bik" -map 0:v:0 -an $FPSMODE -f rawvideo -pix_fmt yuv420p - ; \
         echo $? > "$tmp/ffmpeg.status"; } | \
       "$ENC" --bik "$bik" --video - $audioarg --codec "$CODEC" $qarg --verify --out "$tmp/$base.mov" > "$tmp/encode.log" 2>&1 &&
       [ "$(cat "$tmp/ffmpeg.status")" = 0 ]; then
        mv -f "$tmp/$base.mov" "$CACHE/$base.mov"
        stamp "$bik" > "$CACHE/$base.mov.src"
        sed -n 's/^ca_movie_encode: [^:]*: /  /p' "$tmp/encode.log" | head -1
        grep -v '^ca_movie_encode: verified\|^ca_movie_encode: [^:]*: [0-9]*x' "$tmp/encode.log" >&2 || true
        rm -rf "$tmp"
        return 0
    fi
    echo "transcode_movies: $base.bik: conversion failed (ffmpeg exit $(cat "$tmp/ffmpeg.status" 2>/dev/null || echo '?'))" >&2
    sed 's/^/    /' "$tmp/encode.log" >&2 || true
    rm -rf "$tmp"
    return 1
}

stamp() { echo "$(stat -f '%z %m' "$1") $CODEC $QUALITY"; }

n=0; nconv=0; ncached=0; nready=0; nbik=0
for bik in "$SRC"/*.[bB][iI][kK]; do
    [ -f "$bik" ] || continue
    n=$((n + 1))
    file=$(basename "$bik")
    base=${file%.*}
    rm -f "$DST/$base.mov"
    ready=
    for ext in mov MOV; do
        if [ "$FORCE" = 0 ] && [ -f "$SRC/$base.$ext" ]; then ready="$SRC/$base.$ext"; break; fi
    done
    if [ -n "$ready" ]; then
        clone "$ready" "$DST/$base.mov"; nready=$((nready + 1))
        echo "transcode_movies: $file: converted movie $(basename "$ready") taken from the data"
        continue
    fi
    if [ "$FORCE" = 0 ] && [ -f "$CACHE/$base.mov" ] && [ -f "$CACHE/$base.mov.src" ] &&
       [ "$(cat "$CACHE/$base.mov.src")" = "$(stamp "$bik")" ]; then
        clone "$CACHE/$base.mov" "$DST/$base.mov"; ncached=$((ncached + 1))
        continue
    fi
    if [ -n "$FFMPEG" ]; then
        echo "transcode_movies: $file -> $base.mov"
        if convert "$bik" "$base"; then
            clone "$CACHE/$base.mov" "$DST/$base.mov"; nconv=$((nconv + 1))
            continue
        fi
    fi
    clone "$bik" "$DST/$file"; nbik=$((nbik + 1))
done

echo "transcode_movies: $n Bink movies: $nconv converted, $ncached from the cache ($CACHE), $nready converted before, $nbik left as .bik"
if [ "$nbik" -gt 0 ]; then
    if [ -z "$FFMPEG" ]; then
        echo "transcode_movies: ffmpeg not found (PATH or \$FFMPEG): $nbik movie(s) stay Bink videos, which the client skips." >&2
        echo "transcode_movies: with ffmpeg installed, run package/build_app.sh again (or this script) to convert them." >&2
    fi
    [ "$STRICT" = 1 ] && exit 1
fi
exit 0
