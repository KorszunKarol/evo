#!/usr/bin/env python3
"""Offline, deterministic look-dev textures for the product viewer.

Everything here is tileable spectral noise synthesised with a fixed seed, so the
shaders never need runtime hash noise (forbidden by the visual-truth gate) and
the images are reproducible bit for bit.

Usage: python3 tools/look/gen_textures.py [out_dir]   (default game/assets/look)
"""
from __future__ import annotations

import sys
from pathlib import Path

import numpy as np
from PIL import Image

SEED = 20261101


def spectral_field(size: int, rng: np.random.Generator, f_lo: float, f_hi: float, beta: float) -> np.ndarray:
    """Tileable band-limited noise in [0, 1]: random phases, 1/f^beta amplitude."""
    fx = np.fft.fftfreq(size) * size
    fy = np.fft.fftfreq(size) * size
    f = np.sqrt(fx[None, :] ** 2 + fy[:, None] ** 2)
    band = np.clip((f - f_lo) / max(f_lo, 1e-6), 0.0, 1.0) * np.clip((f_hi - f) / (0.25 * f_hi), 0.0, 1.0)
    amplitude = np.where(f > 0, band / np.maximum(f, 1.0) ** beta, 0.0)
    phase = rng.uniform(0.0, 2.0 * np.pi, (size, size))
    field = np.real(np.fft.ifft2(amplitude * np.exp(1j * phase)))
    field -= field.min()
    return field / max(field.max(), 1e-9)


def contrast(field: np.ndarray, gain: float) -> np.ndarray:
    return np.clip(0.5 + (field - 0.5) * gain, 0.0, 1.0)


def to_u8(field: np.ndarray) -> np.ndarray:
    return np.clip(np.round(field * 255.0), 0, 255).astype(np.uint8)


def macro_texture(rng: np.random.Generator) -> Image.Image:
    # R: ~4 blobs per tile (meadow patches), G: medium clumps, B: fine breakup,
    # A: ridged veins (dry tracks, strata wobble).
    low = contrast(spectral_field(512, rng, 1.5, 8.0, 1.2), 1.6)
    mid = contrast(spectral_field(512, rng, 6.0, 40.0, 1.0), 1.5)
    high = contrast(spectral_field(512, rng, 30.0, 200.0, 0.6), 1.4)
    ridge = 1.0 - np.abs(spectral_field(512, rng, 3.0, 24.0, 1.1) * 2.0 - 1.0)
    ridge = ridge ** 3
    return Image.fromarray(np.dstack([to_u8(low), to_u8(mid), to_u8(high), to_u8(ridge)]), "RGBA")


def water_normal_texture(rng: np.random.Generator) -> Image.Image:
    size = 512
    # Capillary + gravity ripple band; smooth enough to stay unpixelated when
    # magnified at close range.
    height = spectral_field(size, rng, 3.0, 48.0, 1.6) * 0.75 + spectral_field(size, rng, 20.0, 110.0, 1.0) * 0.25
    dx = (np.roll(height, -1, axis=1) - np.roll(height, 1, axis=1)) * 0.5
    dy = (np.roll(height, -1, axis=0) - np.roll(height, 1, axis=0)) * 0.5
    strength = 38.0
    n = np.dstack([-dx * strength, -dy * strength, np.ones_like(height)])
    n /= np.linalg.norm(n, axis=2, keepdims=True)
    rgb = to_u8(n * 0.5 + 0.5)
    return Image.fromarray(rgb, "RGB")


def cloud_texture(rng: np.random.Generator) -> Image.Image:
    base = spectral_field(512, rng, 1.0, 64.0, 1.35)
    detail = spectral_field(512, rng, 16.0, 160.0, 0.9)
    density = np.clip((base * 0.82 + detail * 0.18 - 0.48) * 3.2, 0.0, 1.0)
    density = density * density * (3.0 - 2.0 * density)
    return Image.fromarray(to_u8(density), "L")


def star_texture(rng: np.random.Generator) -> Image.Image:
    # Equirectangular star field; star count thinned toward the poles so the
    # mapping does not bunch them up.
    w, h = 2048, 1024
    img = np.zeros((h, w), dtype=np.float64)
    count = 2600
    v = rng.uniform(0.0, 1.0, count * 3)
    lat = np.arcsin(v * 2.0 - 1.0)
    rows = ((0.5 - lat / np.pi) * (h - 1)).astype(int)
    cols = rng.integers(0, w, count * 3)
    keep = rows < h // 2  # upper hemisphere only
    rows, cols = rows[keep][:count], cols[keep][:count]
    mags = rng.power(5.0, rows.size) ** 3
    yy, xx = np.mgrid[-2:3, -2:3]
    for r, c, m in zip(rows, cols, mags):
        sigma = 0.55 + 0.6 * m
        blob = np.exp(-(xx ** 2 + yy ** 2) / (2.0 * sigma ** 2)) * (0.25 + 0.75 * m)
        r0, c0 = r - 2, c - 2
        if r0 < 0 or r0 + 5 > h:
            continue
        cs = (np.arange(5) + c0) % w
        img[r0:r0 + 5][:, cs] = np.maximum(img[r0:r0 + 5][:, cs], blob)
    return Image.fromarray(to_u8(np.clip(img, 0.0, 1.0)), "L")


