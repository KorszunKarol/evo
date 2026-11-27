"""Bake the Earthy Naturalist Diorama botanical kits (FloraDioramaRenderer).

    /usr/bin/blender --background --factory-startup --python tools/look/blender/diorama_flora_kit.py [-- OUT_DIR]

Deterministic (fixed seed, no Blender RNG, PNGs written by our own encoder). Writes into
game/assets/look/diorama/ by default:

  broadleaf_tree.glb conifer_tree.glb fern.glb grass_clump.glb reeds.glb bramble.glb
  foliage_albedo.png  foliage_normal.png   2048x1024 atlas, 4x2 cells of 512:
      0 broadleaf spray A  1 broadleaf spray B  2 bramble leaves  3 conifer bough A
      4 conifer bough B    5 fern frond         6 grass blades    7 reed blades + stalk
  bark_albedo.png (A = moss mask)  bark_normal.png   512x512 tiling mossy bark
  ground_detail.png   512x512 tiling: R meadow/moss detail, G pebbles, B litter, A height
  kits.json           per-kit unit metrics the shaders scale against

Every kit is one unit tall (root at the origin, glTF/Godot axes: y up). The renderer
scales it to the plant's trait height, crown radius and stem radius on the GPU, so the
mesh carries no species: it is a botanical *form* and the PlantMorphology row is the plant.

Each kit has two primitives (Godot surfaces): 0 wood + fruit, 1 leaf cards; a herbaceous kit
without wood or fruit has only the leaf surface.
Vertex contract (four UV layers; Godot imports layers 2+3 as CUSTOM0, see
game/assets/shaders/diorama_flora.gdshaderinc):
  UV      atlas / bark texture coordinate (image space, v down)
  UV2     (part, along)   part 0 wood, 1 leaf card, 2 fruit; along = height fraction 0..1
  CUSTOM0 (rank, stratum, radius, pivot_y)
          rank     0..1 thinning order inside the stratum (low ranks survive longest)
          stratum  0 low buds, 1 high crown (the sim's two leaf strata)
          radius   baked tube / berry radius (wood and fruit rescale about their axis)
          pivot_y  card or ring centre height, used for the browse line
Normals: wood and fruit keep true normals (axis = position - normal * radius); leaf cards
carry spherized crown normals so a crown shades as one soft mass.
"""
from __future__ import annotations

import json
import math
import random
import struct
import sys
import zlib
from pathlib import Path

import bpy
import numpy as np

SEED = 20261126
REPO = Path(__file__).resolve().parents[3]
CELL = 512
ATLAS_W, ATLAS_H = 4 * CELL, 2 * CELL
CELLS = {"broadleaf_a": 0, "broadleaf_b": 1, "bramble": 2, "conifer_a": 3,
         "conifer_b": 4, "fern": 5, "grass": 6, "reed": 7}
# The reed cell keeps a straight stalk in its left strip and blades in the rest.
REED_STALK_U = (0.0, 0.1)


# ---- PNG ------------------------------------------------------------------------------------

def write_png(path: Path, pixels: np.ndarray) -> None:
    """8-bit RGB(A) PNG with the Sub filter on every row (compact for painted noise)."""
    data = np.clip(np.round(pixels * 255.0), 0, 255).astype(np.uint8)
    h, w, c = data.shape
    sub = data.astype(np.int16)
    sub[:, 1:, :] -= data[:, :-1, :]
    rows = np.concatenate([np.ones((h, 1), np.uint8), (sub % 256).astype(np.uint8).reshape(h, w * c)], axis=1)
    def chunk(tag: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)
    colour = {3: 2, 4: 6}[c]
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, colour, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(rows.tobytes(), 9)) + chunk(b"IEND", b"")
    path.write_bytes(png)


# ---- Noise ----------------------------------------------------------------------------------

def tile_noise(h: int, w: int, py: int, px: int, rng: np.random.Generator) -> np.ndarray:
    """Tileable smooth value noise with py x px lattice cells over the image."""
    g = rng.random((py, px)).astype(np.float32)
    y = (np.arange(h) + 0.5) * py / h
    x = (np.arange(w) + 0.5) * px / w
    y0, x0 = np.floor(y).astype(int), np.floor(x).astype(int)
    ty, tx = (y - y0)[:, None], (x - x0)[None, :]
    ty, tx = ty * ty * (3 - 2 * ty), tx * tx * (3 - 2 * tx)
    y0, x0 = y0 % py, x0 % px
    y1, x1 = (y0 + 1) % py, (x0 + 1) % px
    a, b = g[np.ix_(y0, x0)], g[np.ix_(y0, x1)]
    c, d = g[np.ix_(y1, x0)], g[np.ix_(y1, x1)]
    return a + (b - a) * tx + (c - a) * ty + (a - b - c + d) * tx * ty


def fbm(h: int, w: int, py: int, px: int, octaves: int, rng: np.random.Generator, gain: float = 0.5) -> np.ndarray:
    total = np.zeros((h, w), np.float32)
    amp, norm = 1.0, 0.0
    for o in range(octaves):
        total += amp * tile_noise(h, w, py << o, px << o, rng)
        norm += amp
        amp *= gain
    return total / norm


def smoothstep(a: float, b: float, x: np.ndarray) -> np.ndarray:
    t = np.clip((x - a) / (b - a), 0.0, 1.0)
    return t * t * (3 - 2 * t)


def normal_map(height: np.ndarray, strength: float, mask: np.ndarray | None = None) -> np.ndarray:
    """OpenGL-convention (green up) tangent normals from an image-space height map (wraps)."""
    dx = (np.roll(height, -1, 1) - np.roll(height, 1, 1)) * 0.5 * strength
    dy = (np.roll(height, -1, 0) - np.roll(height, 1, 0)) * 0.5 * strength
    n = np.stack([-dx, dy, np.ones_like(height)], axis=-1)
    if mask is not None:
        n = n * mask[..., None] + np.array([0, 0, 1], np.float32) * (1 - mask[..., None])
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    return n * 0.5 + 0.5


# ---- Painting -------------------------------------------------------------------------------

class Canvas:
    """Straight-alpha colour, coverage and a height field for the normal map."""

    def __init__(self, h: int, w: int):
        self.rgb = np.zeros((h, w, 3), np.float32)
        self.a = np.zeros((h, w), np.float32)
        self.h = np.zeros((h, w), np.float32)

    def over(self, ys: slice, xs: slice, alpha: np.ndarray, colour: np.ndarray, height: np.ndarray) -> None:
        a0 = self.a[ys, xs]
        out = alpha + a0 * (1 - alpha)
        safe = np.maximum(out, 1e-6)[..., None]
        self.rgb[ys, xs] = (colour * alpha[..., None] + self.rgb[ys, xs] * (a0 * (1 - alpha))[..., None]) / safe
        self.h[ys, xs] = self.h[ys, xs] * (1 - alpha) + height * alpha
        self.a[ys, xs] = out


