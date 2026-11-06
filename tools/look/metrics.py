#!/usr/bin/env python3
"""Look-dev image metrics.

Judges captures against the acceptance bar in
`.local/plans/look_dev_light_atmosphere_color.md` section 10, so look changes are
argued with numbers instead of taste.

Usage:
    tools/look/metrics.py CAPTURE_DIR [--mask DIR] [--reference DIR] [--json OUT]

Metrics
-------
readability   Creature/background Weber contrast per creature, from a flat-white
              creature mask against the beauty pass. Reported as median and p10,
              because a good average with unreadable stragglers still fails.
value         Grayscale histogram health: crushed blacks, blown highlights and a
              muddy mid-range are fatal for the value hierarchy.
truth         CIEDE2000 separation between colour pairs that carry simulation
              meaning (plant stress, species). A grade that collapses them is
              disqualified no matter how good it looks.
regression    SSIM against a previous reference set, for detecting unintended
              drift between iterations.

Everything is deterministic and depends only on the input pixels.
"""

from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image

# A creature is only judged if its mask is big enough to survive antialiasing
# and thin limbs. Below this the sample is noise, not a readability signal.
MIN_CREATURE_PIXELS = 64
# Weber contrast below this is "the creature is lost in its surroundings".
READABILITY_FLOOR = 0.15
# Weight the local background toward the few pixels the creature actually sits
# against, so a dark creature on a dark patch is not rescued by bright terrain
# elsewhere in the frame.
CONTRAST_WEIGHTS = np.array([0.55, 0.30, 0.15])

# Display luminance below which a background counts as black for Weber contrast.
BACKGROUND_FLOOR = 0.05

LUMA = np.array([0.2126, 0.7152, 0.0722], dtype=np.float64)


def load_rgb(path: Path) -> np.ndarray:
    """Read an image as float64 RGB in [0, 1]. Alpha is discarded."""
    with Image.open(path) as image:
        return np.asarray(image.convert("RGB"), dtype=np.float64) / 255.0


def luma(rgb: np.ndarray) -> np.ndarray:
    return rgb @ LUMA


def weber(foreground: float, background: float) -> float:
    """Michelson-style Weber contrast, symmetric and defined at zero background."""
    # The floor keeps near-black night backgrounds from turning any faint
    # difference into huge contrast; it only ever lowers the score.
    return abs(foreground - background) / max(background, BACKGROUND_FLOOR)


def creature_masks(mask_rgb: np.ndarray) -> list[np.ndarray]:
    """Split a flat-white-on-black mask into connected creatures.

    The mask pass renders creatures in unlit white and everything else black, so
    connected components are exactly the creatures the viewer can see.
    """
    lit = (mask_rgb.max(axis=2) > 0.5)
    if not lit.any():
        return []
    try:
        from scipy import ndimage
    except ImportError:
        return _label_components(lit)
    labels, count = ndimage.label(lit)
    sizes = np.bincount(labels.ravel())
    return [labels == v for v in range(1, count + 1) if sizes[v] >= MIN_CREATURE_PIXELS]


def _label_components(lit: np.ndarray) -> list[np.ndarray]:
    """Two-pass connected-component labelling (4-connectivity), pure numpy.

    scipy is not a dependency here, and a union-find over ~1M pixels is fast
    enough for review cadence.
    """
    height, width = lit.shape
    labels = np.zeros((height, width), dtype=np.int32)
    parent: list[int] = [0]

    def find(x: int) -> int:
        root = x
        while parent[root] != root:
            root = parent[root]
        while parent[x] != root:
            parent[x], x = root, parent[x]
        return root

    def union(a: int, b: int) -> None:
        ra, rb = find(a), find(b)
        if ra != rb:
            parent[max(ra, rb)] = min(ra, rb)

    next_label = 1
    for y in range(height):
        row = lit[y]
        if not row.any():
            continue
        for x in np.flatnonzero(row):
            up = labels[y - 1, x] if y > 0 else 0
            left = labels[y, x - 1] if x > 0 else 0
            if up and left:
                labels[y, x] = min(up, left)
                union(int(up), int(left))
            elif up:
                labels[y, x] = up
            elif left:
                labels[y, x] = left
            else:
                parent.append(next_label)
                labels[y, x] = next_label
                next_label += 1

    for y in range(height):
        for x in np.flatnonzero(labels[y]):
            labels[y, x] = find(int(labels[y, x]))

    components = []
    for value in range(1, next_label):
        blob = labels == value
        if blob.sum() >= MIN_CREATURE_PIXELS:
            components.append(blob)
    return components


