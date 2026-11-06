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


def main() -> int:
    root = Path(__file__).resolve().parents[2]
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else root / "game" / "assets" / "look"
    out.mkdir(parents=True, exist_ok=True)
    rng = np.random.default_rng(SEED)
    macro_texture(rng).save(out / "macro_noise.png")
    water_normal_texture(rng).save(out / "water_normal.png")
    cloud_texture(rng).save(out / "clouds.png")
    star_texture(rng).save(out / "stars.png")
    print(f"wrote look textures to {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
