"""Writes examples/player/font.h: printable ASCII in Aileron (CC0, the font Pillow ships as its default).

    python tools/gen_font.py        needs Pillow 10.1 or later
"""
import os
from PIL import Image, ImageDraw, ImageFont

W, H, COLS, ROWS = 28, 32, 16, 6
font = ImageFont.load_default(size=24)
sheet = Image.new("L", (W * COLS, H * ROWS))
draw = ImageDraw.Draw(sheet)
advance = []
for i in range(95):
    x, y = i % COLS * W, i // COLS * H
    advance.append(round(font.getlength(chr(32 + i))))
    draw.text((x + 1, y), chr(32 + i), 255, font)
draw.rectangle((15 * W, 5 * H, 16 * W - 1, 6 * H - 1), 255)     # cell 95: solid, for filled boxes
assert max(advance) < W

px = [p >> 4 for p in sheet.tobytes()]
words = ["0x%08x" % int("".join("%x" % p for p in px[i:i + 8]), 16) for i in range(0, len(px), 8)]
out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "examples", "player", "font.h")
with open(out, "w", newline="\n") as f:
    f.write("/* Made by tools/gen_font.py. Aileron (CC0), ASCII 32 to 126, 4 bits per pixel. */\n"
            "enum { FONT_W = %d, FONT_H = %d, FONT_COLS = %d, FONT_ROWS = %d };\n" % (W, H, COLS, ROWS))
    f.write("static const unsigned char font_advance[95] = {\n%s };\n" % ", ".join(map(str, advance)))
    f.write("static const unsigned int font_pixels[] = {\n")
    for i in range(0, len(words), 10):
        f.write(",".join(words[i:i + 10]) + ",\n")
    f.write("};\n")