def leaf_profile(kind: str, u: np.ndarray) -> np.ndarray:
    """Half-width (0..0.5 of the leaf width) along the leaf, base u=0 to tip u=1."""
    u = np.clip(u, 0.0, 1.0)
    if kind == "ovate":
        f = u ** 0.55 * (1 - u) ** 0.85
        return 0.5 * f / 0.42
    if kind == "blade":
        return 0.5 * (1 - u) ** 0.75 * np.minimum(1.0, u * 10 + 0.4)
    if kind == "needle":
        return 0.5 * np.minimum(1.0, (1 - u) * 4.0) * np.minimum(1.0, u * 6 + 0.5)
    if kind == "pinnule":
        return 0.5 * (1 - u) ** 0.6 * np.minimum(1.0, u * 4 + 0.3)
    if kind == "twig":
        return np.full_like(u, 0.5)
    raise ValueError(kind)


def paint_leaf(cv: Canvas, x0: float, y0: float, angle: float, length: float, width: float, colour,
               kind: str = "ovate", bend: float = 0.0, serrate: float = 0.0, vein: float = 0.25,
               taper: float = 1.0, lift: float = 0.0) -> None:
    """One leaf (or twig/needle/blade) from base (x0, y0) toward `angle` (image space, y down)."""
    reach = length * (1 + abs(bend)) + width + 3
    xa, xb = int(max(0, x0 - reach)), int(min(cv.a.shape[1], x0 + reach + 1))
    ya, yb = int(max(0, y0 - reach)), int(min(cv.a.shape[0], y0 + reach + 1))
    if xa >= xb or ya >= yb:
        return
    ys, xs = slice(ya, yb), slice(xa, xb)
    X, Y = np.meshgrid(np.arange(xa, xb) + 0.5, np.arange(ya, yb) + 0.5)
    dx, dy = math.cos(angle), math.sin(angle)
    px, py = X - x0, Y - y0
    u = (px * dx + py * dy) / length
    v = -px * dy + py * dx - bend * length * u * u
    hw = leaf_profile(kind, u) * width
    if kind == "twig":
        hw = hw * (1 - (1 - taper) * np.clip(u, 0, 1))
    if serrate > 0:
        hw = hw * (1 + serrate * (np.abs(np.sin(u * 46.0)) - 0.5))
    hw = np.maximum(hw, 0.0)
    d = hw - np.abs(v)
    ends = np.clip(u * length + 0.5, 0, 1) * np.clip((1 - u) * length + 0.5, 0, 1)
    alpha = np.clip(d + 0.5, 0, 1) * ends * (hw > 0.05)
    if not alpha.any():
        return
    across = np.clip(np.abs(v) / np.maximum(hw, 0.5), 0, 1)
    base = np.asarray(colour, np.float32)
    shade = 0.84 + 0.26 * np.clip(u, 0, 1) - 0.12 * across ** 2
    if vein > 0 and kind in ("ovate", "pinnule", "blade"):
        midrib = np.clip(1.2 - np.abs(v), 0, 1)
        veins = 0.5 + 0.5 * np.sin((u * length - np.abs(v) * 1.1) * (0.55 if kind == "ovate" else 0.9))
        shade = shade * (1 - vein * 0.35 * midrib) * (1 - vein * 0.12 * smoothstep(0.7, 1.0, veins) * (across < 0.85))
        shade = shade + vein * 0.12 * midrib
    col = base[None, None, :] * shade[..., None]
    height = 0.35 + 0.65 * (1 - across ** 2) - (0.25 * np.clip(1.4 - np.abs(v), 0, 1) if kind != "twig" else 0.0)
    cv.over(ys, xs, alpha, col, height * 0.6 + lift)


def jitter(rng: random.Random, colour, amount: float = 0.08):
    value = rng.uniform(1 - amount, 1 + amount)
    return [max(0.0, min(1.0, c * value * rng.uniform(1 - amount * 0.5, 1 + amount * 0.5))) for c in colour]


def cell_canvas() -> Canvas:
    return Canvas(CELL, CELL)


def spray(rng: random.Random, leaf_colour, twig_colour, leaves: int, leaf_len: float, kind: str = "ovate",
          serrate: float = 0.0) -> Canvas:
    """A forked twig with alternate leaves, base at the bottom centre of the cell."""
    cv = cell_canvas()
    base = (CELL * 0.5, CELL - 6.0)
    branches = [(base, -math.pi / 2 + rng.uniform(-0.1, 0.1), CELL * 0.82, 7.0)]
    for side in (-1, 1):
        branches.append(((base[0], base[1] - CELL * rng.uniform(0.28, 0.4)), -math.pi / 2 + side * rng.uniform(0.45, 0.7),
                         CELL * rng.uniform(0.42, 0.52), 4.5))
    leaf_jobs = []
    for (bx, by), angle, length, width in branches:
        paint_leaf(cv, bx, by, angle, length, width, twig_colour, kind="twig", taper=0.35, vein=0)
        count = max(3, int(leaves * length / (CELL * 0.82)))
        for i in range(count):
            t = 0.22 + 0.78 * (i + rng.uniform(0.0, 0.5)) / count
            side = -1 if i % 2 else 1
            x = bx + math.cos(angle) * length * t
            y = by + math.sin(angle) * length * t
            leaf_angle = angle + side * rng.uniform(0.55, 1.05) * (1.15 - 0.5 * t)
            size = leaf_len * rng.uniform(0.75, 1.05) * (1.05 - 0.3 * t)
            leaf_jobs.append((x, y, leaf_angle, size, side))
        tip_x = bx + math.cos(angle) * length
        tip_y = by + math.sin(angle) * length
        leaf_jobs.append((tip_x - math.cos(angle) * 6, tip_y - math.sin(angle) * 6, angle, leaf_len * 0.9, 1))
    rng.shuffle(leaf_jobs)
    for x, y, angle, size, side in leaf_jobs:
        paint_leaf(cv, x, y, angle, size, size * rng.uniform(0.42, 0.52), jitter(rng, leaf_colour), kind=kind,
                   bend=side * rng.uniform(0.0, 0.08), serrate=serrate, lift=rng.uniform(0, 0.3))
    return cv


