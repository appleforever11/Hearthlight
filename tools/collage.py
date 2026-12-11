#!/usr/bin/env python3
"""Combine the night, candle, day and original Home screens into one image.

    collage.py SCREENSHOT_DIR

Writes tint-comparison.png next to the screenshots: the same screen under the
three presets and with the filter held off.
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

TILES = [
    ("01-home-night.png", "Night 3400 K"),
    ("02-home-pinned-candle.png", "Candle 2300 K"),
    ("03-home-day.png", "Day 6500 K"),
    ("04-home-original-hold-y.png", "Filter held off"),
]


def main():
    folder = sys.argv[1] if len(sys.argv) > 1 else "screenshots"
    font = ImageFont.load_default(size=22)
    tiles = [Image.open(os.path.join(folder, name)).convert("RGB") for name, _ in TILES]
    width, height = tiles[0].size
    gap, caption = 16, 44
    sheet = Image.new("RGB", (2 * width + 3 * gap, 2 * (height + caption) + 3 * gap), (6, 8, 20))
    draw = ImageDraw.Draw(sheet)
    for i, (tile, (_, label)) in enumerate(zip(tiles, TILES)):
        x = gap + (i % 2) * (width + gap)
        y = gap + (i // 2) * (height + caption + gap)
        draw.text((x + 4, y), label, font=font, fill=(246, 243, 236))
        sheet.paste(tile, (x, y + caption))
    out = os.path.join(folder, "tint-comparison.png")
    sheet.resize((sheet.width // 2, sheet.height // 2), Image.LANCZOS).save(out, optimize=True)
    print(f"{out}: {sheet.width // 2}x{sheet.height // 2}")


if __name__ == "__main__":
    main()
