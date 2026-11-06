#!/usr/bin/env python3
"""LookBench: render the capture matrix and compose one labelled contact sheet.

    tools/look/bench.py RUN [--tier compat|forward] [--phases noon,golden,...]
                            [--shots hero,wide,...] [--warmup 12] [--sheet-only]

Renders hero/wide/medium/close x noon/golden/sunset/dusk/night through
game/tools/CaptureRig.tscn (beauty + creature mask), then writes
.local/look/RUN/sheet.jpg and report.json with per-phase readability (Weber
contrast, median/p10 over every judged creature), value structure and GPU ms.

compat  runs Godot Compatibility in WSL on the real GPU (WSLg).
forward stages the project on Windows and runs Forward+ on Vulkan; output is
        copied back into .local/look/RUN.
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
import metrics  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
GODOT = ROOT / "tools/godot/Godot_v4.4.1-stable_linux.x86_64"
WIN_STAGE_OUT = Path("/mnt/c/dev/evolution-look/out")
PHASES = ["noon", "golden", "sunset", "dusk", "night"]
SHOTS = ["hero", "wide", "medium", "close"]
CELL = (480, 270)
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
FONT_BOLD = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"


def render(run_dir: Path, tier: str, phases: list[str], shots: list[str], warmup: float, extra_env: dict) -> int:
    env = dict(os.environ)
    env.update({
        "EVOL_CAPTURE_WARMUP": str(warmup),
        "EVOL_CAPTURE_PHASES": ",".join(phases),
        "EVOL_CAPTURE_SHOTS": ",".join(shots),
        "EVOL_CAPTURE_MASK": "1",
    })
    env.update(extra_env)
    if tier == "compat":
        env["MESA_D3D12_DEFAULT_ADAPTER_NAME"] = "NVIDIA"
        env.pop("LIBGL_ALWAYS_SOFTWARE", None)
        env["EVOL_CAPTURE_DIR"] = str(run_dir)
        cmd = [str(GODOT), "--path", str(ROOT / "game"), "--display-driver", "x11",
               "--rendering-driver", "opengl3", "--rendering-method", "gl_compatibility",
               "--resolution", env.get("EVOL_CAPTURE_RES", "1280x720"), "--fixed-fps", "30",
               "--disable-vsync", "res://tools/CaptureRig.tscn"]
        with open(run_dir / "log.txt", "w") as log:
            code = subprocess.call(cmd, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=900)
    else:
        name = run_dir.name
        code = subprocess.call([str(ROOT / "tools/windows/look_bench_from_wsl.sh"), name], env=env, timeout=1800)
        src = WIN_STAGE_OUT / name
        if src.is_dir():
            shutil.copytree(src, run_dir, dirs_exist_ok=True)
    log = (run_dir / "log.txt").read_text(errors="replace") if (run_dir / "log.txt").exists() else ""
    errors = [l for l in log.splitlines() if "SCRIPT ERROR" in l or "SHADER ERROR" in l or l.startswith("ERROR")]
    for line in errors[:20]:
        print("  !", line)
    return code


def creature_contrasts(beauty: Path, mask: Path) -> list[float]:
    rgb = metrics.load_rgb(beauty)
    lum = metrics.luma(rgb)
    out = []
    for blob in metrics.creature_masks(metrics.load_rgb(mask)):
        out.append(metrics.weber(float(np.median(lum[blob])), metrics.sample_ring(blob, lum)))
    return out


def analyse(run_dir: Path, phases: list[str], shots: list[str]) -> dict:
    timings = {}
    if (run_dir / "timings.json").exists():
        timings = json.loads((run_dir / "timings.json").read_text())
    report = {"renderer": timings.get("renderer"), "adapter": timings.get("adapter"), "phases": {}, "cells": {}}
    for phase in phases:
        values: list[float] = []
        for shot in shots:
            beauty = run_dir / phase / f"{shot}.png"
            mask = run_dir / phase / "mask" / f"{shot}.png"
            if not beauty.exists():
                continue
            cell = {"value": metrics.value_structure(beauty)}
            if mask.exists():
                c = creature_contrasts(beauty, mask)
                values += c
                cell["readability"] = {"n": len(c), "median": float(np.median(c)) if c else None,
                                       "p10": float(np.percentile(c, 10)) if c else None}
            cell["timing"] = timings.get("shots", {}).get(f"{phase}/{shot}", {})
            report["cells"][f"{phase}/{shot}"] = cell
        report["phases"][phase] = {
            "creatures": len(values),
            "median": float(np.median(values)) if values else None,
            "p10": float(np.percentile(values, 10)) if values else None,
            "gpu_p50_max": max((report["cells"].get(f"{phase}/{s}", {}).get("timing", {}).get("gpu_p50", 0.0)
                                for s in shots), default=0.0),
        }
    return report


def sheet(run_dir: Path, phases: list[str], shots: list[str], report: dict, title: str) -> Path:
    font = ImageFont.truetype(FONT, 15)
    bold = ImageFont.truetype(FONT_BOLD, 17)
    label_w, head_h = 150, 34
    width = label_w + CELL[0] * len(shots)
    height = head_h * 2 + CELL[1] * len(phases)
    img = Image.new("RGB", (width, height), (18, 20, 24))
    draw = ImageDraw.Draw(img)
    draw.text((10, 8), title, fill=(235, 235, 235), font=bold)
    for i, shot in enumerate(shots):
        draw.text((label_w + i * CELL[0] + 8, head_h + 8), shot, fill=(200, 200, 200), font=bold)
    for r, phase in enumerate(phases):
        y = head_h * 2 + r * CELL[1]
        ph = report["phases"].get(phase, {})
        draw.text((10, y + 10), phase, fill=(235, 235, 235), font=bold)
        if ph.get("median") is not None:
            draw.text((10, y + 36), f"read med {ph['median']:.2f}", fill=(190, 210, 190), font=font)
            draw.text((10, y + 56), f"read p10 {ph['p10']:.2f}", fill=(190, 210, 190), font=font)
            draw.text((10, y + 76), f"n={ph['creatures']}", fill=(150, 150, 150), font=font)
        if ph.get("gpu_p50_max"):
            draw.text((10, y + 100), f"gpu {ph['gpu_p50_max']:.1f} ms", fill=(210, 190, 160), font=font)
        for c, shot in enumerate(shots):
            path = run_dir / phase / f"{shot}.png"
            x = label_w + c * CELL[0]
            if path.exists():
                with Image.open(path) as frame:
                    img.paste(frame.convert("RGB").resize(CELL, Image.Resampling.LANCZOS), (x, y))
            cell = report["cells"].get(f"{phase}/{shot}", {}).get("readability", {})
            if cell.get("median") is not None:
                tag = f"{cell['median']:.2f}/{cell['p10']:.2f} n{cell['n']}"
                draw.rectangle((x + 4, y + CELL[1] - 22, x + 8 + 9 * len(tag), y + CELL[1] - 4), fill=(0, 0, 0))
                draw.text((x + 7, y + CELL[1] - 22), tag, fill=(230, 230, 230), font=font)
    out = run_dir / "sheet.jpg"
    img.save(out, quality=88)
    return out


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("run")
    ap.add_argument("--tier", choices=["compat", "forward"], default="compat")
    ap.add_argument("--phases", default=",".join(PHASES))
    ap.add_argument("--shots", default=",".join(SHOTS))
    ap.add_argument("--warmup", type=float, default=12.0)
    ap.add_argument("--sheet-only", action="store_true", help="re-analyse an existing run")
    ap.add_argument("--env", action="append", default=[], help="extra KEY=VALUE for the rig")
    args = ap.parse_args(argv)
    phases = [p for p in args.phases.split(",") if p]
    shots = [s for s in args.shots.split(",") if s]
    run_dir = ROOT / ".local/look" / args.run
    if not args.sheet_only:
        if run_dir.exists():
            shutil.rmtree(run_dir)
        run_dir.mkdir(parents=True)
        extra = dict(kv.split("=", 1) for kv in args.env)
        code = render(run_dir, args.tier, phases, shots, args.warmup, extra)
        if code != 0:
            print(f"render exited {code}")
    report = analyse(run_dir, phases, shots)
    rev = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
    title = f"{args.run}  ·  {report.get('renderer') or args.tier}  ·  {report.get('adapter') or ''}  ·  {rev}"
    out = sheet(run_dir, phases, shots, report, title)
    (run_dir / "report.json").write_text(json.dumps(report, indent=1))
    print(out)
    for phase, ph in report["phases"].items():
        med = "-" if ph["median"] is None else f"{ph['median']:.2f}"
        p10 = "-" if ph["p10"] is None else f"{ph['p10']:.2f}"
        print(f"  {phase:7s} read med {med:>5s} p10 {p10:>5s} n={ph['creatures']:3d}  gpu {ph['gpu_p50_max']:.2f} ms")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
