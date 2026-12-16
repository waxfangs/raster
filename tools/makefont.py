# Makes font.h: a small monospace atlas (DejaVu Sans Mono, free license) for the on-screen text.
import sys
from PIL import Image, ImageDraw, ImageFont
f = ImageFont.truetype(sys.argv[1], 22)
cw, ch = 14, 30   # a cell is taller than the text, so tails (g, j, _) stay inside their own cell
cols, rows = 16, 6
img = Image.new("L", (cols * cw, rows * ch), 0)
d = ImageDraw.Draw(img)
for i in range(95):
    c = chr(32 + i)
    x, y = (i % cols) * cw, (i // cols) * ch
    cell = Image.new("L", (cw, ch), 0)
    ImageDraw.Draw(cell).text((1, 2), c, font=f, fill=255)
    if any(cell.crop((0, e, cw, e + 1)).getextrema()[1] for e in (0, ch - 1)):
        sys.exit("%r touches the edge of its cell" % c)
    img.paste(cell, (x, y))
w, h = img.size
data = img.tobytes()
out = ["/* made by tools/makefont.py from DejaVu Sans Mono (licenses/DejaVu.txt) */",
       "#define FONT_CW %d\n#define FONT_CH %d\n#define FONT_COLS %d\n#define FONT_W %d\n#define FONT_H %d" % (cw, ch, cols, w, h),
       "static const unsigned char FONT_PIX[%d] = {" % len(data)]
for i in range(0, len(data), 32):
    out.append(",".join(str(b) for b in data[i:i+32]) + ",")
out.append("};")
open("font.h", "w").write("\n".join(out) + "\n")
img.save("/tmp/font.png")
