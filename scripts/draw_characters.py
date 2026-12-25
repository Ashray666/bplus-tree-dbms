"""Draws a few characters from every leaf page, as distance fields, into site/assets/characters.webp for the disk.

Needs: pip install pillow numpy scipy fonttools unicodedata2==18.0.0, Node.js, and a folder of Noto fonts, such as
https://github.com/notofonts/notofonts.github.io. Run it as: python3 scripts/draw_characters.py path/to/fonts
"""
import functools
import json
import pathlib
import subprocess
import sys

import numpy as np
import unicodedata2 as unicode
from fontTools.ttLib import TTFont
from PIL import Image, ImageDraw, ImageFont
from scipy.ndimage import distance_transform_edt as distance

SITE = pathlib.Path(__file__).resolve().parent.parent / "site"
PER_LEAF, CELL, DRAWN, COLUMNS = 5, 64, 512, 48  # the same as in world.js

ask_engine = f"""import fs from 'fs'; import {{ startEngine }} from '{(SITE / "engine.js").as_uri()}';
const db = await startEngine(fs.readFileSync('{SITE}/engine.wasm'), fs.readFileSync('{SITE}/characters.txt', 'utf8'));
console.log(JSON.stringify(db.layout().children.flatMap((b) => b.children).map((l) => l.first)))"""
leaves = json.loads(subprocess.run(["node", "--input-type=module", "-e", ask_engine], capture_output=True, text=True, check=True).stdout)

# Plain sans-serif first, then symbols, then everything else
files = sorted(pathlib.Path(sys.argv[1]).glob("**/hinted/ttf/*-Regular.ttf"), key=lambda f: ("NotoSans-" not in f.name, "Symbols" not in f.name and "Math" not in f.name, "Serif" in f.name, str(f)))
fonts = [(str(f), set(TTFont(f, lazy=True).getBestCmap() or {})) for f in files]

open_font = functools.lru_cache(maxsize=None)(ImageFont.truetype)


def draw(code):
    for file, has in fonts:
        if code not in has:
            continue
        image = Image.new("L", (DRAWN, DRAWN))
        pen = ImageDraw.Draw(image)
        left, top, right, bottom = pen.textbbox((0, 0), chr(code), font=open_font(file, 368))
        if right - left < 12 or bottom - top < 12:
            return None
        font = ImageFont.truetype(file, max(20, int(368 * min(1.25, 400 / max(right - left, bottom - top)))))
        left, top, right, bottom = pen.textbbox((0, 0), chr(code), font=font)
        pen.text(((DRAWN - right + left) / 2 - left, (DRAWN - bottom + top) / 2 - top), chr(code), font=font, fill=255)
        inside, scale = np.asarray(image) > 127, DRAWN // CELL
        field = (distance(inside) - distance(~inside)) / scale
        return np.clip(128 + field.reshape(CELL, scale, CELL, scale).mean((1, 3)) * 32, 0, 255).astype(np.uint8)
    return None


sheet = np.zeros((-(-len(leaves) * PER_LEAF // COLUMNS) * CELL, COLUMNS * CELL), np.uint8)
for i, first in enumerate(leaves):
    end = leaves[i + 1] if i + 1 < len(leaves) else first + 1
    codes = [c for c in range(first, min(end, first + 4000)) if unicode.name(chr(c), "") and unicode.category(chr(c))[0] in "LNPS" and unicode.category(chr(c)) not in ("Lm", "Sk")]
    step, found = max(1, len(codes) // PER_LEAF), []
    for j in range(PER_LEAF):
        found.append(next((d for d in map(draw, codes[j * step : (j + 1) * step]) if d is not None), None))
    found = [d for d in found if d is not None]
    for j, cell in enumerate(found):
        y, x = divmod(i * PER_LEAF + j, COLUMNS)
        sheet[y * CELL : (y + 1) * CELL, x * CELL : (x + 1) * CELL] = cell
Image.fromarray(sheet).save(SITE / "assets" / "characters.webp", quality=78, method=6)
print(f"{len(leaves)} leaves, {sheet.shape[1]} by {sheet.shape[0]}")
