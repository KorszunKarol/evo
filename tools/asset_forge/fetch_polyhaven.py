"""Fetch editable CC0 model sources and restore foliage alpha for glTF imports."""
import json
import subprocess
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
ASSETS = ("grass_medium_01", "fern_02", "shrub_04", "rock_07", "dead_tree_trunk", "island_tree_01", "wild_rooibos_bush")


def download(url, target):
    target.parent.mkdir(parents=True, exist_ok=True)
    if not target.exists():
        subprocess.run(["curl", "--fail", "--location", "--retry", "3", "--silent", "--show-error", url, "--output", str(target)], check=True)


def main():
    for name in ASSETS:
        folder = ROOT / "assets/source/polyhaven" / name
        folder.mkdir(parents=True, exist_ok=True)
        download(f"https://api.polyhaven.com/files/{name}", folder / "files.json")
        metadata = json.loads((folder / "files.json").read_text())
        source = metadata["gltf"]["1k"]["gltf"]
        target = folder / f"{name}.gltf"
        download(source["url"], target)
        for relative, item in source["include"].items():
            download(item["url"], folder / relative)
        document = json.loads(target.read_text())
        if "Alpha" in metadata:
            download(metadata["Alpha"]["2k"]["png"]["url"], folder / "textures/alpha.png")
            download(metadata["Diffuse"]["2k"]["jpg"]["url"], folder / "textures/diffuse.jpg")
            diffuse = Image.open(folder / "textures/diffuse.jpg").convert("RGBA")
            alpha = Image.open(folder / "textures/alpha.png").convert("L")
            diffuse.putalpha(alpha.resize(diffuse.size))
            diffuse.save(folder / "textures/foliage.png")
            for mat in document["materials"]:
                index = mat["pbrMetallicRoughness"]["baseColorTexture"]["index"]
                image_index = document["textures"][index]["source"]
                document["images"][image_index]["uri"] = "textures/foliage.png"
                document["images"][image_index]["mimeType"] = "image/png"
                mat["alphaMode"] = "MASK"
                mat["alphaCutoff"] = 0.4
                mat["doubleSided"] = True
        if "leaves_alpha" in metadata:
            download(metadata["leaves_alpha"]["1k"]["png"]["url"], folder / "textures/leaves_alpha.png")
            download(metadata["leaves_diff"]["1k"]["jpg"]["url"], folder / "textures/leaves_diff.jpg")
            diffuse = Image.open(folder / "textures/leaves_diff.jpg").convert("RGBA")
            alpha = Image.open(folder / "textures/leaves_alpha.png").convert("L")
            diffuse.putalpha(alpha.resize(diffuse.size))
            diffuse.save(folder / "textures/leaves.png")
            for mat in document["materials"]:
                if not mat["name"].endswith("_leaves"):
                    continue
                index = mat["pbrMetallicRoughness"]["baseColorTexture"]["index"]
                image_index = document["textures"][index]["source"]
                document["images"][image_index]["uri"] = "textures/leaves.png"
                document["images"][image_index]["mimeType"] = "image/png"
                mat["alphaMode"] = "MASK"
                mat["alphaCutoff"] = 0.4
                mat["doubleSided"] = True
        target.write_text(json.dumps(document, indent=2) + "\n")
        print("Prepared", name, flush=True)


if __name__ == "__main__":
    main()
