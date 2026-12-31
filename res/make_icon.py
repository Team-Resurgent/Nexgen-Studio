"""Draws Nexgen Studio's icon: an N whose slope is a tune stepping down a piano roll.

Usage: python make_icon.py     writes nexgen-studio.ico and nexgen-studio.png beside this file (needs Pillow).
"""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter

S = 1024


def gradient(size, stops):
    """A diagonal run of colours, top left to bottom right."""
    n = 256
    small = Image.new("RGB", (n, n))
    px = small.load()
    for y in range(n):
        for x in range(n):
            t = (x + y) / (2 * n - 2) * (len(stops) - 1)
            i = min(int(t), len(stops) - 2)
            px[x, y] = tuple(round(a + (b - a) * (t - i)) for a, b in zip(stops[i], stops[i + 1]))
    return small.resize((size, size), Image.BICUBIC)


def rounded(box, radius):
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle(box, radius, fill=255)
    return mask


def draw(small):
    plate = rounded((32, 32, S - 32, S - 32), 224)
    back = gradient(S, [(46, 52, 78), (27, 30, 45), (18, 19, 30)])
    if not small:
        lines = ImageDraw.Draw(back)
        for y in range(152, S, 120):                    # the roll's rows
            lines.rectangle((0, y, S, y + 5), fill=(47, 52, 72))

    n = Image.new("L", (S, S), 0)
    d = ImageDraw.Draw(n)
    wide = 168 if small else 138
    left, right, top, bottom = 188, S - 188, 208, S - 208
    d.rounded_rectangle((left, top, left + wide, bottom), wide // 2, fill=255)
    d.rounded_rectangle((right - wide, top, right, bottom), wide // 2, fill=255)
    if small:
        # Too few pixels for separate notes: one stroke.
        d.polygon([(left + 30, top), (left + wide + 40, top), (right - 30, bottom), (right - wide - 40, bottom)], fill=255)
    else:
        # Five notes, each a step down and along, overlapping so that they read as the N's slope.
        notes, height, length = 5, 128, 182
        first, last = left, right - length
        for i in range(notes):
            x = first + (last - first) * i / (notes - 1)
            y = top + (bottom - height - top) * i / (notes - 1)
            d.rounded_rectangle((x, y, x + length, y + height), 52, fill=255)

    colours = gradient(S, [(255, 196, 92), (255, 122, 100), (226, 86, 180), (133, 108, 255)])
    glow = n.filter(ImageFilter.GaussianBlur(34)).point(lambda v: v * 2 // 5)
    back.paste(colours, (0, 0), glow)
    back.paste(colours, (0, 0), n)

    icon = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    icon.paste(back, (0, 0), plate)
    return icon


def main():
    here = Path(__file__).parent
    big, little = draw(False), draw(True)
    sizes = [256, 128, 64, 48, 32, 24, 16]
    images = [(little if s <= 32 else big).resize((s, s), Image.LANCZOS) for s in sizes]
    images[0].save(here / "nexgen-studio.ico", sizes=[(s, s) for s in sizes], append_images=images[1:])
    big.resize((512, 512), Image.LANCZOS).save(here / "nexgen-studio.png")


if __name__ == "__main__":
    main()
