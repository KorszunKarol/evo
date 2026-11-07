#!/usr/bin/env python3
"""Paintover style targets: repaint real in-engine frames in candidate art directions.

    tools/look/paintover.py OUT_DIR --frames a.png b.png ... [--directions d1,d2] [--models m1,m2]

Each (direction, frame, model) is one image-edit request against the Vilao
OpenAI-compatible endpoint. Results are style *targets* for tuning the renderer
toward, never shipped assets. Prompts are stored next to every output so a
target can be regenerated or audited. The API key is read from
~/.config/claude-vilao/api-key and never printed.
"""
from __future__ import annotations

import argparse
import base64
import concurrent.futures as cf
import json
import sys
import time
from pathlib import Path

import requests

BASE = "https://api.vilao.ai/v1"
KEY_PATH = Path.home() / ".config/claude-vilao/api-key"
MODELS = ["imx/gpt-image-2.5-flare", "veo/gemini-3.0-pro-image"]

# Shared constraints: the paintover must stay a frame of *this* game.
KEEP = (
    "Restyle this landscape image from a nature simulation game. Keep the camera angle, "
    "composition, hills, ponds and shorelines, every plant clump and every small animal in the "
    "same place and size. Keep the lighting direction and time of day. Add nothing new: no "
    "buildings, no text, no interface, no weather. The scene is a small floating island "
    "above a sea of clouds. Change only the art style to:"
)

DIRECTIONS = {
    "painted_specimen": (
        "Lush hand-painted background art: rich saturated greens under warm light, painterly "
        "brush texture with grass simplified into large soft value shapes, jewel-like clear "
        "teal water that is darker where deep, a big soft cumulus cloud sea far below the island. "
        "The island's straight cut edge is a thick cross-section of the earth: dark topsoil, "
        "layered ochre and umber soil strata, pale fine roots reaching down under the plants, "
        "a damp darker band where groundwater sits, and below it a craggy rock mass with hanging "
        "roots. Shadows are cool blue-violet, light is warm. If it is night, the scene is moonlit "
        "and calm with a deep blue palette and stars; at sunset, the clouds glow gold and rose."
    ),
    "specimen": (
        "Living specimen diorama. The island is a precious miniature under a single warm lamp: "
        "tilt-shift depth of field, crisp focal plane, soft gouache simplification of grass into "
        "large painted value shapes, warm amber light against cool blue-violet shadows, the "
        "island's cut cliff shows layered soil strata and hanging roots like a museum cross-section. "
        "Deep velvety surroundings, quiet and expensive-looking."
    ),
    "painted_world": (
        "Lush hand-painted background art style. Rich saturated greens with warm "
        "yellow-green light, big soft cumulus cloud sea, painterly brush texture, luminous "
        "atmospheric perspective, shadows tinted blue-green, water clear and jewel-like. "
        "Warm, inviting, full of air and life."
    ),
    "ink_plate": (
        "Graphic naturalist illustration in the French ligne-claire comics tradition: confident "
        "thin ink outlines around terrain contours, plants and creatures, flat colour fields with "
        "two-tone cel shading, a restrained palette of sage, ochre, rust and teal, subtle paper "
        "grain, clean readable shapes, sci-fi field-survey atmosphere."
    ),
    "field_plate": (
        "Victorian natural-history plate in watercolour and ink on warm cream paper: soft wet "
        "washes, granulating pigment, delicate pen hatching in shadows, muted earth palette with "
        "botanical greens, creatures picked out crisply as if drawn by a field naturalist."
    ),
    "luminous_dusk": (
        "Stylised premium 3D with a luminous, slightly magical palette: soft global illumination, "
        "chunky simplified forms, warm rim light, glowing backlit leaves, gentle bloom, creatures "
        "with soft subsurface glow, deep teal water with bright caustic highlights, clean "
        "pastel-tinted sky. Polished, cosy and highly readable."
    ),
}


def edit(frame: Path, prompt: str, model: str, key: str, size: str) -> bytes:
    with frame.open("rb") as image:
        r = requests.post(
            f"{BASE}/images/edits",
            headers={"Authorization": f"Bearer {key}"},
            data={"model": model, "prompt": prompt, "size": size, "n": "1"},
            files={"image": (frame.name, image, "image/png")},
            timeout=300,
        )
    if r.status_code != 200:
        raise RuntimeError(f"{r.status_code}: {r.text[:300]}")
    item = r.json()["data"][0]
    if item.get("b64_json"):
        return base64.b64decode(item["b64_json"])
    return requests.get(item["url"], timeout=120).content


def job(out: Path, direction: str, frame: Path, model: str, key: str, size: str) -> str:
    name = f"{direction}__{frame.parent.name}_{frame.stem}__{model.split('/')[-1]}"
    target = out / f"{name}.png"
    if target.exists():
        return f"cached {name}"
    prompt = f"{KEEP} {DIRECTIONS[direction]}"
    start = time.time()
    err = ""
    for _ in range(2):
        try:
            data = edit(frame, prompt, model, key, size)
            target.write_bytes(data)
            (out / f"{name}.json").write_text(json.dumps(
                {"model": model, "direction": direction, "source": str(frame), "prompt": prompt}, indent=1))
            return f"ok {name} {time.time() - start:.0f}s"
        except Exception as exc:  # retry once; endpoints are flaky
            err = str(exc)
    return f"FAIL {name}: {err}"


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("out", type=Path)
    ap.add_argument("--frames", type=Path, nargs="+", required=True)
    ap.add_argument("--directions", default=",".join(DIRECTIONS))
    ap.add_argument("--models", default=",".join(MODELS))
    ap.add_argument("--size", default="1536x1024")
    ap.add_argument("--workers", type=int, default=8)
    args = ap.parse_args(argv)
    key = KEY_PATH.read_text().strip()
    args.out.mkdir(parents=True, exist_ok=True)
    jobs = [(d, f, m) for d in args.directions.split(",") for f in args.frames for m in args.models.split(",")]
    with cf.ThreadPoolExecutor(args.workers) as pool:
        for line in pool.map(lambda j: job(args.out, j[0], j[1], j[2], key, args.size), jobs):
            print(line, flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
