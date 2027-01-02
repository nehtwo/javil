#!/usr/bin/env python3
"""Writes src/core/pixel_font.inc: Departure Mono's printable ASCII and the em dash, pixel for pixel at its own 11 px.

Usage: python scripts/make-pixel-font.py   (needs Pillow)
"""
from PIL import Image, ImageDraw, ImageFont

W, H = 7, 14
font = ImageFont.truetype("res/fonts/DepartureMono-Regular.otf", 11)
out = ["// Made by scripts/make-pixel-font.py from res/fonts/DepartureMono-Regular.otf (SIL Open Font License 1.1).",
       "// One row of 7 pixels to a byte, the leftmost in bit 6; 14 rows a character: 32 to 126, then the em dash."]
for code in [*range(32, 127), 0x2014]:
    im = Image.new("L", (W, H))
    ImageDraw.Draw(im).text((0, 11), chr(code), font=font, fill=255, anchor="ls")
    rows = [sum(1 << (W - 1 - x) for x in range(W) if im.getpixel((x, y)) > 127) for y in range(H)]
    out.append("{" + ", ".join(f"0x{r:02x}" for r in rows) + "},")
open("src/core/pixel_font.inc", "w", encoding="utf-8", newline="\n").write("\n".join(out) + "\n")
