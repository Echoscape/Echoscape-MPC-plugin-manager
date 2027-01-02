#!/usr/bin/env python3
"""Draws assets/screen_page.png, the SCREEN page's background (1280 x 628, the MPC's plugin page).

The page carries what the opt-in screen code (src/screen/, from FM1EXXL) looks for on the MPC's display:
  * 2 x 2 marker pixels at the top-left (FM1EXXL's machine A page colours, MARK_ZOOM[0]) and bottom-right (MARK_BR),
    so it knows this page is showing and where;
  * the screen's hole, filled with the key colour (src/screen/frame_hook.h FH_KEY_*): the firmware's screen is painted
    only into those pixels, so anything MPC draws over the page (the Q-Link panel) stays on top.
The hole's place must match "zoom" in Content/screens.txt. Needs Pillow:  python make_screen_art.py
"""
import os
from PIL import Image, ImageDraw

W, H = 1280, 628
BG = (0x1E, 0x1D, 0x1E)            # the skin's background colour (ff1e1d1e)
ACCENT = (0x9B, 0x63, 0xFF)        # the violet kit's focus colour
MUTED = (0x9A, 0x9A, 0x9E)
KEY = (6, 14, 4)                   # frame_hook.h FH_KEY_R/G/B
MARK_TL = [(91, 61, 7), (7, 61, 91), (61, 91, 7), (91, 7, 61)]     # screens_ovl.c MARK_ZOOM[0]
MARK_BR = [(91, 23, 7), (7, 23, 91), (61, 7, 61), (7, 61, 61)]     # screens_ovl.c MARK_BR
SCREEN = (43, 30, 560, 560)        # x, y, w, h: Content/screens.txt "zoom"


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    im = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(im)
    x, y, w, h = SCREEN
    d.rectangle([x - 4, y - 4, x + w + 3, y + h + 3], outline=ACCENT, width=2)
    d.rectangle([x, y, x + w - 1, y + h - 1], fill=KEY)
    d.text((x, y + h + 10), "Screen off? Put an empty file named screen-on.txt in the plugin's Content folder (README).",
           fill=MUTED)
    px = im.load()
    for k in range(4):
        px[k & 1, k >> 1] = MARK_TL[k]
        px[W - 2 + (k & 1), H - 2 + (k >> 1)] = MARK_BR[k]
    os.makedirs(os.path.join(here, "assets"), exist_ok=True)
    out = os.path.join(here, "assets", "screen_page.png")
    im.save(out)
    print("wrote", out)


if __name__ == "__main__":
    main()
