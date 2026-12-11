#!/usr/bin/env python3
"""Generate Hearthlight's branding: the homebrew menu icon and the logo assets.

    make_icon.py --out assets [--font-dir DIR]

Writes:
  icon.jpg    256x256 JPEG, the icon the homebrew menu shows (NRO icons must be
              square baseline JPEGs)
  icon.png    1024x1024 PNG of the same artwork with transparent corners
  logo.png    1024x1024 logo tile on a transparent background
  banner.png  2560x1280 wordmark banner for the repository and posts

The flame is drawn as two Bezier outlines, so the artwork stays sharp at any
size without shipping a vector file.
"""
import argparse
import math
import os

from PIL import Image, ImageDraw, ImageFilter, ImageFont

# The app's palette (src/gfx/theme.h).
AMBER_TOP = (255, 180, 84)
AMBER_BOTTOM = (255, 122, 69)
EMBER = (42, 22, 2)
CREAM = (255, 243, 220)
NIGHT_TOP = (10, 14, 32)
NIGHT_BOTTOM = (27, 20, 64)
TEXT = (246, 243, 236)
TEXT_DIM = (179, 175, 200)


def bezier(points, steps=48):
    """Samples a chain of cubic Beziers: [p0, c1, c2, p1, c3, c4, p2, ...].

    The outlines below are stored as their control points and are flattened
    with this, so a curve can be reshaped by moving a few numbers.
    """
    out = [points[0]]
    for i in range(1, len(points) - 2, 3):
        p0, c1, c2, p1 = points[i - 1], points[i], points[i + 1], points[i + 2]
        for k in range(1, steps + 1):
            t = k / steps
            u = 1.0 - t
            out.append((
                u * u * u * p0[0] + 3 * u * u * t * c1[0] + 3 * u * t * t * c2[0] + t * t * t * p1[0],
                u * u * u * p0[1] + 3 * u * u * t * c1[1] + 3 * u * t * t * c2[1] + t * t * t * p1[1],
            ))
    return out


# Unit-space outlines: an outer flame with a curled tip, and the hot core.
OUTER = [
    (0.50, 0.905),
    (0.20, 0.86), (0.235, 0.50), (0.425, 0.315),
    (0.47, 0.255), (0.44, 0.165), (0.565, 0.075),
    (0.575, 0.215), (0.805, 0.36), (0.805, 0.575),
    (0.805, 0.795), (0.685, 0.905), (0.50, 0.905),
]
CORE = [
    (0.535, 0.83),
    (0.40, 0.79), (0.41, 0.60), (0.52, 0.47),
    (0.56, 0.42), (0.60, 0.39), (0.64, 0.345),
    (0.65, 0.47), (0.70, 0.57), (0.665, 0.68),
    (0.64, 0.80), (0.59, 0.83), (0.535, 0.83),
]


def scale(points, box):
    x, y, size, lift = box
    return [(x + px * size, y + (py - lift) * size) for px, py in points]


def gradient_rounded_tile(size, radius_ratio, top, bottom, scale_by=1):
    """A vertical gradient in a rounded square, on a transparent canvas."""
    n = size * scale_by
    tile = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    grad = Image.new("RGB", (1, n))
    for row in range(n):
        t = row / max(n - 1, 1)
        grad.putpixel((0, row), tuple(round(top[i] + (bottom[i] - top[i]) * t) for i in range(3)))
    grad = grad.resize((n, n))
    mask = Image.new("L", (n, n), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, n - 1, n - 1), radius=int(n * radius_ratio), fill=255)
    tile.paste(grad, (0, 0), mask)
    # A soft glow at the top left, as if lit from the flame.
    glow = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    ImageDraw.Draw(glow).ellipse((-n * 0.25, -n * 0.45, n * 0.75, n * 0.35), fill=(255, 236, 200, 70))
    glow = glow.filter(ImageFilter.GaussianBlur(n * 0.08))
    glow.putalpha(Image.composite(glow.getchannel("A"), Image.new("L", (n, n), 0), mask))
    return Image.alpha_composite(tile, glow), mask


def draw_flame(canvas, box, outer, core=None, core_box=None, scale_by=1):
    draw = ImageDraw.Draw(canvas)
    draw.polygon(scale(bezier(OUTER), (box[0] * scale_by, box[1] * scale_by, box[2] * scale_by, box[3])), fill=outer + (255,))
    if core is not None:
        cb = core_box or (box[0] + 0.02 * box[2], box[1] + 0.10 * box[2], box[2] * 0.55, box[3])
        draw.polygon(scale(bezier(CORE), (cb[0] * scale_by, cb[1] * scale_by, cb[2] * scale_by, cb[3])), fill=core + (255,))


def icon(size, on_night=True):
    """The app icon: the tile, optionally on the app's night background."""
    scale_by = 4
    n = size * scale_by
    if on_night:
        image = Image.new("RGBA", (n, n))
        grad = Image.new("RGB", (1, n))
        for row in range(n):
            t = row / max(n - 1, 1)
            grad.putpixel((0, row), tuple(round(NIGHT_TOP[i] + (NIGHT_BOTTOM[i] - NIGHT_TOP[i]) * t) for i in range(3)))
        image.paste(grad.resize((n, n)), (0, 0))
        inset = 0.04
    else:
        image = Image.new("RGBA", (n, n), (0, 0, 0, 0))
        inset = 0.0
    side = 1.0 - 2 * inset
    tile, _ = gradient_rounded_tile(int(n * side), 0.235, AMBER_TOP, AMBER_BOTTOM)
    off = int(n * inset)
    image.alpha_composite(tile, (off, off))
    # The flame fills most of the tile, lifted so its tip sits near the top.
    unit = lambda box: tuple(v * n for v in box)
    flame = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    draw_flame(flame, unit((0.075, 0.06, 0.85, 0.0)), EMBER, CREAM, unit((0.095, 0.17, 0.50, 0.0)))
    shadow = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    draw_flame(shadow, unit((0.09, 0.075, 0.85, 0.0)), (0, 0, 0), None, None)
    shadow = shadow.filter(ImageFilter.GaussianBlur(n * 0.012))
    shadow.putalpha(shadow.getchannel("A").point(lambda a: a * 0.35))
    image.alpha_composite(shadow)
    image.alpha_composite(flame)
    return image.resize((size, size), Image.LANCZOS)