def bough(rng: random.Random, needle_colour, twig_colour, droop: float) -> Canvas:
    """A flat conifer spray: main axis with side twigs, every twig clothed in needles."""
    cv = cell_canvas()
    base = (CELL * 0.5, CELL - 6.0)
    axis_len = CELL * 0.9
    twigs = [(base, -math.pi / 2, axis_len, 6.0)]
    for i in range(12):
        t = 0.1 + 0.82 * i / 12
        side = -1 if i % 2 else 1
        x = base[0] + droop * CELL * 0.05 * t * t
        y = base[1] - axis_len * t
        twigs.append(((x, y), -math.pi / 2 + side * rng.uniform(0.85, 1.15), CELL * 0.36 * (1.1 - 0.75 * t), 3.0))
    for (bx, by), angle, length, width in twigs:
        paint_leaf(cv, bx, by, angle, length, width, twig_colour, kind="twig", taper=0.4, vein=0)
    for (bx, by), angle, length, width in twigs:
        count = int(length / 2.4)
        for i in range(count):
            t = (i + rng.random()) / count
            x = bx + math.cos(angle) * length * t
            y = by + math.sin(angle) * length * t
            for side in (-1, 1):
                a = angle + side * rng.uniform(0.55, 0.95)
                size = rng.uniform(15, 24) * (1.15 - 0.45 * t)
                paint_leaf(cv, x, y, a, size, rng.uniform(3.0, 4.2), jitter(rng, needle_colour, 0.12), kind="needle",
                           vein=0, lift=rng.uniform(0.0, 0.25))
    return cv


def fern_frond(rng: random.Random, colour, rachis_colour) -> Canvas:
    """Bipinnate frond along the cell's vertical axis, base at the bottom."""
    cv = cell_canvas()
    bx, by = CELL * 0.5, CELL - 4.0
    length = CELL * 0.96
    paint_leaf(cv, bx, by, -math.pi / 2, length, 5.0, rachis_colour, kind="twig", taper=0.3, vein=0)
    pairs = 17
    for i in range(pairs):
        t = 0.06 + 0.9 * i / pairs
        y = by - length * t
        # Lanceolate outline: widest a third of the way up, pinnae separated by clear gaps.
        span = CELL * 0.44 * math.sin(math.pi * min(1.0, 0.12 + 1.1 * t)) ** 0.7 * (1.0 - 0.5 * t)
        for side in (-1, 1):
            angle = -math.pi / 2 + side * (1.32 - 0.45 * t)
            paint_leaf(cv, bx, y, angle, span, 2.0, rachis_colour, kind="twig", taper=0.5, vein=0)
            lobes = max(3, int(span / 8))
            for k in range(lobes):
                s = (k + 0.5) / lobes
                x = bx + math.cos(angle) * span * s
                yy = y + math.sin(angle) * span * s
                size = (span / lobes) * 1.35 * (1.1 - 0.55 * s)
                for lobe_side in (-1, 1):
                    paint_leaf(cv, x, yy, angle + lobe_side * 0.95 - side * 0.35, size, size * 0.6,
                               jitter(rng, colour, 0.06), kind="pinnule", vein=0.15, lift=0.1 * s)
    return cv


def grass_blades(rng: random.Random, colour, dry) -> Canvas:
    cv = cell_canvas()
    for i in range(34):
        x = CELL * (0.5 + rng.uniform(-0.3, 0.3))
        lean = rng.uniform(-0.35, 0.35)
        length = CELL * rng.uniform(0.55, 0.97)
        tone = [c0 + (c1 - c0) * rng.random() ** 2 for c0, c1 in zip(colour, dry)]
        paint_leaf(cv, x, CELL - 2.0, -math.pi / 2 + lean * 0.5, length, rng.uniform(8, 13), jitter(rng, tone, 0.1),
                   kind="blade", bend=lean * 0.35, vein=0.3, lift=rng.random() * 0.3)
    return cv


def reed_cell(rng: random.Random, colour, stalk) -> Canvas:
    cv = cell_canvas()
    lo, hi = REED_STALK_U
    paint_leaf(cv, CELL * (lo + hi) / 2, CELL - 1.0, -math.pi / 2, CELL - 3.0, CELL * (hi - lo) * 0.55, stalk,
               kind="twig", taper=0.6, vein=0)
    for i in range(16):
        x = CELL * rng.uniform(0.3, 0.85)
        lean = rng.uniform(-0.25, 0.25)
        paint_leaf(cv, x, CELL - 2.0, -math.pi / 2 + lean * 0.3, CELL * rng.uniform(0.7, 0.98), rng.uniform(13, 19),
                   jitter(rng, colour, 0.1), kind="blade", bend=lean * 0.4, vein=0.35, lift=rng.random() * 0.3)
    return cv


def dilate(rgb: np.ndarray, a: np.ndarray, steps: int = 10) -> np.ndarray:
    """Bleed colour into transparent texels so mipmaps never pull in black fringes."""
    filled = (a > 0.02).astype(np.float32)
    col = rgb * filled[..., None]
    for _ in range(steps):
        acc = np.zeros_like(col)
        weight = np.zeros_like(filled)
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                acc += np.roll(np.roll(col, dy, 0), dx, 1)
                weight += np.roll(np.roll(filled, dy, 0), dx, 1)
        grow = (filled == 0) & (weight > 0)
        col[grow] = acc[grow] / weight[grow][:, None]
        filled[grow] = 1.0
    mean = (rgb * (a > 0.02)[..., None]).sum((0, 1)) / max(1.0, float((a > 0.02).sum()))
    col[filled == 0] = mean
    return col


def bake_foliage(out: Path, seed: int) -> dict[str, float]:
    """Paints the eight atlas cells; returns each cell's opaque coverage fraction."""
    rng = random.Random(seed)
    # Painted (display) colours: an olive / moss / sage documentary palette. The renderer
    # multiplies by the plant's leaf reflectance relative to the sim's default leaf, so these
    # are the look of a default plant and a lineage's own colour shifts them.
    broadleaf = (0.36, 0.44, 0.20)
    twig = (0.27, 0.22, 0.16)
    cells = {
        "broadleaf_a": spray(rng, broadleaf, twig, 13, CELL * 0.2),
        "broadleaf_b": spray(rng, (0.40, 0.46, 0.21), twig, 10, CELL * 0.24),
        "bramble": spray(rng, (0.27, 0.36, 0.17), (0.30, 0.18, 0.14), 9, CELL * 0.23, serrate=0.22),
        "conifer_a": bough(rng, (0.19, 0.28, 0.19), (0.25, 0.19, 0.14), droop=0.0),
        "conifer_b": bough(rng, (0.21, 0.30, 0.19), (0.25, 0.19, 0.14), droop=1.0),
        "fern": fern_frond(rng, (0.34, 0.47, 0.20), (0.30, 0.33, 0.16)),
        "grass": grass_blades(rng, (0.33, 0.43, 0.17), (0.52, 0.52, 0.28)),
        "reed": reed_cell(rng, (0.40, 0.46, 0.24), (0.42, 0.44, 0.25)),
    }
    rgb = np.zeros((ATLAS_H, ATLAS_W, 3), np.float32)
    alpha = np.zeros((ATLAS_H, ATLAS_W), np.float32)
    height = np.zeros((ATLAS_H, ATLAS_W), np.float32)
    coverage = {}
    for name, index in CELLS.items():
        cv = cells[name]
        r, c = divmod(index, 4)
        ys, xs = slice(r * CELL, (r + 1) * CELL), slice(c * CELL, (c + 1) * CELL)
        rgb[ys, xs], alpha[ys, xs], height[ys, xs] = cv.rgb, cv.a, cv.h
        coverage[name] = float((cv.a > 0.5).mean())
    if "reed" in cells:
        a = cells["reed"].a
        lo, hi = (int(CELL * u) for u in REED_STALK_U)
        coverage["reed_stalk"] = float((a[:, lo:hi] > 0.5).mean())
        coverage["reed"] = float((a[:, hi:] > 0.5).mean())
    colour = dilate(rgb, alpha)
    write_png(out / "foliage_albedo.png", np.concatenate([colour, alpha[..., None]], axis=-1))
    write_png(out / "foliage_normal.png", normal_map(height, 3.0, smoothstep(0.0, 0.5, alpha)))
    return coverage


