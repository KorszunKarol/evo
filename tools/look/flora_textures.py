#!/usr/bin/env python3
"""Painted texture atlases for the Painted World plant kit (deterministic).

    tools/look/flora_textures.py [OUT_DIR]     (default .local/look/flora_src)

Each texture is drawn shape by shape the way a painter blocks foliage: a leaf is a
filled silhouette with a base-to-tip value gradient, a lighter midrib, darker
margins and per-leaf hue jitter, all in the art bible palette (light yellow-green,
teal shade). RGB under transparent texels is bled from the nearest leaf so mips
never fade to white. tools/look/blender/flora_kit.py maps them onto low-poly
meshes; these are AMBIENT appearance only (the sim decides size, cover, state).
"""
from __future__ import annotations

import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter
from scipy import ndimage

SEED = 20261107
ROOT = Path(__file__).resolve().parents[2]

# Art bible palette (sRGB): deep teal-green shade .. warm yellow-green light.
SHADE = np.array([38, 74, 58], np.float32)
MID = np.array([86, 132, 52], np.float32)
LIGHT = np.array([178, 196, 92], np.float32)
DRY = np.array([168, 132, 70], np.float32)


def ramp(t: np.ndarray) -> np.ndarray:
    """Painted value ramp: shade -> mid -> light, t in [0, 1]."""
    t = np.clip(t, 0.0, 1.0)[..., None]
    low = SHADE + (MID - SHADE) * np.clip(t * 2.0, 0.0, 1.0)
    return low + (LIGHT - MID) * np.clip(t * 2.0 - 1.0, 0.0, 1.0)


