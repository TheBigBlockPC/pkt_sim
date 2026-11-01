#!/usr/bin/env python3
"""Rebuild the small, seamless default physical-scene PNG materials."""
from pathlib import Path
import math
import random
from PIL import Image

root = Path(__file__).resolve().parents[1] / 'assets' / 'textures'
root.mkdir(exist_ok=True)
for name in ('concrete', 'metal', 'wood'):
    image = Image.new('RGB', (128, 128))
    rng = random.Random(37)
    for y in range(128):
        for x in range(128):
            noise = rng.randrange(-5, 6)
            if name == 'concrete':
                c = 160 + noise
                color = (c, c + 2, c + 3)
            elif name == 'metal':
                c = 180 + noise + (y % 3 - 1) * 4
                color = (c - 5, c, c + 6)
            else:
                grain = math.sin(x * math.pi / 8 + .5 * math.sin(y * math.pi / 32))
                c = int(grain * 15) + noise
                color = (151 + c, 106 + c, 62 + c)
            image.putpixel((x, y), color)
    image.save(root / (name + '.png'))
