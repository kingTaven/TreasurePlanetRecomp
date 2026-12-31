# draw.py NAME.png [OUT_FOLDER] : draws our own blue-and-white checker with a star, 4 times the size of the named texture
import os, re, sys, math
from PIL import Image, ImageDraw

name = sys.argv[1]
out = sys.argv[2] if len(sys.argv) > 2 else '.'
size = re.search(r'-(\d+)x(\d+)-P\d', name)          # the texture's size is part of its name: ...-64x64-P0-15.png
w, h = (int(size.group(1)) * 4, int(size.group(2)) * 4)
picture = Image.new('RGBA', (w, h), (30, 90, 220, 255))
draw = ImageDraw.Draw(picture)
for x in range(4):
    for y in range(4):
        if (x + y) % 2:
            draw.rectangle((x * w / 4, y * h / 4, (x + 1) * w / 4 - 1, (y + 1) * h / 4 - 1), fill=(255, 255, 255, 255))
star = []
for i in range(10):
    r = 0.42 if i % 2 == 0 else 0.18
    a = math.radians(i * 36 - 90)
    star.append((w / 2 + r * w * math.cos(a), h / 2 + r * h * math.sin(a)))
draw.polygon(star, fill=(255, 60, 160, 255))
picture.save(os.path.join(out, name))
print('drew', name, picture.size)