class Canvas:
    """Float RGBA canvas; leaves are composited front to back with soft edges."""

    def __init__(self, w: int, h: int, rng: np.random.Generator):
        self.w, self.h, self.rng = w, h, rng
        self.rgb = np.zeros((h, w, 3), np.float32)
        self.a = np.zeros((h, w), np.float32)

    def leaf(self, base: tuple[float, float], tip: tuple[float, float], width: float, value: float,
             hue: float = 0.0, shape: str = 'lance', dry: float = 0.0) -> None:
        bx, by = base
        tx, ty = tip
        length = math.hypot(tx - bx, ty - by)
        if length < 2:
            return
        ux, uy = (tx - bx) / length, (ty - by) / length
        nx, ny = -uy, ux
        # Silhouette polygon along the leaf axis.
        pts_l, pts_r = [], []
        for i in range(25):
            s = i / 24
            if shape == 'lance':
                half = width * math.sin(math.pi * min(1.0, s * 1.05)) ** 0.8 * (1.0 - 0.35 * s)
            elif shape == 'ovate':
                half = width * math.sin(math.pi * s) ** 0.6 * (1.15 - 0.4 * s)
            else:  # blade
                half = width * (1.0 - s) ** 0.9
            cx, cy = bx + ux * length * s, by + uy * length * s
            pts_l.append((cx + nx * half, cy + ny * half))
            pts_r.append((cx - nx * half, cy - ny * half))
        poly = pts_l + pts_r[::-1]
        x0 = max(int(min(p[0] for p in poly)) - 2, 0)
        y0 = max(int(min(p[1] for p in poly)) - 2, 0)
        x1 = min(int(max(p[0] for p in poly)) + 3, self.w)
        y1 = min(int(max(p[1] for p in poly)) + 3, self.h)
        if x1 <= x0 or y1 <= y0:
            return
        mask_img = Image.new('L', (x1 - x0, y1 - y0), 0)
        ImageDraw.Draw(mask_img).polygon([(p[0] - x0, p[1] - y0) for p in poly], fill=255)
        mask = np.asarray(mask_img.filter(ImageFilter.GaussianBlur(0.6))).astype(np.float32) / 255.0
        yy, xx = np.mgrid[y0:y1, x0:x1].astype(np.float32)
        along = np.clip(((xx - bx) * ux + (yy - by) * uy) / length, 0.0, 1.0)
        across = ((xx - bx) * nx + (yy - by) * ny) / max(width, 1.0)
        # Value: darker at the base, light toward the tip; one side catches light.
        v = value + 0.28 * along - 0.12 + 0.10 * np.clip(across, -1.0, 1.0)
        midrib = np.exp(-(across * 3.2) ** 2) * 0.16 * (1.0 - along * 0.6)
        margin = np.clip(np.abs(across) - 0.55, 0.0, 1.0) * 0.5
        col = ramp(v + midrib - margin)
        col *= np.array([1.0 + hue * 0.08, 1.0, 1.0 - hue * 0.10], np.float32)
        if dry > 0.0:
            col = col * (1.0 - dry * along[..., None]) + DRY * dry * along[..., None]
        # Composite over what is already there (later leaves are in front).
        a = mask
        self.rgb[y0:y1, x0:x1] = self.rgb[y0:y1, x0:x1] * (1.0 - a[..., None]) + col * a[..., None]
        self.a[y0:y1, x0:x1] = np.maximum(self.a[y0:y1, x0:x1], a)

    def stroke(self, pts: list[tuple[float, float]], width: float, color: np.ndarray) -> None:
        img = Image.new('L', (self.w, self.h), 0)
        ImageDraw.Draw(img).line(pts, fill=255, width=max(1, int(width)), joint='curve')
        a = np.asarray(img.filter(ImageFilter.GaussianBlur(0.5))).astype(np.float32) / 255.0
        self.rgb = self.rgb * (1.0 - a[..., None]) + color * a[..., None]
        self.a = np.maximum(self.a, a)

    def save(self, path: Path) -> None:
        """Paint grain, then bleed RGB into transparent texels (mip-safe)."""
        grain = ndimage.gaussian_filter(self.rng.normal(0.0, 1.0, (self.h, self.w)).astype(np.float32), 1.2)
        rgb = self.rgb * (1.0 + 0.06 * grain[..., None])
        solid = self.a > 0.5
        if solid.any():
            _, indices = ndimage.distance_transform_edt(~solid, return_indices=True)
            iy, ix = indices
            rgb = np.where(solid[..., None], rgb, rgb[iy, ix])
        out = np.dstack([np.clip(rgb, 0, 255), np.clip(self.a * 255.0, 0, 255)]).astype(np.uint8)
        Image.fromarray(out, 'RGBA').save(path)


def fern_frond(rng: np.random.Generator) -> Canvas:
    """One pinnate frond, rachis bottom (base) to top (tip), for a curved strip."""
    c = Canvas(256, 1024, rng)
    pairs = 22
    for i in range(pairs):
        s = (i + 0.5) / pairs
        y = 1000 - s * 960
        span = 118 * math.sin(math.pi * min(1.0, s * 1.08 + 0.05)) ** 0.7 * (1.0 - 0.25 * s)
        for side in (-1, 1):
            tip = (128 + side * span, y - 26 - 18 * s)
            c.leaf((128, y), tip, width=15 * (1.0 - 0.35 * s) + 4, value=0.42 + 0.1 * rng.random(),
                   hue=rng.uniform(-1, 1), shape='lance', dry=0.25 if rng.random() < 0.08 else 0.0)
    c.stroke([(128, 1020), (128, 30)], 5, np.array([92, 112, 48], np.float32))
    return c


