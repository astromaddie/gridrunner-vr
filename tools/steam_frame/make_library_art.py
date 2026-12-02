#!/usr/bin/env python3
"""Makes the Steam library art in tools/steam_frame/art from resources/.

  python3 tools/steam_frame/make_library_art.py resources tools/steam_frame/art

Needs Pillow. The art is committed, so this only matters if you change it."""
from PIL import Image, ImageDraw, ImageFilter
import sys, os
res, out = sys.argv[1], sys.argv[2]
title = Image.open(os.path.join(res, "enhanced-title.png")).convert("RGBA")
title = title.crop(title.getbbox())
ship = Image.open(os.path.join(res, "app-icon.png")).convert("RGB")

def grid_bg(w, h):
    im = Image.new("RGB", (w, h), (6, 4, 20))
    d = ImageDraw.Draw(im)
    hz = int(h * 0.55)
    # receding floor grid
    for i in range(-30, 31):
        x = w / 2 + i * w / 18
        d.line([(w / 2 + i * w / 160, hz), (x, h)], fill=(40, 30, 150), width=max(1, w // 600))
    y, step = hz, h / 60
    while y < h:
        d.line([(0, y), (w, y)], fill=(40, 30, 150), width=max(1, w // 600))
        step *= 1.35
        y += step
    glow = im.filter(ImageFilter.GaussianBlur(w / 300))
    return Image.blend(im, glow, 0.5)

def put_title(im, width_frac, cy):
    w = int(im.width * width_frac)
    t = title.resize((w, int(title.height * w / title.width)), Image.LANCZOS)
    im.paste(t, ((im.width - t.width) // 2, int(cy - t.height / 2)), t)
    return im

put_title(grid_bg(920, 430), 0.92, 200).save(os.path.join(out, "header.jpg"), quality=92)
cap = grid_bg(600, 900)
s = ship.resize((420, 420), Image.LANCZOS)
mask = Image.new("L", s.size, 0); ImageDraw.Draw(mask).ellipse((60, 40, 359, 379), fill=255)
mask = mask.filter(ImageFilter.GaussianBlur(40))
cap.paste(s, (90, 400), mask)
put_title(cap, 0.94, 250).save(os.path.join(out, "capsule.jpg"), quality=92)
grid_bg(1920, 620).save(os.path.join(out, "hero.jpg"), quality=90)
lw = 1280
title.resize((lw, int(title.height * lw / title.width)), Image.LANCZOS).save(os.path.join(out, "logo.png"), optimize=True)
ship.resize((256, 256), Image.LANCZOS).save(os.path.join(out, "icon.png"), optimize=True)
