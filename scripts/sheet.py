# Puts captures side by side, two to a row: sheet.py OUT WIDTH IN...
import sys
from PIL import Image
out, w = sys.argv[1], int(sys.argv[2])
ims = [Image.open(p).convert("RGB") for p in sys.argv[3:]]
ims = [i.resize((w, int(i.height * w / i.width)), Image.LANCZOS) for i in ims]
rows = [ims[i:i + 2] for i in range(0, len(ims), 2)]
sheet = Image.new("RGB", (w * 2 + 10, sum(max(i.height for i in r) + 10 for r in rows)), (60, 60, 60))
y = 0
for r in rows:
    for c, i in enumerate(r): sheet.paste(i, (c * (w + 10), y))
    y += max(i.height for i in r) + 10
sheet.save(out)
