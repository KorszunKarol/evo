#!/usr/bin/env python3
"""Compose paintover results into one sheet per direction plus an overview.

    tools/look/style_sheet.py STYLE_DIR

Rows are art directions, columns are source frames; the first row is the
in-engine original so each target is judged against what we render today.
"""
from __future__ import annotations

import sys
from collections import defaultdict
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

CELL = (560, 336)
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"


def fit(path: Path) -> Image.Image:
    with Image.open(path) as im:
        im = im.convert("RGB")
        scale = max(CELL[0] / im.width, CELL[1] / im.height)
        im = im.resize((round(im.width * scale), round(im.height * scale)), Image.Resampling.LANCZOS)
        x, y = (im.width - CELL[0]) // 2, (im.height - CELL[1]) // 2
        return im.crop((x, y, x + CELL[0], y + CELL[1]))


def main(argv: list[str]) -> int:
    root = Path(argv[0])
    import json
    grid: dict[str, dict[str, Path]] = defaultdict(dict)
    sources: dict[str, Path] = {}
    for meta in sorted(root.glob("*.json")):
        info = json.loads(meta.read_text())
        frame = meta.stem.split("__")[1]
        grid[info["direction"]][frame] = meta.with_suffix(".png")
        sources[frame] = Path(info["source"])
    frames = sorted(sources)
    rows = [("in-engine today", {f: sources[f] for f in frames})] + sorted(grid.items())
    font = ImageFont.truetype(FONT, 20)
    label = 190
    sheet = Image.new("RGB", (label + CELL[0] * len(frames), CELL[1] * len(rows)), (16, 18, 22))
    draw = ImageDraw.Draw(sheet)
    for r, (name, cells) in enumerate(rows):
        y = r * CELL[1]
        draw.text((12, y + 14), name.replace("_", " "), fill=(235, 235, 235), font=font)
        for c, frame in enumerate(frames):
            if frame in cells and cells[frame].exists():
                sheet.paste(fit(cells[frame]), (label + c * CELL[0], y))
    out = root / "directions.jpg"
    sheet.save(out, quality=86)
    print(out)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
