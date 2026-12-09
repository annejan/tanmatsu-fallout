# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
#
# Usage: python3 tools/mkicon.py
# Draws the three app icons: an amber terminal screen on a dusty metal
# case, with "1" or "2" (the games) or a gear (the engine). Original art.
import os
from PIL import Image, ImageDraw, ImageFont

S = 512
ROOT = os.path.join(os.path.dirname(__file__), "..")


def font(size):
    for name in ("DejaVuSansMono-Bold.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            pass
    return ImageFont.load_default()


def draw(mark):
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    # the case: dusty olive metal with four rivets
    d.rounded_rectangle((8, 8, S - 8, S - 8), radius=96, fill=(92, 88, 62, 255))
    d.rounded_rectangle((8, 8, S - 8, S - 8), radius=96, outline=(40, 38, 26, 255), width=14)
    for x, y in ((60, 60), (S - 60, 60), (60, S - 60), (S - 60, S - 60)):
        d.ellipse((x - 14, y - 14, x + 14, y + 14), fill=(60, 57, 40, 255))
    # the screen: dark glass with amber scan lines
    d.rounded_rectangle((92, 92, S - 92, S - 92), radius=48, fill=(24, 18, 6, 255))
    for y in range(104, S - 104, 12):
        d.line((104, y, S - 104, y), fill=(44, 32, 8, 255), width=3)
    amber = (255, 176, 32, 255)
    if mark == "gear":
        c, r = S // 2, 96
        d.ellipse((c - r, c - r, c + r, c + r), outline=amber, width=34)
        for i in range(8):
            import math
            a = i * math.pi / 4
            x, y = c + math.cos(a) * (r + 20), c + math.sin(a) * (r + 20)
            d.ellipse((x - 22, y - 22, x + 22, y + 22), fill=amber)
        d.ellipse((c - 40, c - 40, c + 40, c + 40), fill=(24, 18, 6, 255))
    else:
        f = font(300)
        box = d.textbbox((0, 0), mark, font=f)
        w, h = box[2] - box[0], box[3] - box[1]
        d.text(((S - w) / 2 - box[0], (S - h) / 2 - box[1]), mark, font=f, fill=amber)
    return img


for folder, mark in (("metadata", "gear"), ("apps/com.annejan.fallout", "1"), ("apps/com.annejan.fallout2", "2")):
    img = draw(mark)
    for size in (16, 32, 64):
        img.resize((size, size), Image.LANCZOS).save(os.path.join(ROOT, folder, f"icon{size}.png"))
    print(folder)