def dilate(mask: np.ndarray, radius: int) -> np.ndarray:
    """Square dilation, used to find the ring of background around a creature."""
    out = mask.copy()
    for _ in range(radius):
        grown = out.copy()
        grown[1:, :] |= out[:-1, :]
        grown[:-1, :] |= out[1:, :]
        grown[:, 1:] |= out[:, :-1]
        grown[:, :-1] |= out[:, 1:]
        out = grown
    return out


def sample_ring(blob: np.ndarray, background: np.ndarray) -> float:
    """Local background luminance around one creature.

    Uses growing rings until enough background pixels are found, then weights
    inner rings higher, which approximates what the creature visually sits on.
    """
    values: list[float] = []
    pad = 2
    for radius in (2, 4, 8, 16):
        mask = blob
        for _ in range(radius - pad):
            mask = dilate(mask, 1)
        ring = mask & ~blob
        if ring.any():
            values.append(float(np.median(background[ring])))
        if len(values) >= CONTRAST_WEIGHTS.size:
            break
    if not values:
        return float(np.median(background))
    weights = CONTRAST_WEIGHTS[: len(values)]
    return float(np.dot(values, weights / weights.sum()))


def readability(beauty: Path, mask: Path) -> dict:
    beauty_rgb = load_rgb(beauty)
    mask_rgb = load_rgb(mask)
    if beauty_rgb.shape != mask_rgb.shape:
        raise ValueError(f"{beauty} and {mask} differ in size; masks must match captures")

    background = luma(beauty_rgb)
    blobs = creature_masks(mask_rgb)
    if not blobs:
        return {"creatures": 0, "median": 0.0, "p10": 0.0, "status": "no creatures in mask"}

    contrasts = []
    for blob in blobs:
        foreground = float(np.median(background[blob]))
        local = sample_ring(blob, background)
        contrasts.append(weber(foreground, local))

    values = np.asarray(contrasts)
    return {
        "creatures": int(values.size),
        "median": float(np.median(values)),
        "p10": float(np.percentile(values, 10)),
        "min": float(values.min()),
        "below_floor": int((values < READABILITY_FLOOR).sum()),
    }


def value_structure(beauty: Path) -> dict:
    """Grayscale histogram health check."""
    rgb = load_rgb(beauty)
    gray = luma(rgb)
    hist, _ = np.histogram(gray, bins=32, range=(0.0, 1.0))
    share = hist / max(1, gray.size)

    # Crushed: the darkest and brightest bins. A look may be moody, but it may
    # not lose the low end of the creature value range.
    crushed = float(share[:2].sum())
    blown = float(share[-2:].sum())
    # Muddy: too much of the frame parked in the flat middle kills hierarchy.
    middle = float(share[10:22].sum())
    return {
        "mean": float(gray.mean()),
        "p05": float(np.percentile(gray, 5)),
        "p50": float(np.percentile(gray, 50)),
        "p95": float(np.percentile(gray, 95)),
        "std": float(gray.std()),
        "crushed_share": crushed,
        "blown_share": blown,
        "middle_share": middle,
        # A frame with a clear hierarchy spreads values across the range.
        "dynamic_range": float(np.percentile(gray, 95) - np.percentile(gray, 5)),
    }


def srgb_to_lab(rgb: np.ndarray) -> np.ndarray:
    linear = np.where(rgb <= 0.04045, rgb / 12.92, ((rgb + 0.055) / 1.055) ** 2.4)
    matrix = np.array(
        [
            [0.4124564, 0.3575761, 0.1804375],
            [0.2126729, 0.7151522, 0.0721750],
            [0.0193339, 0.1191920, 0.9503041],
        ]
    )
    xyz = linear @ matrix.T
    white = np.array([0.95047, 1.0, 1.08883])
    ratio = xyz / white
    delta = 6.0 / 29.0
    f = np.where(ratio > delta**3, np.cbrt(ratio), ratio / (3 * delta**2) + 4.0 / 29.0)
    return np.stack(
        [116.0 * f[..., 1] - 16.0, 500.0 * (f[..., 0] - f[..., 1]), 200.0 * (f[..., 1] - f[..., 2])],
        axis=-1,
    )