def root_texture(rng: np.random.Generator) -> Image.Image:
    """Soil cross-section root traces, tileable along x.

    The tile spans 4 m of cliff face by 2 m of depth. R: branching roots growing
    down from the surface (the shader masks them by each real plant's root
    envelope, so deeper branches only appear under large plants). G: per-root age
    for colour variation. B: the fine fibrous turf mat in the top ~25 cm.
    """
    from PIL import ImageDraw

    w, h, ss = 1024, 512, 2
    roots = Image.new("L", (w * ss, h * ss), 0)
    age = Image.new("L", (w * ss, h * ss), 0)
    turf = Image.new("L", (w * ss, h * ss), 0)
    dr, da, dt = ImageDraw.Draw(roots), ImageDraw.Draw(age), ImageDraw.Draw(turf)

    def line(draw, a, b, width, value):
        # Draw three times so the tile wraps seamlessly in x.
        for shift in (-w * ss, 0, w * ss):
            draw.line([(a[0] + shift, a[1]), (b[0] + shift, b[1])], fill=value, width=max(1, int(width)))

    def grow(x, y, angle, width, depth_left, tone):
        while depth_left > 0 and width >= 0.8:
            step = rng.uniform(5.0, 11.0) * ss
            angle += rng.normal(0.0, 0.32)
            angle = float(np.clip(angle, 0.15 * np.pi, 0.85 * np.pi))  # keep growing downward
            nx, ny = x + np.cos(angle) * step, y + np.sin(angle) * step
            line(dr, (x, y), (nx, ny), width, 255)
            line(da, (x, y), (nx, ny), width, tone)
            x, y = nx, ny
            depth_left -= step
            width *= rng.uniform(0.94, 0.985)
            if rng.uniform() < 0.11:
                grow(x, y, angle + rng.choice([-1.0, 1.0]) * rng.uniform(0.4, 0.9), width * 0.62, depth_left * 0.7, tone)

    for i in range(26):
        x = (i + rng.uniform(-0.35, 0.35)) * (w * ss / 26)
        tone = int(rng.uniform(70, 255))
        grow(x, 0.0, np.pi / 2 + rng.normal(0.0, 0.25), rng.uniform(3.0, 7.5) * ss, rng.uniform(0.55, 1.0) * h * ss, tone)
    for i in range(900):
        x = rng.uniform(0, w * ss)
        y0 = rng.uniform(0, 6) * ss
        length = rng.uniform(12, 64) * ss
        a = np.pi / 2 + rng.normal(0.0, 0.5)
        line(dt, (x, y0), (x + np.cos(a) * length, y0 + np.sin(a) * length), rng.uniform(0.8, 2.0) * ss, int(rng.uniform(120, 255)))
    small = [im.resize((w, h), Image.Resampling.LANCZOS) for im in (roots, age, turf)]
    return Image.merge("RGB", small)


