# Makes font.h: a small monospace atlas (DejaVu Sans Mono, free license) for the on-screen text.
import sys
from PIL import Image, ImageDraw, ImageFont
f = ImageFont.truetype(sys.argv[1], 22)
cw, ch = 14, 26
cols, rows = 16, 6
img = Image.new("L", (cols * cw, rows * ch), 0)
d = ImageDraw.Draw(img)
for i in range(95):
    c = chr(32 + i)
    x, y = (i % cols) * cw, (i // cols) * ch
    d.text((x + 1, y + 1), c, font=f, fill=255)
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