def leaf_cluster(rng: np.random.Generator, dense: bool, value_shift: float, hue_shift: float) -> Canvas:
    """A rounded cluster of ovate leaves for shrub and bush crown cards."""
    c = Canvas(512, 512, rng)
    count = 340 if dense else 240
    for k in range(count):
        # Back to front: early leaves are inner/back (darker), later ones front (lighter).
        depth = k / count
        # Fill the disc evenly; front leaves sit a little more central and higher.
        r = 200 * math.sqrt(rng.random()) * (1.0 - 0.2 * depth)
        ang = rng.uniform(0, math.tau)
        bx, by = 256 + r * math.cos(ang), 270 + r * math.sin(ang) * 0.85
        # Leaves radiate outward, except near the centre where they point anywhere.
        out_ang = ang + rng.uniform(-0.7, 0.7) if r > 80 else rng.uniform(0, math.tau)
        length = rng.uniform(34, 58)
        tip = (bx + math.cos(out_ang) * length, by + math.sin(out_ang) * length - 6)
        top_light = 0.5 - 0.5 * (by - 60) / 420
        c.leaf((bx, by), tip, width=length * 0.32, value=0.18 + 0.38 * depth + 0.25 * top_light + value_shift,
               hue=rng.uniform(-1, 1) + hue_shift, shape='ovate', dry=0.35 if rng.random() < 0.05 else 0.0)
    return c


def reed_clump(rng: np.random.Generator) -> Canvas:
    """Upright reed blades and cattail heads, base at the bottom edge."""
    c = Canvas(512, 1024, rng)
    for _ in range(34):
        x = 256 + rng.normal(0, 70)
        lean = rng.normal(0, 70)
        top = rng.uniform(60, 420)
        c.leaf((x, 1020), (x + lean, top), width=rng.uniform(7, 12), value=0.35 + 0.25 * rng.random(),
               hue=rng.uniform(-1, 0.5), shape='blade', dry=0.3 if rng.random() < 0.2 else 0.0)
    for _ in range(7):
        x = 256 + rng.normal(0, 60)
        top = rng.uniform(40, 200)
        c.stroke([(x, 1020), (x + rng.normal(0, 12), top + 80)], 4, np.array([108, 120, 60], np.float32))
        c.leaf((x, top + 85), (x, top), width=9, value=0.0, shape='lance')
        head = np.array([112, 72, 42], np.float32)
        c.stroke([(x, top + 80), (x, top + 12)], 14, head)
    return c


def grass_clump(rng: np.random.Generator) -> Canvas:
    """A fan of grass blades, base at the bottom centre."""
    c = Canvas(512, 512, rng)
    for _ in range(60):
        ang = rng.normal(-math.pi / 2, 0.55)
        length = rng.uniform(180, 470)
        bx = 256 + rng.normal(0, 22)
        tip = (bx + math.cos(ang) * length, 508 + math.sin(ang) * length)
        c.leaf((bx, 508), tip, width=rng.uniform(5, 9), value=0.3 + 0.35 * rng.random(), hue=rng.uniform(-1, 1),
               shape='blade', dry=0.45 if rng.random() < 0.12 else 0.0)
    return c


def bark(rng: np.random.Generator) -> Image.Image:
    h, w = 256, 64
    noise = ndimage.gaussian_filter(rng.normal(0, 1, (h, w)), (6, 1.2))
    noise = (noise - noise.min()) / (noise.max() - noise.min())
    base = np.array([92, 70, 48], np.float32)
    rgb = base * (0.7 + 0.5 * noise[..., None])
    return Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8))


def main() -> int:
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / '.local/look/flora_src'
    out.mkdir(parents=True, exist_ok=True)
    fern_frond(np.random.default_rng(SEED)).save(out / 'fern_frond.png')
    # Shoreline shrub: darker, cooler olive; bush: brighter, warmer. Species read apart.
    leaf_cluster(np.random.default_rng(SEED + 1), dense=False, value_shift=-0.1, hue_shift=-1.2).save(out / 'shrub_leaves.png')
    leaf_cluster(np.random.default_rng(SEED + 2), dense=True, value_shift=0.04, hue_shift=0.8).save(out / 'bush_leaves.png')
    reed_clump(np.random.default_rng(SEED + 3)).save(out / 'reeds.png')
    grass_clump(np.random.default_rng(SEED + 4)).save(out / 'grass_clump.png')
    bark(np.random.default_rng(SEED + 5)).save(out / 'bark.png')
    print(f'wrote flora textures to {out}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
