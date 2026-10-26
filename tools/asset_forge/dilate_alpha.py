"""Dilate RGB under transparent pixels so cutout foliage mipmaps do not turn black."""
from pathlib import Path
import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
for path in (ROOT / "assets/source/polyhaven").glob("*/textures/foliage.png"):
    image = np.asarray(Image.open(path).convert("RGBA")).copy()
    rgb, alpha = image[:, :, :3], image[:, :, 3]
    known = alpha > 8
    for _ in range(12):
        for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1), (-1, -1), (-1, 1), (1, -1), (1, 1)):
            source = np.roll(np.roll(known, dy, 0), dx, 1)
            target = (~known) & source
            source_rgb = np.roll(np.roll(rgb, dy, 0), dx, 1)
            rgb[target] = source_rgb[target]
            known[target] = True
    image[:, :, :3] = rgb
    Image.fromarray(image, "RGBA").save(path)
    print("dilated", path)
