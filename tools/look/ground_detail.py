#!/usr/bin/env python3
"""Close-range painted ground detail for look_terrain (deterministic, tileable).

    tools/look/ground_detail.py [OUT_PNG]   (default game/assets/look/ground_detail.png)

The ground kit reads well from the orbit camera but smears at 4 m. This adds the
detail a painter puts in the foreground: wind ripples and pebbles in sand, clods
and grass stubble in meadow soil, leaves and twigs in forest litter, glossy
patches in mud. Each class is a neutral modulation map (mean ~0.5 per channel)
that look_terrain multiplies into the existing albedo (x2) near the camera, so
it adds structure without changing the palette. Packed 2x2 into one 2048 atlas:
sand | soil / litter | mud. AMBIENT appearance only.
"""
from __future__ import annotations

import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter
from scipy import ndimage

SEED = 20261107
SIZE = 1024
ROOT = Path(__file__).resolve().parents[2]


class Tile:
    """Tileable canvas of modulation colour (0.5 = no change). Shapes wrap around."""

    def __init__(self, rng: np.random.Generator):
        self.rng = rng
        self.rgb = np.full((SIZE, SIZE, 3), 0.5, np.float32)

    def blob(self, cx: float, cy: float, rx: float, ry: float, angle: float, color: tuple, rim: float = 0.0,
             light: float = 0.0) -> None:
        """Soft ellipse (pebble, clod, leaf) painted with a lit top-left and a dark rim."""
        reach = int(max(rx, ry)) + 3
        for ox in (-SIZE, 0, SIZE):
            for oy in (-SIZE, 0, SIZE):
                x, y = cx + ox, cy + oy
                if x + reach < 0 or x - reach >= SIZE or y + reach < 0 or y - reach >= SIZE:
                    continue
                x0, x1 = max(int(x) - reach, 0), min(int(x) + reach, SIZE)
                y0, y1 = max(int(y) - reach, 0), min(int(y) + reach, SIZE)
                yy, xx = np.mgrid[y0:y1, x0:x1].astype(np.float32)
                dx, dy = xx - x, yy - y
                ca, sa = math.cos(angle), math.sin(angle)
                u = (dx * ca + dy * sa) / rx
                v = (-dx * sa + dy * ca) / ry
                d = np.sqrt(u * u + v * v)
                a = np.clip((1.0 - d) * 3.0, 0.0, 1.0)
                shade = 1.0 + light * np.clip(-(dx + dy) / (rx + ry), -1.0, 1.0) - rim * np.clip(d - 0.6, 0.0, 1.0) * 2.0
                col = np.array(color, np.float32)[None, None, :] * shade[..., None]
                region = self.rgb[y0:y1, x0:x1]
                self.rgb[y0:y1, x0:x1] = region * (1.0 - a[..., None]) + col * a[..., None]

    def field(self, scale: float, gain: float, sigma: float) -> None:
        """Broad tileable value variation (wrap-mode blur of white noise)."""
        n = ndimage.gaussian_filter(self.rng.normal(0.0, 1.0, (SIZE, SIZE)).astype(np.float32), sigma, mode='wrap')
        n /= max(np.abs(n).max(), 1e-6)
        self.rgb *= (1.0 + n * gain)[..., None] * scale

    def image(self) -> Image.Image:
        grain = ndimage.gaussian_filter(self.rng.normal(0, 1, (SIZE, SIZE)).astype(np.float32), 0.8, mode='wrap')
        rgb = self.rgb * (1.0 + 0.03 * grain[..., None])
        return Image.fromarray(np.clip(rgb * 255.0, 0, 255).astype(np.uint8))


def sand(rng: np.random.Generator) -> Image.Image:
    t = Tile(rng)
    # Wind ripples: wavy bands, lit crest / shaded trough (wraps: integer frequencies).
    yy, xx = np.mgrid[0:SIZE, 0:SIZE].astype(np.float32) / SIZE
    warp = 0.03 * np.sin(2 * np.pi * (xx * 3 + yy * 2)) + 0.02 * np.sin(2 * np.pi * (xx * 7 - yy * 5))
    ripple = np.sin(2 * np.pi * (yy * 22 + xx * 4 + warp * 22))
    t.rgb *= (1.0 + 0.08 * ripple)[..., None]
    t.field(1.0, 0.06, 40)
    for _ in range(420):
        r = rng.uniform(3, 9) if rng.random() < 0.85 else rng.uniform(10, 18)
        tone = rng.uniform(0.38, 0.62)
        t.blob(rng.uniform(0, SIZE), rng.uniform(0, SIZE), r, r * rng.uniform(0.6, 0.95), rng.uniform(0, math.pi),
               (tone * 1.02, tone, tone * 0.95), rim=0.25, light=0.3)
    for _ in range(40):  # pale shell flecks
        t.blob(rng.uniform(0, SIZE), rng.uniform(0, SIZE), rng.uniform(4, 8), rng.uniform(2, 4), rng.uniform(0, math.pi),
               (0.68, 0.66, 0.62), light=0.2)
    return t.image()