def cumulus_texture(rng: np.random.Generator) -> Image.Image:
    """Tileable cumulus-sea heightfield (R) and per-puff shading jitter (G).

    Clouds are built the way they look: clusters of billows (spherical caps)
    stacked into cauliflower heads, merged by max, with a little fbm on top so
    edges are not perfect spheres. Heights are normalised to [0, 1].
    """
    size = 1024
    SKIRT = 1.9
    yy, xx = np.mgrid[0:size, 0:size].astype(np.float32)
    height = np.zeros((size, size), np.float32)
    jitter = np.zeros((size, size), np.float32)

    def cap(cx: float, cy: float, r: float, top: float, tone: float) -> None:
        # The dome continues into a skirt out to SKIRT*r so no billow stands on a
        # vertical wall (the raymarch shows walls as streaked curtains).
        reach = r * SKIRT
        x0, x1 = int(cx - reach) - 1, int(cx + reach) + 2
        y0, y1 = int(cy - reach) - 1, int(cy + reach) + 2
        xs = np.arange(x0, x1) % size
        ys = np.arange(y0, y1) % size
        gx = np.arange(x0, x1, dtype=np.float32) - cx
        gy = np.arange(y0, y1, dtype=np.float32)[:, None] - cy
        d2 = (gx[None, :] ** 2 + gy ** 2) / (r * r)
        # Dome of radius r peaking at `top`; billow height scales with its radius.
        # Near-hemispherical billows in metre space: the shader maps the tile to
        # ~800 m and the layer to ~110 m, so a radius r px rises r/size*800/110.
        rise = r / size * 7.3
        rim = top - rise
        t = np.clip((np.sqrt(d2) - 1.0) / (SKIRT - 1.0), 0.0, 1.0)
        skirt = rim * (1.0 - t * t * (3.0 - 2.0 * t))
        h = np.where(d2 < 1.0, top - rise * (1.0 - np.sqrt(np.clip(1.0 - d2, 0.0, 1.0))), skirt)
        block = height[np.ix_(ys, xs)]
        win = h > block
        block[win] = h[win]
        height[np.ix_(ys, xs)] = block
        jb = jitter[np.ix_(ys, xs)]
        jb[win] = tone
        jitter[np.ix_(ys, xs)] = jb

    heads = 70
    for _ in range(heads):
        cx, cy = rng.uniform(0, size, 2)
        base_r = rng.uniform(40, 110)
        top = rng.uniform(0.55, 0.95)
        for k in range(int(rng.integers(6, 14))):
            ang = rng.uniform(0, 2 * np.pi)
            dist = rng.uniform(0.0, 1.0) * base_r
            r = base_r * rng.uniform(0.35, 0.8) * (1.0 - 0.4 * dist / base_r)
            cap(cx + np.cos(ang) * dist, cy + np.sin(ang) * dist, r, top * (1.0 - 0.35 * dist / base_r), rng.uniform(0.2, 1.0))
            # Small billows on top of the big ones: the cauliflower.
            for _ in range(3):
                a2 = rng.uniform(0, 2 * np.pi)
                cap(cx + np.cos(ang) * dist + np.cos(a2) * r * 0.6, cy + np.sin(ang) * dist + np.sin(a2) * r * 0.6,
                    r * rng.uniform(0.25, 0.45), top * (1.0 - 0.35 * dist / base_r) + 0.02, rng.uniform(0.2, 1.0))
    # Low stratus floor between the heads so the sea never shows holes to nothing.
    floor = spectral_field(size, rng, 2.0, 24.0, 1.2) * 0.22 + 0.04
    height = np.maximum(height, floor.astype(np.float32))
    height += (spectral_field(size, rng, 40.0, 220.0, 0.8).astype(np.float32) - 0.5) * 0.02
    height = np.clip(height, 0.0, 1.0)
    return Image.fromarray(np.dstack([to_u8(height), to_u8(jitter), to_u8(np.zeros_like(height))]), "RGB")


def brush_texture(rng: np.random.Generator) -> Image.Image:
    """Tileable painterly breakup: overlapping soft brush dabs of random value.

    R: dabs along one dominant direction, G: across it, B: large soft blotches.
    Used to break terrain colour into painted strokes instead of photo grain.
    """
    from PIL import ImageDraw, ImageFilter

    size, ss = 512, 2
    layers = []
    for angle_base, count, length, width in ((0.35, 5200, 18, 7), (1.9, 5200, 14, 6), (0.0, 900, 60, 46)):
        im = Image.new("L", (size * ss, size * ss), 128)
        draw = ImageDraw.Draw(im)
        for _ in range(count):
            x, y = rng.uniform(0, size * ss, 2)
            a = angle_base + rng.normal(0, 0.25)
            l = length * ss * rng.uniform(0.6, 1.4)
            w = max(1, int(width * ss * rng.uniform(0.6, 1.3)))
            v = int(np.clip(rng.normal(128, 46), 0, 255))
            dx, dy = np.cos(a) * l * 0.5, np.sin(a) * l * 0.5
            for sx in (-size * ss, 0, size * ss):
                for sy in (-size * ss, 0, size * ss):
                    draw.line([(x - dx + sx, y - dy + sy), (x + dx + sx, y + dy + sy)], fill=v, width=w)
        im = im.filter(ImageFilter.GaussianBlur(ss * 1.2)).resize((size, size), Image.Resampling.LANCZOS)
        layers.append(im)
    return Image.merge("RGB", layers)