def bake_bark(out: Path, seed: int) -> None:
    rng = np.random.default_rng(seed)
    n = 512
    furrow = fbm(n, n, 3, 22, 4, rng, 0.55)
    ridges = 1 - np.abs(2 * furrow - 1)
    fine = fbm(n, n, 24, 48, 3, rng)
    cracks = smoothstep(0.6, 0.85, fbm(n, n, 20, 5, 2, rng))
    height = smoothstep(0.25, 0.85, ridges) * (1 - 0.35 * cracks) * 0.8 + 0.2 * fine
    lichen = smoothstep(0.7, 0.74, fbm(n, n, 28, 28, 3, rng)) * (height > 0.5)
    dark = np.array([0.13, 0.11, 0.095], np.float32)
    mid = np.array([0.33, 0.29, 0.25], np.float32)
    light = np.array([0.45, 0.41, 0.36], np.float32)
    h = np.clip(height, 0, 1)[..., None]
    col = np.where(h < 0.45, dark + (mid - dark) * (h / 0.45), mid + (light - mid) * ((h - 0.45) / 0.55))
    col = col * (0.9 + 0.2 * fine[..., None])
    col = col * (1 - lichen[..., None] * 0.4) + np.array([0.55, 0.57, 0.47], np.float32) * lichen[..., None] * 0.4
    moss = np.clip(0.55 * fbm(n, n, 4, 4, 3, rng) + 0.45 * (1 - np.clip(height, 0, 1)), 0, 1)
    write_png(out / "bark_albedo.png", np.concatenate([col, moss[..., None]], axis=-1))
    write_png(out / "bark_normal.png", normal_map(height, 6.0))


def bake_ground(out: Path, seed: int) -> None:
    rng = np.random.default_rng(seed)
    n = 512
    meadow = fbm(n, n, 24, 24, 4, rng, 0.6)
    blades = tile_noise(n, n, 160, 22, rng) * 0.5 + tile_noise(n, n, 22, 160, rng) * 0.5
    cells = tile_noise(n, n, 28, 28, rng)
    pebbles = smoothstep(0.72, 0.8, cells) * smoothstep(0.4, 0.7, fbm(n, n, 8, 8, 2, rng))
    litter = smoothstep(0.68, 0.74, fbm(n, n, 40, 40, 2, rng))
    height = 0.45 * meadow + 0.25 * blades + 0.3 * pebbles
    write_png(out / "ground_detail.png", np.stack([0.6 * meadow + 0.4 * blades, pebbles, litter, height], axis=-1))


# ---- Geometry -------------------------------------------------------------------------------

def v3(x: float, y: float, z: float) -> np.ndarray:
    return np.array([x, y, z], np.float64)


def unit(v: np.ndarray) -> np.ndarray:
    n = np.linalg.norm(v)
    return v / n if n > 1e-12 else v


def cell_uv(name: str, u: float, v: float) -> tuple[float, float]:
    """Cell-local (u right, v down) to atlas image-space UV."""
    r, c = divmod(CELLS[name], 4)
    return ((c + u) / 4.0, (r + v) / 2.0)


