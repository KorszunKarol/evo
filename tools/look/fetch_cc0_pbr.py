#!/usr/bin/env python3
"""Download a reproducible 2K CC0 nature material kit from Poly Haven."""

from __future__ import annotations

import hashlib
import json
import urllib.request
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
DEST = ROOT / "game/assets/vendor/pbr"
API = "https://api.polyhaven.com"
TEXTURES = {
    "meadow": "grass_ground",
    "humus": "forest_floor",
    "mud": "brown_mud_leaves_01",
    "cliff": "rock_pitted_mossy",
    "shore": "ganges_river_pebbles",
    "oak_bark": "jolcham_oak_bark_01",
    "pine_bark": "pine_bark",
}
PROPS = ("rock_moss_set_01", "dead_tree_trunk", "boulder_01")


def fetch_json(url: str) -> dict:
    request = urllib.request.Request(url, headers={"User-Agent": "evolution-sim-cc0-kit/1.0"})
    with urllib.request.urlopen(request, timeout=45) as response:
        return json.load(response)


def download(url: str, path: Path, manifest: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.exists():
        request = urllib.request.Request(url, headers={"User-Agent": "evolution-sim-cc0-kit/1.0"})
        with urllib.request.urlopen(request, timeout=90) as response, path.open("wb") as output:
            output.write(response.read())
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    manifest["files"][str(path.relative_to(DEST))] = digest


def main() -> None:
    manifest = {"source": "Poly Haven API", "license": "CC0", "resolution": "2k", "assets": {}, "files": {}}
    for category, asset_id in TEXTURES.items():
        files = fetch_json(f"{API}/files/{asset_id}")
        maps = {}
        for channel in ("Diffuse", "nor_gl", "Rough", "Displacement"):
            variants = files.get(channel, {}).get("2k", {})
            preferred = variants.get("jpg") or variants.get("png") or variants.get("exr")
            if preferred:
                suffix = preferred["url"].rsplit(".", 1)[-1]
                filename = f"{category}_{channel.lower()}.{suffix}"
                download(preferred["url"], DEST / "textures" / filename, manifest)
                maps[channel] = filename
        manifest["assets"][asset_id] = {"category": category, "license": "CC0", "maps": maps}

    for asset_id in PROPS:
        files = fetch_json(f"{API}/files/{asset_id}")
        gltf_files = files.get("gltf", {}).get("2k", {}).get("gltf", {})
        if not gltf_files:
            gltf_files = files.get("gltf", {}).get("1k", {}).get("gltf", {})
        gltf_name = f"{asset_id}.gltf"
        base = DEST / "props" / asset_id
        download(gltf_files["url"], base / gltf_name, manifest)
        included = gltf_files.get("include", {})
        for relative, info in included.items():
            download(info["url"], base / relative, manifest)
        manifest["assets"][asset_id] = {"category": "prop", "license": "CC0", "entry": f"props/{asset_id}/{gltf_name}"}

    DEST.mkdir(parents=True, exist_ok=True)
    (DEST / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"Downloaded {len(manifest['files'])} files for {len(manifest['assets'])} CC0 assets into {DEST}")


if __name__ == "__main__":
    main()