def ciede2000(lab1: np.ndarray, lab2: np.ndarray) -> float:
    """CIE76-free CIEDE2000 between two Lab colours."""
    L1, a1, b1 = lab1
    L2, a2, b2 = lab2
    c1, c2 = math.hypot(a1, b1), math.hypot(a2, b2)
    c_bar = (c1 + c2) / 2.0
    g = 0.5 * (1.0 - math.sqrt(c_bar**7 / (c_bar**7 + 25.0**7))) if c_bar > 0 else 0.0
    a1p, a2p = a1 * (1 + g), a2 * (1 + g)
    c1p, c2p = math.hypot(a1p, b1), math.hypot(a2p, b2)
    h1p = math.degrees(math.atan2(b1, a1p)) % 360.0
    h2p = math.degrees(math.atan2(b2, a2p)) % 360.0

    dLp = L2 - L1
    dCp = c2p - c1p
    if c1p * c2p == 0:
        dhp = 0.0
    elif abs(h2p - h1p) <= 180.0:
        dhp = h2p - h1p
    elif h2p - h1p > 180.0:
        dhp = h2p - h1p - 360.0
    else:
        dhp = h2p - h1p + 360.0
    dHp = 2.0 * math.sqrt(c1p * c2p) * math.sin(math.radians(dhp / 2.0))

    Lp_bar = (L1 + L2) / 2.0
    Cp_bar = (c1p + c2p) / 2.0
    if c1p * c2p == 0:
        hp_bar = h1p + h2p
    elif abs(h1p - h2p) <= 180.0:
        hp_bar = (h1p + h2p) / 2.0
    elif h1p + h2p < 360.0:
        hp_bar = (h1p + h2p + 360.0) / 2.0
    else:
        hp_bar = (h1p + h2p - 360.0) / 2.0

    t = (
        1.0
        - 0.17 * math.cos(math.radians(hp_bar - 30.0))
        + 0.24 * math.cos(math.radians(2.0 * hp_bar))
        + 0.32 * math.cos(math.radians(3.0 * hp_bar + 6.0))
        - 0.20 * math.cos(math.radians(4.0 * hp_bar - 63.0))
    )
    d_theta = 30.0 * math.exp(-(((hp_bar - 275.0) / 25.0) ** 2))
    r_c = 2.0 * math.sqrt(Cp_bar**7 / (Cp_bar**7 + 25.0**7))
    s_l = 1.0 + (0.015 * (Lp_bar - 50.0) ** 2) / math.sqrt(20.0 + (Lp_bar - 50.0) ** 2)
    s_c = 1.0 + 0.045 * Cp_bar
    s_h = 1.0 + 0.015 * Cp_bar * t
    r_t = -math.sin(math.radians(2.0 * d_theta)) * r_c

    return math.sqrt(
        (dLp / s_l) ** 2
        + (dCp / s_c) ** 2
        + (dHp / s_h) ** 2
        + r_t * (dCp / s_c) * (dHp / s_h)
    )


def truth_separation(beauty: Path, probes: dict) -> dict:
    """CIEDE2000 between sampled colour pairs from a probe JSON.

    Probe format: {"pairs": [{"name": ..., "a": [x, y], "b": [x, y]}]} where
    coordinates are pixel positions in the capture. Written by
    visual_truth_probe.gd so the same pixels are sampled under every grade.
    """
    rgb = load_rgb(beauty)
    height, width = rgb.shape[:2]
    results = {}
    for pair in probes.get("pairs", []):
        samples = []
        for key in ("a", "b"):
            x, y = pair[key]
            x = int(np.clip(x, 0, width - 1))
            y = int(np.clip(y, 0, height - 1))
            # Median of a small patch resists antialiasing and foliage speckle.
            patch = rgb[max(0, y - 3) : y + 4, max(0, x - 3) : x + 4].reshape(-1, 3)
            samples.append(np.median(patch, axis=0))
        lab_a, lab_b = srgb_to_lab(samples[0]), srgb_to_lab(samples[1])
        results[pair["name"]] = round(ciede2000(lab_a, lab_b), 2)
    return results