class Kit:
    """Accumulates the vertex contract in Godot axes (y up); exported once per kit."""

    def __init__(self, name: str):
        self.name = name
        self.p: list[np.ndarray] = []
        self.n: list[np.ndarray] = []
        self.uv: list[tuple] = []
        self.part: list[tuple] = []
        self.extra: list[list[float]] = []
        self.faces: list[tuple] = []
        self.cards: list[dict] = []
        self.fruits: list[list[int]] = []
        self.fruit_cluster: list[int] = []
        self.trunk_radius = 0.0

    def vert(self, p, n, uv, part: int, along: float, radius: float = 0.0, pivot_y: float = 0.0) -> int:
        self.p.append(np.asarray(p, np.float64))
        self.n.append(unit(np.asarray(n, np.float64)))
        self.uv.append(uv)
        self.part.append((float(part), float(along)))
        self.extra.append([0.0, 0.0, radius, pivot_y])
        return len(self.p) - 1

    def tri(self, a: int, b: int, c: int, outward=None) -> None:
        if outward is not None:
            face = np.cross(self.p[b] - self.p[a], self.p[c] - self.p[a])
            if np.dot(face, outward) < 0:
                b, c = c, b
        self.faces.append((a, b, c))

    def tube(self, path: list[np.ndarray], radii: list[float], sides: int, along: list[float],
             flare: float = 0.0, part: int = 0, v_scale: float = 4.0) -> None:
        """Ring-per-point tube; rings follow a parallel-transported frame along the path."""
        tangent = unit(path[1] - path[0])
        ref = v3(1, 0, 0) if abs(tangent[0]) < 0.9 else v3(0, 0, 1)
        side = unit(np.cross(tangent, ref))
        length = 0.0
        rings = []
        for i, point in enumerate(path):
            if i > 0:
                length += np.linalg.norm(point - path[i - 1])
                new_tangent = unit(path[min(i + 1, len(path) - 1)] - path[i - 1])
                side = unit(side - new_tangent * np.dot(side, new_tangent))
                tangent = new_tangent
            other = np.cross(tangent, side)
            ring = []
            for k in range(sides + 1):
                angle = math.tau * k / sides
                radial = side * math.cos(angle) + other * math.sin(angle)
                r = radii[i] * (1 + flare * math.exp(-point[1] / 0.035) * max(0.0, math.cos(4 * angle + 0.6)) ** 2)
                ring.append(self.vert(point + radial * r, radial, (k / sides, length * v_scale), part, along[i], r, point[1]))
            rings.append(ring)
        for i in range(len(rings) - 1):
            for k in range(sides):
                a, b, c, d = rings[i][k], rings[i][k + 1], rings[i + 1][k + 1], rings[i + 1][k]
                outward = self.n[a] + self.n[b]
                self.tri(a, b, c, outward)
                self.tri(a, c, d, outward)

    def card(self, corners: list[np.ndarray], uvs: list[tuple], normals: list[np.ndarray], stratum: int,
             along: float, key: float, rows: int = 1) -> None:
        """A (possibly bent) leaf card: corners are [base_l, base_r, (mid_l, mid_r)*, tip_l, tip_r]."""
        idx = []
        pivot = float(np.mean([c[1] for c in corners]))
        for p, uv, n in zip(corners, uvs, normals):
            idx.append(self.vert(p, n, uv, 1, along, 0.0, pivot))
        face_normal = np.cross(corners[1] - corners[0], corners[2] - corners[0])
        for r in range(rows):
            a, b, c, d = idx[2 * r], idx[2 * r + 1], idx[2 * r + 3], idx[2 * r + 2]
            self.tri(a, b, c, face_normal)
            self.tri(a, c, d, face_normal)
        self.cards.append({"verts": idx, "stratum": stratum, "key": key, "pivot": pivot,
                           "area": 0.0, "cell": None})

    def sphere(self, centre: np.ndarray, radius: float, along: float, stretch: float = 1.0,
               sides: int = 6, bands: int = 4, cluster: int | None = None) -> None:
        """Fruit: a low UV sphere (stretch > 1 elongates it along y, for cattail heads). Berries
        sharing a cluster appear and disappear together (one fruit organ); by default each
        sphere is its own cluster."""
        first = len(self.p)
        ring_idx = []
        for b in range(bands + 1):
            polar = math.pi * b / bands
            ring = []
            for s in range(sides + 1 if 0 < b < bands else 1):
                azimuth = math.tau * s / sides
                n = v3(math.sin(polar) * math.cos(azimuth), math.cos(polar), math.sin(polar) * math.sin(azimuth))
                offset = v3(n[0] * radius, n[1] * radius * stretch, n[2] * radius)
                # Normal stays radial so axis = position - normal * radius recovers the centre
                # in x and z; the shader rescales fruit radially about (centre.x, y, centre.z).
                ring.append(self.vert(centre + offset, n, (s / sides, b / bands), 2, along, radius, centre[1]))
            ring_idx.append(ring)
        for b in range(bands):
            top, bottom = ring_idx[b], ring_idx[b + 1]
            for s in range(sides):
                if len(top) == 1:
                    self.tri(top[0], bottom[s], bottom[s + 1], self.p[bottom[s]] - centre)
                elif len(bottom) == 1:
                    self.tri(top[s], bottom[0], top[s + 1], self.p[top[s]] - centre)
                else:
                    self.tri(top[s], bottom[s], bottom[s + 1], self.p[top[s]] - centre)
                    self.tri(top[s], bottom[s + 1], top[s + 1], self.p[top[s]] - centre)
        self.fruits.append(list(range(first, len(self.p))))
        self.fruit_cluster.append(len(self.fruit_cluster) if cluster is None else cluster)

    def clusters(self) -> int:
        return len(set(self.fruit_cluster))

    def rank(self, rng: random.Random) -> None:
        """Thinning order inside each stratum: the lowest cards (plus noise) go first."""
        for stratum in (0, 1):
            cards = [c for c in self.cards if c["stratum"] == stratum]
            cards.sort(key=lambda c: -(c["key"]))
            for i, c in enumerate(cards):
                for v in c["verts"]:
                    self.extra[v][0] = (i + 0.5) / len(cards)
                    self.extra[v][1] = float(stratum)
        order = sorted(set(self.fruit_cluster))
        rng.shuffle(order)
        for i, cluster in enumerate(order):
            for f, own in enumerate(self.fruit_cluster):
                if own == cluster:
                    for v in self.fruits[f]:
                        self.extra[v][0] = (i + 0.5) / len(order)


def spherize(card_normal: np.ndarray, point: np.ndarray, crown_centre: np.ndarray, crown_radii: np.ndarray,
             cluster_centre: np.ndarray | None, crown_weight: float = 0.6) -> np.ndarray:
    crown = unit((point - crown_centre) / (crown_radii * crown_radii))
    cluster = unit(point - cluster_centre) if cluster_centre is not None else crown
    if np.dot(card_normal, crown) < 0:
        card_normal = -card_normal
    return unit(crown_weight * crown + (0.85 - crown_weight) * cluster + 0.15 * card_normal + v3(0, 0.12, 0))


def leaf_card(kit: Kit, rng: random.Random, base: np.ndarray, direction: np.ndarray, length: float, width: float,
              cell: str, stratum: int, crown_centre: np.ndarray, crown_radii: np.ndarray, cluster: np.ndarray,
              droop: float = 0.0, crown_weight: float = 0.6, u_range=(0.0, 1.0), rows: int = 2) -> None:
    """Card from base along direction, rolled randomly about it; droop bends the tip half down.
    rows=1 is a flat two-triangle card (no droop bend) for cheap cluster cards."""
    direction = unit(direction)
    ref = v3(0, 1, 0) if abs(direction[1]) < 0.95 else v3(1, 0, 0)
    side = unit(np.cross(direction, ref))
    roll = rng.uniform(-0.9, 0.9)
    normal = unit(np.cross(side, direction))
    side = unit(side * math.cos(roll) + normal * math.sin(roll))
    half = side * width * 0.5
    mid = base + direction * length * 0.5
    tip = mid + unit(direction + v3(0, -droop, 0)) * length * 0.5
    u0, u1 = u_range
    if rows == 1:
        points = [base - half, base + half, tip - half, tip + half]
        uvs = [cell_uv(cell, u0, 1), cell_uv(cell, u1, 1), cell_uv(cell, u0, 0), cell_uv(cell, u1, 0)]
    else:
        points = [base - half, base + half, mid - half, mid + half, tip - half, tip + half]
        uvs = [cell_uv(cell, u0, 1), cell_uv(cell, u1, 1), cell_uv(cell, u0, 0.5), cell_uv(cell, u1, 0.5),
               cell_uv(cell, u0, 0), cell_uv(cell, u1, 0)]
    flat = unit(np.cross(points[1] - points[0], points[2] - points[0]))
    normals = [spherize(flat, p, crown_centre, crown_radii, cluster, crown_weight) for p in points]
    centre_y = float(np.mean([p[1] for p in points]))
    kit.card(points, uvs, normals, stratum, centre_y, centre_y + rng.uniform(-0.12, 0.12), rows=rows)
    kit.cards[-1]["area"] = length * width * (u1 - u0)
    kit.cards[-1]["cell"] = cell


def curve(start: np.ndarray, direction: np.ndarray, length: float, segments: int, lift: float, rng: random.Random,
          wobble: float = 0.15) -> list[np.ndarray]:
    """Branch path that bends upward by `lift` (negative droops) with a little wobble."""
    points = [start]
    d = unit(direction)
    step = length / segments
    for i in range(segments):
        d = unit(d + v3(rng.uniform(-wobble, wobble), lift / segments, rng.uniform(-wobble, wobble)))
        points.append(points[-1] + d * step)
    return points