def clump_texture(rng: np.random.Generator) -> Image.Image:
    """Tileable Voronoi clumps for ground cover (Ghost of Tsushima style clumping).

    R: per-clump random value (height / hue / mixture), G/B: vector from the texel
    to its clump centre, as 0.5 + offset / (2 * CLUMP_REACH) in tile units, so blades
    can lean away from the centre like a real tussock. A: distance to the centre.
    """
    size = 512
    count = 260
    reach = 0.06
    pts = rng.uniform(0.0, 1.0, (count, 2))
    vals = rng.uniform(0.0, 1.0, count)
    yy, xx = (np.mgrid[0:size, 0:size].astype(np.float32) + 0.5) / size
    best = np.full((size, size), np.inf, np.float32)
    rv = np.zeros((size, size), np.float32)
    dx = np.zeros((size, size), np.float32)
    dy = np.zeros((size, size), np.float32)
    for (px, py), v in zip(pts, vals):
        ox = (px - xx + 0.5) % 1.0 - 0.5
        oy = (py - yy + 0.5) % 1.0 - 0.5
        d = ox * ox + oy * oy
        win = d < best
        best[win] = d[win]
        rv[win] = v
        dx[win] = ox[win]
        dy[win] = oy[win]
    dist = np.sqrt(best) / reach
    enc = lambda o: np.clip(0.5 - o / (2.0 * reach), 0.0, 1.0)  # vector centre -> texel
    return Image.fromarray(np.dstack([to_u8(rv), to_u8(enc(dx)), to_u8(enc(dy)), to_u8(np.clip(dist, 0, 1))]), "RGBA")


def gust_texture(rng: np.random.Generator) -> Image.Image:
    """Tileable gust field: R broad gust fronts, G finer turbulence for flutter."""
    fronts = contrast(spectral_field(256, rng, 1.0, 6.0, 1.4), 1.8)
    flutter = spectral_field(256, rng, 6.0, 40.0, 0.8)
    return Image.fromarray(np.dstack([to_u8(fronts), to_u8(flutter), to_u8(np.zeros_like(fronts))]), "RGB")


def blade_texture(rng: np.random.Generator) -> Image.Image:
    """Painted shading for one grass blade, sampled as (across, along) = (u, v).

    R: across-blade form: a lit midrib ridge, darker margins (a folded leaf).
    G: lengthwise brush strokes (veins), varying per column.
    B: soft mottling along the blade (sun flecks, wear).
    v = 0 is the root, v = 1 the tip. Not tileable across u.
    """
    w, h = 64, 256
    u = (np.arange(w, dtype=np.float32) + 0.5) / w * 2.0 - 1.0
    ridge = 1.0 - np.abs(u) ** 1.6
    margin = 1.0 - 0.55 * np.clip((np.abs(u) - 0.72) / 0.28, 0.0, 1.0)
    form = np.clip(0.35 + 0.65 * ridge * margin, 0.0, 1.0)[None, :].repeat(h, 0)
    veins = np.zeros((h, w), np.float32)
    for _ in range(9):
        x = rng.uniform(0.15, 0.85) * w
        width = rng.uniform(0.8, 2.2)
        strength = rng.uniform(0.25, 0.6)
        veins += strength * np.exp(-((np.arange(w) - x) ** 2) / (2 * width ** 2))[None, :]
    along = spectral_field(256, rng, 1.0, 40.0, 1.2)[:, :w]
    veins = np.clip(veins * (0.7 + 0.3 * contrast(along, 1.0)), 0.0, 1.0)
    mottle = contrast(spectral_field(256, rng, 2.0, 18.0, 1.6)[:, :w], 1.4)
    rgb = np.stack([form, veins, mottle], -1)
    return Image.fromarray(to_u8(rgb))


def main() -> int:
    root = Path(__file__).resolve().parents[2]
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else root / "game" / "assets" / "look"
    out.mkdir(parents=True, exist_ok=True)
    rng = np.random.default_rng(SEED)
    macro_texture(rng).save(out / "macro_noise.png")
    water_normal_texture(rng).save(out / "water_normal.png")
    cloud_texture(rng).save(out / "clouds.png")
    star_texture(rng).save(out / "stars.png")
    # Later generators get their own streams so earlier textures stay bit-identical.
    root_texture(np.random.default_rng(SEED + 1)).save(out / "soil_roots.png")
    cumulus_texture(np.random.default_rng(SEED + 2)).save(out / "cumulus.png")
    brush_texture(np.random.default_rng(SEED + 3)).save(out / "brush.png")
    clump_texture(np.random.default_rng(SEED + 4)).save(out / "clumps.png")
    gust_texture(np.random.default_rng(SEED + 5)).save(out / "gust.png")
    blade_texture(np.random.default_rng(SEED + 6)).save(out / "blade.png")
    print(f"wrote look textures to {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
