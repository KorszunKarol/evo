#!/usr/bin/env python3
"""Run the local TripoSR image-to-GLB pipeline from this repo."""

from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
from pathlib import Path


def repo_root() -> Path:
    return Path(__file__).resolve().parents[2]


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Convert one concept image to a GLB using the local TripoSR install."
    )
    parser.add_argument("image", type=Path, help="Input concept image.")
    parser.add_argument(
        "--name",
        default="asset",
        help="Output asset folder/name under .local/asset_forge/outputs.",
    )
    parser.add_argument(
        "--mc-resolution",
        type=int,
        default=64,
        help="Marching-cubes resolution. 64 is quick; 128+ is heavier.",
    )
    parser.add_argument(
        "--chunk-size",
        type=int,
        default=1024,
        help="TripoSR evaluation chunk size. Lower values use less VRAM.",
    )
    parser.add_argument(
        "--remove-bg",
        action="store_true",
        help="Let TripoSR/rembg remove the image background. Omit for prompt images with plain gray background.",
    )
    parser.add_argument(
        "--copy-to",
        type=Path,
        help="Optional final GLB path to copy the generated mesh to.",
    )
    args = parser.parse_args()

    root = repo_root()
    image_path = args.image if args.image.is_absolute() else root / args.image
    if not image_path.exists():
        parser.error(f"input image does not exist: {image_path}")

    venv_python = root / ".local/asset_forge/venv/bin/python"
    triposr_dir = root / ".local/asset_forge/vendor/TripoSR"
    run_py = triposr_dir / "run.py"
    if not venv_python.exists() or not run_py.exists():
        parser.error(
            "local TripoSR install is missing; expected .local/asset_forge/venv and vendor/TripoSR"
        )

    output_dir = root / ".local/asset_forge/outputs" / args.name
    (output_dir / "0").mkdir(parents=True, exist_ok=True)

    command = [
        str(venv_python),
        str(run_py),
        str(image_path),
        "--output-dir",
        str(output_dir),
        "--model-save-format",
        "glb",
        "--mc-resolution",
        str(args.mc_resolution),
        "--chunk-size",
        str(args.chunk_size),
    ]
    if not args.remove_bg:
        command.append("--no-remove-bg")

    subprocess.run(command, cwd=triposr_dir, check=True)

    generated = output_dir / "0/mesh.glb"
    if not generated.exists():
        print(f"expected output was not produced: {generated}", file=sys.stderr)
        return 1

    print(generated)
    if args.copy_to is not None:
        target = args.copy_to if args.copy_to.is_absolute() else root / args.copy_to
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(generated, target)
        print(target)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