def broadleaf_tree(rng: random.Random) -> Kit:
    kit = Kit("broadleaf_tree")
    crown_centre, crown_radii = v3(0, 0.67, 0), v3(0.38, 0.3, 0.38)
    trunk_top = 0.9
    trunk = [v3(rng.uniform(-0.006, 0.006) * min(1, y * 3), y, rng.uniform(-0.006, 0.006) * min(1, y * 3))
             for y in np.linspace(-0.03, trunk_top, 13)]
    trunk_r = [0.026 * (1 - 0.78 * max(0.0, p[1]) / trunk_top) for p in trunk]
    kit.trunk_radius = 0.026
    kit.tube(trunk, trunk_r, 10, [max(0.0, p[1]) for p in trunk], flare=0.6)

    def trunk_at(y: float) -> tuple[np.ndarray, float]:
        i = min(len(trunk) - 2, max(0, int((y + 0.03) / (trunk_top + 0.03) * (len(trunk) - 1))))
        return trunk[i], trunk_r[i]

    primaries = 8
    for b in range(primaries):
        h = 0.36 + 0.48 * b / (primaries - 1) + rng.uniform(-0.02, 0.02)
        yaw = b * 2.39996 + rng.uniform(-0.3, 0.3)
        pitch = math.radians(rng.uniform(28, 50) + 18 * (h - 0.36))
        heading = v3(math.cos(yaw) * math.cos(pitch), math.sin(pitch), math.sin(yaw) * math.cos(pitch))
        length = 0.34 * (1.05 - 0.55 * (h - 0.36) / 0.48)
        origin, r0 = trunk_at(h)
        path = curve(origin, heading, length, 5, 0.25, rng)
        radii = [r0 * 0.55 * (1 - 0.8 * i / 5) for i in range(6)]
        kit.tube(path, radii, 6, [p[1] for p in path])
        tips = [(path[-1], unit(path[-1] - path[-2]))]
        for t, turn in ((2, -0.7), (3, 0.7), (4, 0.0)):
            twig_dir = unit(unit(path[t + 1] - path[t]) + v3(math.cos(yaw + turn), 0.35, math.sin(yaw + turn)) * 0.8)
            twig = curve(path[t], twig_dir, length * 0.45, 3, 0.2, rng, 0.2)
            kit.tube(twig, [radii[t] * 0.6 * (1 - 0.75 * i / 3) for i in range(4)], 4, [p[1] for p in twig])
            tips.append((twig[-1], unit(twig[-1] - twig[-2])))
        for tip, tip_dir in tips:
            cluster = tip + tip_dir * 0.03
            for _ in range(9):
                out = unit((cluster - crown_centre) / crown_radii)
                d = unit(out * 0.8 + v3(rng.uniform(-0.7, 0.7), rng.uniform(-0.2, 0.7), rng.uniform(-0.7, 0.7)))
                base = cluster + v3(rng.uniform(-0.05, 0.05), rng.uniform(-0.04, 0.04), rng.uniform(-0.05, 0.05)) - d * 0.06
                size = rng.uniform(0.15, 0.2)
                stratum = 0 if base[1] < 0.48 else 1
                leaf_card(kit, rng, base, d, size, size * 0.95, rng.choice(["broadleaf_a", "broadleaf_b"]), stratum,
                          crown_centre, crown_radii, cluster, droop=rng.uniform(0.1, 0.4))
    # Epicormic sprigs on the lower trunk: the low leaf stratum a browser strips first.
    for i in range(8):
        y = rng.uniform(0.14, 0.4)
        yaw = rng.uniform(0, math.tau)
        out = v3(math.cos(yaw), 0, math.sin(yaw))
        origin, r = trunk_at(y)
        base = origin + out * r
        d = unit(out + v3(0, rng.uniform(0.2, 0.7), 0))
        leaf_card(kit, rng, base, d, rng.uniform(0.09, 0.12), 0.1, "broadleaf_a", 0, v3(0, y, 0), v3(0.2, 0.2, 0.2), base,
                  droop=0.2, crown_weight=0.3)
    # Fruit clusters hanging under the outer upper crown; shown only for rows with ripe fruit,
    # and the shader moves them to the row's fruit height.
    fruit_rng = random.Random(SEED * 31 + 101)
    for c in range(6):
        yaw = c * math.tau / 6 + fruit_rng.uniform(-0.3, 0.3)
        h = fruit_rng.uniform(0.6, 0.78)
        out = v3(math.cos(yaw), 0, math.sin(yaw))
        reach = 0.88 * crown_radii[0] * math.sqrt(max(0.0, 1 - ((h - crown_centre[1]) / crown_radii[1]) ** 2))
        hub = v3(0, h, 0) + out * reach
        for b in range(4):
            offset = v3(fruit_rng.uniform(-0.02, 0.02), -0.012 * b, fruit_rng.uniform(-0.02, 0.02))
            kit.sphere(hub + offset, 0.011, (hub + offset)[1], sides=4, bands=2, cluster=c)
    return kit


def conifer_tree(rng: random.Random) -> Kit:
    kit = Kit("conifer_tree")
    trunk = [v3(0, y, 0) for y in np.linspace(-0.03, 1.0, 14)]
    radii = [0.022 * (1 - 0.92 * max(0.0, p[1])) for p in trunk]
    kit.trunk_radius = 0.022
    kit.tube(trunk, radii, 8, [max(0.0, p[1]) for p in trunk], flare=0.35)
    whorls = 12
    for w in range(whorls):
        y = 0.2 + 0.74 * (w / (whorls - 1)) ** 0.9
        cone = 0.29 * (1 - (y - 0.2) / 0.82) ** 0.85 + 0.035
        boughs = 6 if y < 0.75 else 5
        for b in range(boughs):
            yaw = w * 0.9 + b * math.tau / boughs + rng.uniform(-0.25, 0.25)
            out = v3(math.cos(yaw), 0, math.sin(yaw))
            start = v3(0, y, 0)
            droop = rng.uniform(0.1, 0.3) + 0.25 * (1 - y)
            path = curve(start, out + v3(0, 0.12, 0), cone, 3, -droop, rng, 0.04)
            kit.tube(path, [0.0045 * (1 - y * 0.6) * (1 - 0.7 * i / 3) for i in range(4)], 4, [p[1] for p in path])
            stratum = 0 if y < 0.42 else 1
            centre = v3(0, y + 0.05, 0)
            radii_c = v3(cone + 0.05, 0.12, cone + 0.05)
            for layer, (roll, cell) in enumerate(((0.0, "conifer_a"), (0.6, "conifer_b"))):
                d = unit(out + v3(0, 0.05 - droop * 0.3 + 0.12 * layer, 0))
                leaf_card(kit, rng, start + out * 0.01, d, cone * 1.08, cone * (1.0 - 0.2 * layer), cell, stratum,
                          centre, radii_c, path[-1], droop=droop * 0.8, crown_weight=0.7)
    for k in range(3):
        yaw = k * math.tau / 3
        d = unit(v3(math.cos(yaw) * 0.25, 1, math.sin(yaw) * 0.25))
        leaf_card(kit, rng, v3(0, 0.9, 0), d, 0.11, 0.06, "conifer_a", 1, v3(0, 0.9, 0), v3(0.06, 0.1, 0.06),
                  v3(0, 0.95, 0), droop=0.0, crown_weight=0.6)
    return kit