def soil(rng: np.random.Generator) -> Image.Image:
    t = Tile(rng)
    t.field(1.0, 0.12, 18)
    for _ in range(700):  # clods
        r = rng.uniform(5, 14)
        tone = rng.uniform(0.36, 0.56)
        t.blob(rng.uniform(0, SIZE), rng.uniform(0, SIZE), r, r * rng.uniform(0.5, 0.9), rng.uniform(0, math.pi),
               (tone * 1.03, tone, tone * 0.92), rim=0.35, light=0.35)
    img = Image.new('L', (SIZE, SIZE), 0)
    d = ImageDraw.Draw(img)
    for _ in range(900):  # short green stubble strokes
        x, y = rng.uniform(0, SIZE), rng.uniform(0, SIZE)
        ang = rng.normal(-math.pi / 2, 0.6)
        ln = rng.uniform(8, 22)
        d.line([(x, y), (x + math.cos(ang) * ln, y + math.sin(ang) * ln)], fill=255, width=2)
    a = np.asarray(img.filter(ImageFilter.GaussianBlur(0.6))).astype(np.float32)[..., None] / 255.0
    t.rgb = t.rgb * (1 - a) + np.array([0.46, 0.58, 0.40], np.float32) * a
    return t.image()


def litter(rng: np.random.Generator) -> Image.Image:
    t = Tile(rng)
    t.field(0.95, 0.15, 24)
    for _ in range(1100):  # fallen leaves, ochre to olive to brown
        r = rng.uniform(9, 20)
        hue = rng.random()
        col = (0.58, 0.50, 0.34) if hue < 0.4 else (0.50, 0.52, 0.36) if hue < 0.7 else (0.46, 0.38, 0.30)
        t.blob(rng.uniform(0, SIZE), rng.uniform(0, SIZE), r, r * 0.42, rng.uniform(0, math.pi), col, rim=0.3, light=0.3)
    img = Image.new('L', (SIZE, SIZE), 0)
    d = ImageDraw.Draw(img)
    for _ in range(70):  # twigs
        x, y = rng.uniform(0, SIZE), rng.uniform(0, SIZE)
        ang = rng.uniform(0, math.tau)
        ln = rng.uniform(40, 110)
        d.line([(x, y), (x + math.cos(ang) * ln, y + math.sin(ang) * ln)], fill=255, width=3)
    a = np.asarray(img.filter(ImageFilter.GaussianBlur(0.7))).astype(np.float32)[..., None] / 255.0
    t.rgb = t.rgb * (1 - a) + np.array([0.36, 0.30, 0.24], np.float32) * a
    return t.image()


def mud(rng: np.random.Generator) -> Image.Image:
    t = Tile(rng)
    t.field(1.0, 0.18, 30)
    for _ in range(160):  # glossy wet patches (lighter, slightly cool)
        r = rng.uniform(14, 40)
        t.blob(rng.uniform(0, SIZE), rng.uniform(0, SIZE), r, r * rng.uniform(0.4, 0.8), rng.uniform(0, math.pi),
               (0.53, 0.54, 0.55), light=0.1)
    for _ in range(300):  # pebbles and grit
        r = rng.uniform(3, 7)
        tone = rng.uniform(0.40, 0.58)
        t.blob(rng.uniform(0, SIZE), rng.uniform(0, SIZE), r, r * 0.8, rng.uniform(0, math.pi), (tone, tone, tone),
               rim=0.3, light=0.3)
    return t.image()


def main() -> int:
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / 'game/assets/look/ground_detail.png'
    atlas = Image.new('RGB', (SIZE * 2, SIZE * 2))
    for i, make in enumerate([sand, soil, litter, mud]):
        atlas.paste(make(np.random.default_rng(SEED + i)), ((i % 2) * SIZE, (i // 2) * SIZE))
    atlas.save(out)
    print(f'wrote {out}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