def banner(size, font_dir):
    """The wordmark on the night background: tile, name, tagline."""
    w, h = size
    scale_by = 2
    W, H = w * scale_by, h * scale_by
    image = Image.new("RGBA", (W, H))
    grad = Image.new("RGB", (1, H))
    for row in range(H):
        t = row / max(H - 1, 1)
        grad.putpixel((0, row), tuple(round(NIGHT_TOP[i] + (NIGHT_BOTTOM[i] - NIGHT_TOP[i]) * t) for i in range(3)))
    image.paste(grad.resize((W, H)), (0, 0))

    def glow(cx, cy, radius, color):
        layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
        ImageDraw.Draw(layer).ellipse((cx - radius, cy - radius, cx + radius, cy + radius), fill=color)
        layer = layer.filter(ImageFilter.GaussianBlur(radius * 0.5))
        return Image.alpha_composite(image, layer)

    image = glow(W * 0.86, H * 0.1, W * 0.42, (255, 122, 69, 60))
    image = glow(W * 0.10, H * 0.95, W * 0.40, (110, 168, 255, 44))
    image = glow(W * 0.32, H * 0.05, W * 0.25, (138, 92, 246, 40))

    # The canvas is already supersampled, so everything below works in its pixels.
    tile, mask = gradient_rounded_tile(int(H * 0.44), 0.24, AMBER_TOP, AMBER_BOTTOM)
    tx, ty = int(W * 0.075), int(H * 0.28)
    flame = Image.new("RGBA", tile.size, (0, 0, 0, 0))
    s = tile.size[0]
    draw_flame(flame, (0.075 * s, 0.06 * s, 0.85 * s, 0.0), EMBER, CREAM, (0.095 * s, 0.17 * s, 0.50 * s, 0.0))
    tile = Image.alpha_composite(tile, flame)
    image.alpha_composite(tile, (tx, ty))

    draw = ImageDraw.Draw(image)
    name_font = ImageFont.truetype(os.path.join(font_dir, "Inter-SemiBold.ttf"), int(H * 0.17))
    tag_font = ImageFont.truetype(os.path.join(font_dir, "Inter-Regular.ttf"), int(H * 0.062))
    x = tx + tile.size[0] + int(W * 0.045)
    draw.text((x, H * 0.38), "Hearthlight", font=name_font, fill=TEXT, anchor="lm")
    draw.text((x + int(H * 0.012), H * 0.565), "Warm light for late nights.", font=tag_font, fill=TEXT_DIM, anchor="lm")

    # Three preset swatches along the bottom: daylight, evening, candlelight.
    swatches = [((255, 255, 255), "6500 K"), ((233, 178, 126), "3400 K"), ((217, 138, 76), "2300 K")]
    sw = int(H * 0.11)
    cy = int(H * 0.86)
    small = ImageFont.truetype(os.path.join(font_dir, "Inter-Regular.ttf"), int(H * 0.058))
    # Each plate is followed by its label, then a gap.
    steps = [math.ceil(sw * 1.35 + small.getlength(label) + W * 0.03) for _, label in swatches]
    plates = Image.new("RGBA", (W, H), (0, 0, 0, 0))  # Translucent, so they need their own layer
    plate_draw = ImageDraw.Draw(plates)
    sx = tx + int(W * 0.01)
    for step in steps:
        plate_draw.rounded_rectangle((sx, cy - sw // 2, sx + sw, cy + sw // 2), radius=sw // 4, fill=(255, 255, 255, 30))
        sx += step
    image = Image.alpha_composite(image, plates)
    draw = ImageDraw.Draw(image)
    sx = tx + int(W * 0.01)
    for (rgb, label), step in zip(swatches, steps):
        draw.ellipse((sx + sw * 0.2, cy - sw * 0.3, sx + sw * 0.8, cy + sw * 0.3), fill=rgb + (255,))
        draw.text((sx + sw * 1.25, cy), label, font=small, fill=TEXT_DIM, anchor="lm")
        sx += step
    return image.resize((w, h), Image.LANCZOS)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", default="assets")
    parser.add_argument("--font-dir", required=True)
    args = parser.parse_args()
    os.makedirs(args.out, exist_ok=True)

    # The homebrew menu shows JPEGs unmasked, so the tile sits on the night color.
    icon(256, on_night=True).convert("RGB").save(os.path.join(args.out, "icon.jpg"), "JPEG", quality=93, subsampling=0, optimize=True)
    icon(1024, on_night=False).save(os.path.join(args.out, "icon.png"))
    banner((2560, 1280), args.font_dir).convert("RGB").save(os.path.join(args.out, "banner.png"), optimize=True)
    for name in ("icon.jpg", "icon.png", "banner.png"):
        path = os.path.join(args.out, name)
        with Image.open(path) as check:
            print(f"{path}: {check.size} {check.mode} {os.path.getsize(path)} bytes")


if __name__ == "__main__":
    main()