def fern(rng: random.Random) -> Kit:
    kit = Kit("fern")
    centre, radii = v3(0, 0.45, 0), v3(0.8, 0.5, 0.8)
    fronds = [(0, i) for i in range(9)] + [(1, i) for i in range(5)]
    for stratum, i in fronds:
        count = 9 if stratum == 0 else 5
        yaw = i * math.tau / count + rng.uniform(-0.25, 0.25) + stratum * 0.4
        out = v3(math.cos(yaw), 0, math.sin(yaw))
        side = v3(-out[2], 0, out[0])
        elevation = rng.uniform(0.95, 1.2) if stratum == 0 else rng.uniform(1.2, 1.4)
        length = rng.uniform(0.95, 1.15) if stratum == 0 else rng.uniform(0.85, 1.0)
        width = 0.36 * length
        segments = 6
        points, normals, uvs = [], [], []
        p = out * 0.02
        for s in range(segments + 1):
            t = s / segments
            angle = elevation - (1.5 if stratum == 0 else 1.1) * t ** 1.25
            twist = 0.35 * t
            w = (side * math.cos(twist) + v3(0, 1, 0) * math.sin(twist) * 0.3) * width * 0.5
            for k in (-1, 1):
                points.append(p + w * k)
                uvs.append(cell_uv("fern", 0.0 if k < 0 else 1.0, 1.0 - t))
            p = p + (out * math.cos(angle) + v3(0, 1, 0) * math.sin(angle)) * length / segments
        for q in points:
            normals.append(unit(spherize(v3(0, 1, 0), q, centre, radii, None, 0.55) + v3(0, 0.5, 0)))
        pivot = float(np.mean([q[1] for q in points]))
        kit.card(points, uvs, normals, stratum, pivot, pivot + rng.uniform(-0.05, 0.05), rows=segments)
        kit.cards[-1]["area"] = length * width
        kit.cards[-1]["cell"] = "fern"
    return kit


def grass_clump(rng: random.Random) -> Kit:
    """A loose meadow patch rather than a tight tussock: blades root across a wide disk and the
    low stratum splays outward, so neighbouring patches knit into a continuous sward."""
    kit = Kit("grass_clump")
    for i in range(16):
        stratum = 0 if i < 9 else 1
        yaw = i * 2.39996 + rng.uniform(-0.3, 0.3)
        out = v3(math.cos(yaw), 0, math.sin(yaw))
        lean = rng.uniform(0.3, 0.65) if stratum == 0 else rng.uniform(0.05, 0.3)
        d = unit(v3(0, 1, 0) + out * lean)
        height = rng.uniform(0.75, 1.0) if stratum == 1 else rng.uniform(0.5, 0.8)
        base = out * (0.4 * math.sqrt((i + 0.5) / 16) + rng.uniform(-0.04, 0.04))
        leaf_card(kit, rng, base, d, height, 0.6, "grass", stratum, v3(0, 0.15, 0), v3(0.7, 0.6, 0.7), v3(0, 0.6, 0),
                  droop=lean * 0.7, crown_weight=0.35)
    return kit


def reeds(rng: random.Random) -> Kit:
    kit = Kit("reeds")
    lo, hi = REED_STALK_U
    for i in range(10):
        stratum = 0 if i < 4 else 1
        yaw = i * 2.39996
        out = v3(math.cos(yaw), 0, math.sin(yaw))
        d = unit(v3(0, 1, 0) + out * rng.uniform(0.05, 0.3))
        leaf_card(kit, rng, out * rng.uniform(0.0, 0.08), d, rng.uniform(0.75, 1.0), 0.3, "reed", stratum,
                  v3(0, 0.3, 0), v3(0.3, 0.7, 0.3), v3(0, 0.7, 0), droop=rng.uniform(0.05, 0.3), crown_weight=0.3,
                  u_range=(hi, 1.0))
    for i in range(5):
        yaw = i * 2.39996 + 1.0
        out = v3(math.cos(yaw), 0, math.sin(yaw))
        base = out * rng.uniform(0.02, 0.1)
        top = rng.uniform(0.86, 1.0)
        d = unit(v3(0, 1, 0) + out * 0.04)
        leaf_card(kit, rng, base, d, top, 0.03, "reed", 1, v3(0, 0.5, 0), v3(0.3, 0.7, 0.3), base + d * top,
                  droop=0.0, crown_weight=0.2, u_range=REED_STALK_U)
        # Cattail heads are the reed's fruit: shown only for fruiting plants.
        kit.sphere(base + d * (top - 0.11), 0.018, top - 0.11, stretch=3.6, sides=8, bands=5)
    return kit


def bramble(rng: random.Random) -> Kit:
    """Low-cost understory shrub (~400 tris): six woody canes that rise steeply and only arch
    over near their tips, carrying crossed pairs of leaf-spray cards (each card is a painted
    cluster of nine leaves) that close into a rounded leafy dome, a low skirt of cards, and four
    berry clusters near the cane tips that only fruiting rows show. About 0.8 times as wide as
    tall: a young woody plant reads as a compact bush at its own crown radius instead of long
    horizontal canes (the renderer stretches the kit to the row's crown radius)."""
    kit = Kit("bramble")
    crown_centre, crown_radii = v3(0, 0.5, 0), v3(0.5, 0.45, 0.5)
    kit.trunk_radius = 0.012
    canes = 6
    segments = 4
    for c in range(canes):
        yaw = c * 2.39996 + rng.uniform(-0.2, 0.2)
        out = v3(math.cos(yaw), 0, math.sin(yaw))
        side = v3(-out[2], 0, out[0])
        start = out * rng.uniform(0.0, 0.05)
        rise = rng.uniform(1.40, 1.52)
        length = rng.uniform(0.85, 1.1)
        path = [start]
        for s in range(segments):
            t = (s + 1) / segments
            angle = rise - 1.1 * t ** 1.7
            path.append(path[-1] + (out * math.cos(angle) + v3(0, 1, 0) * math.sin(angle)) * length / segments)
        kit.tube(path, [0.012 * (1 - 0.7 * s / segments) for s in range(segments + 1)], 4, [max(0.0, p[1]) for p in path])
        for s in (1, 2, 3, 4):
            spot = path[s]
            along = unit(path[s] - path[s - 1])
            d = unit(out * 0.55 + along * 0.3 + v3(rng.uniform(-0.3, 0.3), rng.uniform(0.35, 0.7), rng.uniform(-0.3, 0.3)))
            size = rng.uniform(0.3, 0.4)
            stratum = 0 if spot[1] < 0.38 else 1
            # Crossed pair: the second card turns a quarter about the spray axis.
            for turn in (0.0, 1.0):
                card_dir = unit(d + side * (0.35 if turn else -0.35))
                leaf_card(kit, rng, spot - card_dir * 0.08, card_dir, size, size * 0.95, "bramble", stratum,
                          crown_centre, crown_radii, spot, rows=1)
        if c < 4:
            tip = path[3] + out * 0.04 + v3(0, -0.03, 0)
            for b in range(3):
                offset = v3(rng.uniform(-0.03, 0.03), rng.uniform(-0.04, 0.0), rng.uniform(-0.03, 0.03))
                kit.sphere(tip + offset, 0.016, (tip + offset)[1], sides=4, bands=2, cluster=c)
    # Low skirt: sprays splayed over the ground so the shrub sits in its own litter.
    for k in range(6):
        yaw = k * math.tau / 6 + rng.uniform(-0.3, 0.3)
        out = v3(math.cos(yaw), 0, math.sin(yaw))
        d = unit(out + v3(0, rng.uniform(0.25, 0.45), 0))
        leaf_card(kit, rng, out * 0.05, d, rng.uniform(0.32, 0.4), 0.36, "bramble", 0, crown_centre, crown_radii,
                  out * 0.25 + v3(0, 0.1, 0), rows=1)
    return kit


