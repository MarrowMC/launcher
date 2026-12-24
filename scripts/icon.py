# Cuts a square icon out of a capture: icon.py IN OUT FOCUS_X FOCUS_Y ZOOM, the focus in percent.
import sys
from PIL import Image
src, out, fx, fy, zoom = sys.argv[1], sys.argv[2], *map(float, sys.argv[3:6])
im = Image.open(src).convert("RGB")
top = int(im.height * 0.075)  # Marrow's captures carry a frame counter along the top.
side = (im.height - top) / zoom
x = min(max(im.width * fx / 100 - side / 2, 0), im.width - side)
y = min(max(top + (im.height - top) * fy / 100 - side / 2, top), im.height - side)
im.resize((128, 128), Image.LANCZOS, (x, y, x + side, y + side)).save(out, optimize=True)
