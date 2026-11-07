#!/usr/bin/env python3
"""Painted ground texture kit for the terrain splat shader.

    tools/look/texture_kit.py            # fetch (cached), paint, write game/assets/look/kit/

Sources are CC0 Poly Haven scans (cached in .local/look/kit_raw). Each scan is
turned into painted art with a Kuwahara filter (flat brush-like value shapes with
crisp edges), then its mean colour and contrast are matched to one shared linear
palette so eleven scans read as one hand-painted world. The layer order below is
the Texture2DArray layer index used by look_terrain.gdshader; keep them in sync.
"""
from __future__ import annotations

from pathlib import Path

import numpy as np
import requests
from PIL import Image
from scipy import ndimage

ROOT = Path(__file__).resolve().parents[2]
RAW = ROOT / '.local/look/kit_raw'
OUT = ROOT / 'game/assets/look/kit'
SIZE = 1024

# name: (poly haven id, target linear mean albedo, value contrast, kept scan hue 0..1, kuwahara radius px)
KIT = {
    'meadow':      ('leafy_grass',          (0.13, 0.30, 0.035), 1.00, 0.35, 5),
    'meadow_dry':  ('withered_grass',       (0.30, 0.29, 0.07),  0.95, 0.45, 5),
    'meadow_lush': ('sparse_grass',         (0.07, 0.23, 0.04),  0.90, 0.30, 5),
    'forest_leaf': ('forest_leaves_02',     (0.15, 0.12, 0.04),  0.95, 0.55, 4),
    'forest_moss': ('forest_floor',         (0.06, 0.17, 0.04),  0.85, 0.15, 4),
    'wetland':     ('brown_mud_leaves_01',  (0.08, 0.10, 0.05),  0.90, 0.60, 4),
    'alpine':      ('aerial_grass_rock',    (0.17, 0.21, 0.09),  0.85, 0.25, 4),
    'rock':        ('lichen_rock',          (0.30, 0.27, 0.22),  0.60, 0.45, 4),
    'sand':        ('coast_sand_01',        (0.50, 0.42, 0.26),  0.85, 0.60, 4),
    'mud':         ('brown_mud',            (0.12, 0.09, 0.055), 0.90, 0.60, 4),
    'lakebed':     ('river_small_rocks',    (0.19, 0.21, 0.15),  0.90, 0.50, 3),
}


def fetch(asset: str, kind: str) -> Path:
    path = RAW / f'{asset}_{kind}.jpg'
    if not path.exists():
        files = requests.get(f'https://api.polyhaven.com/files/{asset}', timeout=60).json()
        url = files[kind]['1k']['jpg']['url']
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(requests.get(url, timeout=120).content)
    return path


def srgb_to_linear(c: np.ndarray) -> np.ndarray:
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def linear_to_srgb(c: np.ndarray) -> np.ndarray:
    c = np.clip(c, 0.0, 1.0)
    return np.where(c <= 0.0031308, c * 12.92, 1.055 * c ** (1 / 2.4) - 0.055)


def kuwahara(img: np.ndarray, r: int) -> np.ndarray:
    """Classic 4-quadrant Kuwahara on a tileable image (wrap mode keeps it seamless)."""
    lum = img @ np.array([0.2126, 0.7152, 0.0722])
    size = r + 1
    best_var = np.full(lum.shape, np.inf)
    out = np.zeros_like(img)
    for oy in (-r // 2, r // 2):
        for ox in (-r // 2, r // 2):
            shift = (oy, ox)
            mean_l = ndimage.shift(ndimage.uniform_filter(lum, size, mode='wrap'), shift, mode='grid-wrap', order=0)
            mean_l2 = ndimage.shift(ndimage.uniform_filter(lum * lum, size, mode='wrap'), shift, mode='grid-wrap', order=0)
            var = mean_l2 - mean_l * mean_l
            mean_c = np.stack([ndimage.shift(ndimage.uniform_filter(img[..., k], size, mode='wrap'), shift,
                                             mode='grid-wrap', order=0) for k in range(3)], -1)
            win = var < best_var
            best_var[win] = var[win]
            out[win] = mean_c[win]
    return out


def paint(name: str, asset: str, target: tuple, gain: float, hue: float, radius: int) -> None:
    src = np.asarray(Image.open(fetch(asset, 'Diffuse')).convert('RGB').resize((SIZE, SIZE), Image.Resampling.LANCZOS)) / 255.0
    lin = srgb_to_linear(src)
    # Two passes: broad strokes, then a small one to round off stroke corners.
    lin = kuwahara(kuwahara(lin, radius), max(2, radius // 2))
    mean = lin.reshape(-1, 3).mean(0)
    # Value: the scan's luminance relative to its mean, contrast-scaled in log space
    # so crevices stay coloured. Hue: the palette colour, with `hue` of the scan's
    # own chroma (relative to its average chroma) kept for variety inside a layer.
    lum = np.maximum(lin @ np.array([0.2126, 0.7152, 0.0722]), 1e-4)
    value = np.exp((np.log(lum) - np.log(lum).mean()) * gain)[..., None]
    chroma = lin / lum[..., None]
    chroma = chroma / np.maximum(chroma.reshape(-1, 3).mean(0), 1e-4)
    out = np.array(target) * value * (1.0 + hue * (chroma - 1.0))
    OUT.mkdir(parents=True, exist_ok=True)
    Image.fromarray((linear_to_srgb(out) * 255 + 0.5).astype(np.uint8)).save(OUT / f'{name}_albedo.png')
    nrm = Image.open(fetch(asset, 'nor_gl')).convert('RGB').resize((SIZE, SIZE), Image.Resampling.LANCZOS)
    nrm.save(OUT / f'{name}_normal.png')
    print(f'{name:12s} <- {asset:22s} mean {np.round(mean, 3)} -> {target}')


ARRAY_IMPORT = """[remap]

importer="2d_array_texture"
type="CompressedTexture2DArray"

[deps]

source_file="res://assets/look/kit/{name}.png"

[params]

compress/mode=2
compress/high_quality=false
compress/lossy_quality=0.7
compress/hdr_compression=1
compress/channel_pack=0
mipmaps/generate=true
mipmaps/limit=-1
slices/horizontal=1
slices/vertical={count}
"""


def pack() -> None:
    """Stack every layer into one vertical strip per channel, imported as a Texture2DArray."""
    for kind in ('albedo', 'normal'):
        strip = Image.new('RGB', (SIZE, SIZE * len(KIT)))
        for i, name in enumerate(KIT):
            strip.paste(Image.open(OUT / f'{name}_{kind}.png').convert('RGB'), (0, i * SIZE))
        strip.save(OUT / f'kit_{kind}.png')
        (OUT / f'kit_{kind}.png.import').write_text(ARRAY_IMPORT.format(name=f'kit_{kind}', count=len(KIT)))
        for name in KIT:
            (OUT / f'{name}_{kind}.png').unlink()
            (OUT / f'{name}_{kind}.png.import').unlink(missing_ok=True)


def main() -> int:
    for name, (asset, target, gain, hue, radius) in KIT.items():
        paint(name, asset, target, gain, hue, radius)
    pack()
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
