"""App icon (1024 px PNG): dark rounded tile, amber frame ticks and a scope trace."""
import math
import sys

from PIL import Image, ImageDraw

S = 1024
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(img)
pad = 92
d.rounded_rectangle((pad, pad, S - pad, S - pad), radius=190, fill=(13, 16, 21, 255), outline=(48, 58, 70, 255), width=10)
amber = (255, 176, 0, 255)
cyan = (47, 211, 230, 255)
g0, g1 = 230, S - 230
for i in range(1, 6):   # graticule
    x = g0 + (g1 - g0) * i // 6
    d.line((x, g0, x, g1), fill=(30, 37, 46, 255), width=4)
    d.line((g0, x, g1, x), fill=(30, 37, 46, 255), width=4)
tick = 70
for (x, y, dx, dy) in ((g0, g0, 1, 1), (g1, g0, -1, 1), (g0, g1, 1, -1), (g1, g1, -1, -1)):
    d.line((x, y, x + dx * tick, y), fill=amber, width=18)
    d.line((x, y, x, y + dy * tick), fill=amber, width=18)
pts = []
for i in range(0, 241):
    t = i / 240
    x = g0 + 30 + (g1 - g0 - 60) * t
    y = S / 2 - 150 * math.sin(t * 2 * math.pi * 1.5)
    pts.append((x, y))
d.line(pts, fill=amber, width=26, joint="curve")
sq = []
for i in range(0, 7):
    x0 = g0 + 30 + (g1 - g0 - 60) * i / 6
    y = S / 2 + (200 if i % 2 else 120)
    sq += [(x0, y), (x0 + (g1 - g0 - 60) / 6, y)]
d.line(sq, fill=cyan, width=14)
img.save(sys.argv[1])
