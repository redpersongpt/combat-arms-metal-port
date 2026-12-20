#!/usr/bin/env python3
"""Draws docs/banner/banner.png: the README header.

An abstract triangle mesh that turns from wireframe into shaded triangles from left to right
(Direct3D 9 draw calls becoming Metal ones), with the project name over the quiet left side.
Only PIL and the macOS system fonts are used, and the seed is fixed, so the output is the same
on every run.

    python3 docs/banner/make_banner.py
"""
import math
import random
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter, ImageFont

SCALE = 2
W, H = 1280 * SCALE, 360 * SCALE
OUT = Path(__file__).with_name("banner.png")

BG_TOP = (14, 17, 22)
BG_BOTTOM = (22, 27, 35)
WIRE = (88, 104, 128)
WARM = (232, 116, 59)
COOL = (59, 167, 232)
TEXT = (236, 239, 243)
MUTED = (150, 160, 175)


def font(names, size):
    for path, index in names:
        try:
            return ImageFont.truetype(path, size * SCALE, index=index)
        except OSError:
            continue
    return ImageFont.load_default()


TITLE_FONT = font([("/System/Library/Fonts/HelveticaNeue.ttc", 1), ("/System/Library/Fonts/Helvetica.ttc", 1)], 56)
SUB_FONT = font([("/System/Library/Fonts/HelveticaNeue.ttc", 0), ("/System/Library/Fonts/Helvetica.ttc", 0)], 22)
MONO_FONT = font([("/System/Library/Fonts/Menlo.ttc", 0)], 15)


def lerp(a, b, t):
    return a + (b - a) * t


def mix(c1, c2, t):
    return tuple(int(round(lerp(x, y, t))) for x, y in zip(c1, c2))


def smoothstep(e0, e1, x):
    t = max(0.0, min(1.0, (x - e0) / (e1 - e0)))
    return t * t * (3 - 2 * t)


def background():
    img = Image.new("RGB", (W, H))
    px = img.load()
    for y in range(H):
        c = mix(BG_TOP, BG_BOTTOM, y / (H - 1))
        for x in range(W):
            px[x, y] = c
    return img


def mesh_points(rng):
    """A jittered lattice, a bit denser toward the right edge."""
    cols, rows = 22, 7
    pts = []
    for r in range(rows + 1):
        row = []
        for c in range(cols + 1):
            u = c / cols
            x = (0.30 + 0.74 * u ** 0.85) * W
            y = (r / rows) * H * 1.1 - H * 0.05
            if 0 < c < cols and 0 < r < rows:
                x += rng.uniform(-0.35, 0.35) * W / cols
                y += rng.uniform(-0.35, 0.35) * H / rows
            row.append((x, y))
        pts.append(row)
    return pts


def triangles(pts):
    rows, cols = len(pts) - 1, len(pts[0]) - 1
    for r in range(rows):
        for c in range(cols):
            a, b = pts[r][c], pts[r][c + 1]
            d, e = pts[r + 1][c], pts[r + 1][c + 1]
            if (r + c) % 2:
                yield (a, b, e)
                yield (a, e, d)
            else:
                yield (a, b, d)
                yield (b, e, d)


def draw_mesh(img, rng):
    pts = mesh_points(rng)
    fill_layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    wire_layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    fd = ImageDraw.Draw(fill_layer)
    wd = ImageDraw.Draw(wire_layer)
    light = (-0.45, -0.6, 0.66)
    for tri in triangles(pts):
        cx = sum(p[0] for p in tri) / 3 / W
        cy = sum(p[1] for p in tri) / 3 / H
        # how far along the wireframe -> shaded transition this triangle is
        shade_t = smoothstep(0.55, 0.92, cx + rng.uniform(-0.05, 0.05))
        wire_a = smoothstep(0.28, 0.55, cx) * (1 - 0.65 * shade_t)
        if shade_t > 0.02:
            # fake a facet normal from the jitter so neighbouring triangles differ a little
            nx, ny = rng.uniform(-0.6, 0.6), rng.uniform(-0.6, 0.6)
            nz = math.sqrt(max(0.05, 1 - nx * nx - ny * ny))
            lambert = max(0.0, nx * light[0] + ny * light[1] + nz * light[2])
            base = mix(COOL, WARM, smoothstep(0.15, 0.95, cy * 0.6 + (1 - cx) * 0.9))
            col = mix(BG_BOTTOM, base, 0.25 + 0.55 * lambert)
            fd.polygon(tri, fill=col + (int(255 * shade_t),))
        if wire_a > 0.01:
            wd.line(list(tri) + [tri[0]], fill=WIRE + (int(200 * wire_a),), width=SCALE)
    # vertices as small dots where the mesh is still wireframe
    for row in pts:
        for x, y in row:
            a = smoothstep(0.30, 0.55, x / W) * (1 - smoothstep(0.6, 0.85, x / W))
            if a > 0.02:
                r = 2.2 * SCALE
                wd.ellipse((x - r, y - r, x + r, y + r), fill=(170, 186, 208, int(230 * a)))
    img.paste(fill_layer, (0, 0), fill_layer)
    img.paste(wire_layer, (0, 0), wire_layer)


def left_fade(img):
    """Darkens the left side so the text sits on a calm area."""
    shade = Image.new("L", (W, 1))
    for x in range(W):
        shade.putpixel((x, 0), int(255 * (1 - smoothstep(0.36, 0.70, x / W))))
    shade = shade.resize((W, H))
    solid = Image.new("RGB", (W, H), BG_TOP)
    img.paste(solid, (0, 0), shade)


def glow_line(img):
    """A thin accent line under the title, with a soft glow."""
    layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    x0, y = 72 * SCALE, 206 * SCALE
    for i in range(160 * SCALE):
        t = i / (160 * SCALE)
        d.point((x0 + i, y), fill=mix(WARM, COOL, t) + (255,))
        d.point((x0 + i, y + 1), fill=mix(WARM, COOL, t) + (255,))
    glow = layer.filter(ImageFilter.GaussianBlur(4 * SCALE))
    img.paste(glow, (0, 0), glow)
    img.paste(layer, (0, 0), layer)


def text(img):
    d = ImageDraw.Draw(img)
    x = 72 * SCALE
    d.text((x, 112 * SCALE), "Combat Arms Metal Port", font=TITLE_FONT, fill=TEXT)
    d.text((x, 226 * SCALE), "Direct3D 9 on Metal, native on Apple Silicon", font=SUB_FONT, fill=MUTED)
    d.text((x, 270 * SCALE), "arm64  /  macOS 13+  /  unofficial fan project", font=MONO_FONT, fill=(110, 120, 136))


def main():
    rng = random.Random(1709)
    img = background()
    draw_mesh(img, rng)
    left_fade(img)
    glow_line(img)
    text(img)
    img.save(OUT, optimize=True)
    print(f"wrote {OUT} ({W}x{H})")


if __name__ == "__main__":
    main()
