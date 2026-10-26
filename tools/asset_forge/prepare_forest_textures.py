"""Resize the selected Poly Haven forest PBR atlases before Blender export."""
import argparse
from pathlib import Path
import numpy as np
from PIL import Image

PREFIXES = ('grass_medium_01', 'fern_02', 'rock_moss_set_01', 'dead_tree',
            'dead_tree_tiled', 'pine_bark', 'pine_twig', 'fir_bark', 'fir_twig',
            'forest_ground_04', 'forest_leaves_04', 'pine_trunk_01', 'fir_trunk_01')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    for prefix in PREFIXES:
        for suffix in ('_diff', '_rough', '_alpha', '_nor_gl'):
            path = args.source / (prefix + suffix + '.png')
            if not path.exists():
                continue
            with Image.open(path) as original:
                # Pillow cannot resample 16-bit integer PNGs directly. Preserve
                # their normalized values instead of saturating with convert().
                if original.mode.startswith('I'):
                    pixels = np.asarray(original)
                    image = Image.fromarray((pixels / 257).clip(0, 255).astype('uint8'))
                else:
                    image = original.convert('RGB')
                image.thumbnail((2048, 2048), Image.Resampling.LANCZOS)
                image.save(args.output / path.name)


if __name__ == '__main__':
    main()