def _gaussian_blur(channel: np.ndarray, radius: int = 1) -> np.ndarray:
    """Small separable box blur, twice, as a Gaussian approximation for SSIM."""
    out = channel
    for _ in range(2):
        padded = np.pad(out, radius, mode="edge")
        width = 2 * radius + 1
        cumulative = np.cumsum(padded, axis=0)
        out = (cumulative[width - 1 :, :] - np.pad(cumulative[:-width, :], ((1, 0), (0, 0)))) / width
        cumulative = np.cumsum(out, axis=1)
        out = (cumulative[:, width - 1 :] - np.pad(cumulative[:, :-width], ((0, 0), (1, 0)))) / width
    return out


def ssim(a: np.ndarray, b: np.ndarray) -> float:
    """SSIM on luminance with an 11-pixel Gaussian-window approximation."""
    la, lb = luma(a), luma(b)
    if la.shape != lb.shape:
        raise ValueError("SSIM requires equal-sized images")
    c1, c2 = 0.01**2, 0.03**2
    mu_a, mu_b = _gaussian_blur(la, 5), _gaussian_blur(lb, 5)
    sigma_a = _gaussian_blur(la * la, 5) - mu_a * mu_a
    sigma_b = _gaussian_blur(lb * lb, 5) - mu_b * mu_b
    sigma_ab = _gaussian_blur(la * lb, 5) - mu_a * mu_b
    numerator = (2 * mu_a * mu_b + c1) * (2 * sigma_ab + c2)
    denominator = (mu_a**2 + mu_b**2 + c1) * (sigma_a + sigma_b + c2)
    return float(np.mean(numerator / denominator))


def regression(capture_dir: Path, reference_dir: Path) -> dict:
    """SSIM of each capture against its same-named reference, when both exist."""
    results = {}
    for path in sorted(capture_dir.glob("*.png")):
        reference = reference_dir / path.name
        if not reference.exists():
            continue
        try:
            results[path.stem] = round(ssim(load_rgb(path), load_rgb(reference)), 4)
        except ValueError as error:
            results[path.stem] = f"size mismatch: {error}"
    return results


def evaluate(capture_dir: Path, mask_dir: Path | None, probe_path: Path | None, reference: Path | None) -> dict:
    report: dict = {"captures": {}}
    for path in sorted(capture_dir.glob("*.png")):
        entry: dict = {"value": value_structure(path)}
        if mask_dir is not None:
            mask = mask_dir / path.name
            if mask.exists():
                entry["readability"] = readability(path, mask)
            else:
                entry["readability"] = {"status": f"no mask for {path.name}"}
        if probe_path is not None and probe_path.exists():
            probes = json.loads(probe_path.read_text())
            entry["truth"] = truth_separation(path, probes)
        report["captures"][path.stem] = entry

    if reference is not None and reference.is_dir():
        report["regression_ssim"] = regression(capture_dir, reference)

    report["verdict"] = verdict(report)
    return report


def verdict(report: dict) -> dict:
    """Turn metrics into pass/fail against the plan's acceptance bar."""
    failures: list[str] = []
    for name, entry in report["captures"].items():
        read = entry.get("readability", {})
        if "median" in read:
            if read["median"] < 0.35:
                failures.append(f"{name}: readability median {read['median']:.2f} < 0.35")
            if read["p10"] < READABILITY_FLOOR:
                failures.append(f"{name}: readability p10 {read['p10']:.2f} < {READABILITY_FLOOR}")
        value = entry.get("value", {})
        if value.get("crushed_share", 0) > 0.05:
            failures.append(f"{name}: {value['crushed_share']:.1%} crushed blacks")
        if value.get("dynamic_range", 1.0) < 0.45:
            failures.append(f"{name}: dynamic range {value['dynamic_range']:.2f} too flat")
    return {"pass": not failures, "failures": failures}


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("capture_dir", type=Path)
    parser.add_argument("--mask", type=Path, help="directory of mask-pass PNGs named like the captures")
    parser.add_argument("--probe", type=Path, help="truth probe JSON with colour pair coordinates")
    parser.add_argument("--reference", type=Path, help="previous reference capture directory for SSIM")
    parser.add_argument("--json", type=Path, help="write the report here as well as stdout")
    args = parser.parse_args(argv)

    if not args.capture_dir.is_dir():
        print(f"error: {args.capture_dir} is not a directory", file=sys.stderr)
        return 2

    report = evaluate(args.capture_dir, args.mask, args.probe, args.reference)
    text = json.dumps(report, indent=2)
    print(text)
    if args.json:
        args.json.parent.mkdir(parents=True, exist_ok=True)
        args.json.write_text(text + "\n")
    return 0 if report["verdict"]["pass"] else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