def normalise_height(kit: Kit) -> None:
    """Scale the kit so its tallest point is y = 1 (radii and pivots scale with it)."""
    top = max(p[1] for p in kit.p)
    s = 1.0 / top
    kit.p = [p * s for p in kit.p]
    for e in kit.extra:
        e[2] *= s
        e[3] *= s
    for c in kit.cards:
        c["pivot"] *= s
        c["area"] *= s * s
    kit.trunk_radius *= s
    kit.part = [(part, min(1.0, max(0.0, along * s))) for part, along in kit.part]


def metrics(kit: Kit, coverage: dict[str, float]) -> dict:
    foliage = [p for p, (part, _) in zip(kit.p, kit.part) if part == 1]
    spans = sorted(math.hypot(p[0], p[2]) for p in foliage)
    crown_radius = spans[int(0.95 * (len(spans) - 1))]
    area = [0.0, 0.0]
    for c in kit.cards:
        cell = c["cell"]
        if cell == "reed" and c["area"] < 0.02:
            cell = "reed_stalk"
        area[c["stratum"]] += c["area"] * coverage.get(cell, 0.5)
    high = sorted(c["pivot"] for c in kit.cards if c["stratum"] == 1)
    return {
        "file": f"{kit.name}.glb",
        "crown_radius": round(crown_radius, 5),
        "trunk_radius": round(kit.trunk_radius, 5),
        "leaf_area": [round(a, 5) for a in area],
        "crown_mid": round(high[len(high) // 2] if high else 0.5, 5),
        "cards": [sum(1 for c in kit.cards if c["stratum"] == s) for s in (0, 1)],
        "fruits": kit.clusters(),
        "berries": len(kit.fruits),
        "fruit_mid": round(float(np.median([kit.extra[f[0]][3] for f in kit.fruits])) if kit.fruits else 0.0, 5),
        "vertices": len(kit.p),
        "triangles": len(kit.faces),
    }


def export(kit: Kit, out: Path) -> None:
    for obj in list(bpy.data.objects):
        bpy.data.objects.remove(obj, do_unlink=True)
    for mesh in list(bpy.data.meshes):
        bpy.data.meshes.remove(mesh)
    # Godot (x, y up, z) -> Blender (x, -z, y): a proper rotation, so windings survive.
    to_blender = lambda v: (float(v[0]), float(-v[2]), float(v[1]))
    mesh = bpy.data.meshes.new(kit.name)
    mesh.from_pydata([to_blender(p) for p in kit.p], [], kit.faces)
    layers = [mesh.uv_layers.new(name=f"UV{i}") for i in range(4)]
    channels = [kit.uv, kit.part, [(e[0], e[1]) for e in kit.extra], [(e[2], e[3]) for e in kit.extra]]
    loops = mesh.loops
    vertex_of = [0] * len(loops)
    loops.foreach_get("vertex_index", vertex_of)
    for layer, data in zip(layers, channels):
        flat = []
        for v in vertex_of:
            a, b = data[v]
            flat.extend((a, 1.0 - b))  # the glTF exporter flips v back
        layer.data.foreach_set("uv", flat)
    # Two primitives: surface 0 wood and fruit (opaque), surface 1 leaf cards (alpha cut).
    for slot in ("diorama_wood", "diorama_leaf"):
        mesh.materials.append(bpy.data.materials.get(slot) or bpy.data.materials.new(slot))
    for poly, face in zip(mesh.polygons, kit.faces):
        poly.use_smooth = True
        poly.material_index = 1 if kit.part[face[0]][0] == 1.0 else 0
    if hasattr(mesh, "use_auto_smooth"):
        mesh.use_auto_smooth = True
    mesh.normals_split_custom_set_from_vertices([to_blender(n) for n in kit.n])
    obj = bpy.data.objects.new(kit.name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    bpy.ops.export_scene.gltf(filepath=str(out / f"{kit.name}.glb"), export_format="GLB", export_materials="PLACEHOLDER",
                              export_normals=True, export_texcoords=True, export_yup=True)


def main() -> None:
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    out = Path(args[0]) if args else REPO / "game/assets/look/diorama"
    out.mkdir(parents=True, exist_ok=True)
    coverage = bake_foliage(out, SEED)
    bake_bark(out, SEED + 1)
    bake_ground(out, SEED + 2)
    kits = {}
    for index, build in enumerate((broadleaf_tree, conifer_tree, fern, grass_clump, reeds, bramble)):
        rng = random.Random(SEED * 31 + index)
        kit = build(rng)
        normalise_height(kit)
        kit.rank(rng)
        export(kit, out)
        kits[kit.name] = metrics(kit, coverage)
    manifest = {"generator": "tools/look/blender/diorama_flora_kit.py", "seed": SEED, "atlas_cells": CELLS,
                "coverage": {k: round(v, 4) for k, v in coverage.items()}, "kits": kits}
    (out / "kits.json").write_text(json.dumps(manifest, indent=1) + "\n")
    for name, m in kits.items():
        print(f"[DIORAMA_KIT] {name}: {m['triangles']} tris {m['vertices']} verts cards={m['cards']} fruits={m['fruits']}x{m['berries']}"
              f" crown_r={m['crown_radius']} leaf_area={m['leaf_area']}")


if __name__ == "__main__":
    main()
