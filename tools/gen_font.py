#!/usr/bin/env python3
"""
gen_font.py — rasterise PT Mono (SIL OFL) into packed bitmap fonts for the firmware.

Produces src/fonts_gen.c and src/fonts_gen.h. Each font is monospace (fixed
advance), `bpp` bits per pixel (2 = four grey levels for anti-aliasing). Every
glyph is cropped to its ink bounding box and stored row-major, MSB-first, with
no row padding: bit index of pixel (x, y) inside the box is (y * w + x) * bpp.
A per-glyph record holds the byte offset and the box position/size.

Glyphs are grouped into contiguous code-point ranges so lookup is a tiny table
walk. The character set covers ASCII, Ukrainian/Russian Cyrillic and a few
engineering symbols (°, µ, Ω, ±, Δ, arrows), and the Latin-1 letters of
French, Italian and Spanish (i18n/languages.csv).

Usage: python3 tools/gen_font.py [--preview out.png]
Requires Pillow. The TTF path can be overridden with FONT_TTC=/path/PTMono.ttc.
"""
import os
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
TTC = os.environ.get("FONT_TTC", "/System/Library/Fonts/Supplemental/PTMono.ttc")
BOLD, REGULAR = 0, 1  # face indices inside PTMono.ttc

# Code-point ranges (inclusive). Keep them sorted.
FULL_RANGES = [
    (0x20, 0x7E),      # ASCII
    (0xA1, 0xA1),      # ¡
    (0xAB, 0xAB),      # «
    (0xB0, 0xB1),      # ° ±
    (0xB5, 0xB5),      # µ
    (0xB7, 0xB7),      # ·
    (0xBB, 0xBB),      # »
    (0xBF, 0xBF),      # ¿
    (0xC0, 0xFF),      # Latin-1 letters: French, Italian, Spanish (× ÷ come along)
    (0x152, 0x153),    # Œ œ
    (0x394, 0x394),    # Δ
    (0x3A9, 0x3A9),    # Ω
    (0x401, 0x401),    # Ё
    (0x404, 0x407),    # Є Ѕ І Ї
    (0x410, 0x44F),    # А..я
    (0x451, 0x451),    # ё
    (0x454, 0x457),    # є ѕ і ї
    (0x490, 0x491),    # Ґ ґ
    (0x2190, 0x2193),  # ← ↑ → ↓
    (0x25B2, 0x25B2),  # ▲
    (0x25BA, 0x25BA),  # ►
    (0x25BC, 0x25BC),  # ▼
    (0x25C4, 0x25C4),  # ◄
]
DIGIT_CHARS = "0123456789.-+: "
DIGIT_RANGES = sorted((ord(c), ord(c)) for c in set(DIGIT_CHARS))


def merge_ranges(ranges):
    out = []
    for lo, hi in sorted(ranges):
        if out and lo <= out[-1][1] + 1:
            out[-1] = (out[-1][0], max(hi, out[-1][1]))
        else:
            out.append((lo, hi))
    return out


DIGIT_RANGES = merge_ranges(DIGIT_RANGES)

# name, face, pixel size, bpp, ranges, y-trim (pixels cut from top/bottom of the em box)
FONTS = [
    ("font_s", BOLD, 11, 2, FULL_RANGES),
    ("font_m", REGULAR, 15, 2, FULL_RANGES),
    ("font_mb", BOLD, 15, 2, FULL_RANGES),
    ("font_l", BOLD, 22, 2, FULL_RANGES),
    ("font_xl", BOLD, 40, 2, DIGIT_RANGES),
]


def cell_metrics(font):
    ascent, descent = font.getmetrics()
    width = font.getlength("0")
    return int(round(width)), ascent + descent, ascent


def render_glyph(font, cp, w, h, ascent, bpp):
    img = Image.new("L", (w, h), 0)
    d = ImageDraw.Draw(img)
    d.text((0, ascent), chr(cp), font=font, fill=255, anchor="ls")
    px = img.load()
    levels = (1 << bpp) - 1
    bits = []
    for y in range(h):
        for x in range(w):
            v = px[x, y]
            q = (v * levels + 127) // 255
            bits.append(q)
    return bits


def pack(bits, bpp):
    out = bytearray()
    acc, n = 0, 0
    for q in bits:
        acc = (acc << bpp) | q
        n += bpp
        while n >= 8:
            out.append((acc >> (n - 8)) & 0xFF)
            n -= 8
    if n:
        out.append((acc << (8 - n)) & 0xFF)
    return bytes(out)


def trim_rows(all_glyphs, w, h, bpp):
    """Find empty rows shared by every glyph at top/bottom and cut them."""
    top, bottom = 0, 0
    def row_empty(bits, y):
        return all(bits[y * w + x] == 0 for x in range(w))
    while top < h and all(row_empty(b, top) for b in all_glyphs):
        top += 1
    while h - bottom - 1 > top and all(row_empty(b, h - bottom - 1) for b in all_glyphs):
        bottom += 1
    return top, bottom


def build_font(name, face, size, bpp, ranges):
    font = ImageFont.truetype(TTC, size, index=face)
    w, h, ascent = cell_metrics(font)
    cps = [cp for lo, hi in ranges for cp in range(lo, hi + 1)]
    glyphs = [render_glyph(font, cp, w, h, ascent, bpp) for cp in cps]
    top, bottom = trim_rows(glyphs, w, h, bpp)
    nh = h - top - bottom
    trimmed = [g[top * w:(h - bottom) * w] for g in glyphs]
    packed = [pack(g, bpp) for g in trimmed]
    bpg = len(packed[0])
    return {
        "name": name, "w": w, "h": nh, "bpp": bpp, "bpg": bpg,
        "ranges": ranges, "glyphs": packed, "unpacked": trimmed, "cps": cps, "face": face, "size": size,
        "baseline": ascent - top,
    }


def crop_glyph(bits, w, h, bpp):
    """Return (x0, y0, bw, bh, packed bytes) for the ink bounding box."""
    rows = [bits[y * w:(y + 1) * w] for y in range(h)]
    ys = [y for y in range(h) if any(rows[y])]
    if not ys:
        return 0, 0, 0, 0, b""
    xs = [x for x in range(w) if any(rows[y][x] for y in ys)]
    x0, x1, y0, y1 = xs[0], xs[-1], ys[0], ys[-1]
    box = [rows[y][x] for y in range(y0, y1 + 1) for x in range(x0, x1 + 1)]
    return x0, y0, x1 - x0 + 1, y1 - y0 + 1, pack(box, bpp)


def emit_c(fonts):
    c = [
        "// Generated by tools/gen_font.py from PT Mono (SIL Open Font License 1.1).",
        "// Do not edit by hand.",
        '#include "font.h"',
        "",
    ]
    h = [
        "#pragma once",
        "// Generated by tools/gen_font.py — see there for the packing format.",
        '#include "font.h"',
        "",
    ]
    for f in fonts:
        n = f["name"]
        records = []
        blob = bytearray()
        for bits in f["unpacked"]:
            x0, y0, bw, bh, packed = crop_glyph(bits, f["w"], f["h"], f["bpp"])
            records.append((len(blob), x0, y0, bw, bh))
            blob += packed
        assert len(blob) < 65536
        data = bytes(blob)
        f["stored"] = len(data) + 6 * len(records)
        c.append(f"static const uint8_t {n}_bits[] = {{")
        for i in range(0, len(data), 24):
            c.append("    " + ",".join(f"0x{b:02X}" for b in data[i:i + 24]) + ",")
        c.append("};")
        c.append(f"static const font_glyph_t {n}_glyphs[] = {{")
        for i in range(0, len(records), 4):
            c.append("    " + " ".join(f"{{{o}u,{x}u,{y}u,{w}u,{h}u}}," for o, x, y, w, h in records[i:i + 4]))
        c.append("};")
        c.append(f"static const font_range_t {n}_ranges[] = {{")
        idx = 0
        for lo, hi in f["ranges"]:
            c.append(f"    {{0x{lo:04X}u, 0x{hi:04X}u, {idx}u}},")
            idx += hi - lo + 1
        c.append("};")
        c.append(
            f"const font_t {n} = {{ {f['w']}u, {f['h']}u, {f['bpp']}u, "
            f"{f['baseline']}u, {n}_bits, {n}_glyphs, {n}_ranges, {len(f['ranges'])}u }};"
        )
        c.append("")
        h.append(f"extern const font_t {n};  // {f['w']}x{f['h']} px, {len(f['cps'])} glyphs, {f['stored']} bytes")
    (ROOT / "src" / "fonts_gen.c").write_text("\n".join(c) + "\n")
    (ROOT / "src" / "fonts_gen.h").write_text("\n".join(h) + "\n")


def preview(fonts, path):
    sample = "Мультиметр 12.345 mV Ω ±0.1% АБВ abc XYZ ↑↓ Ґґ Єє Її"
    rows = []
    for f in fonts:
        cps = [cp for cp in map(ord, sample) if cp in set(f["cps"])] or [ord(c) for c in "0123456789.-"]
        rows.append((f, cps))
    W = max(len(cps) * f["w"] for f, cps in rows) + 20
    H = sum(f["h"] + 12 for f, _ in rows) + 10
    img = Image.new("RGB", (W, H), (18, 20, 24))
    px = img.load()
    y = 8
    for f, cps in rows:
        x = 10
        for cp in cps:
            gi = f["cps"].index(cp)
            g = f["glyphs"][gi]
            for yy in range(f["h"]):
                for xx in range(f["w"]):
                    bit = (yy * f["w"] + xx) * f["bpp"]
                    q = (g[bit // 8] >> (8 - f["bpp"] - bit % 8)) & ((1 << f["bpp"]) - 1)
                    if q:
                        a = q / ((1 << f["bpp"]) - 1)
                        px[x + xx, y + yy] = (int(18 + (255 - 18) * a), int(20 + (200 - 20) * a), int(24 + (90 - 24) * a))
            x += f["w"]
        y += f["h"] + 12
    img = img.resize((W * 2, H * 2), Image.NEAREST)
    img.save(path)


def main():
    fonts = [build_font(*spec) for spec in FONTS]
    emit_c(fonts)
    total = 0
    for f in fonts:
        n = f["stored"]
        total += n
        print(f"{f['name']:8s} {f['w']:2d}x{f['h']:2d} bpp={f['bpp']} baseline={f['baseline']} glyphs={len(f['glyphs'])} bytes={n}")
    print("total", total)
    if "--preview" in sys.argv:
        preview(fonts, sys.argv[sys.argv.index("--preview") + 1])


if __name__ == "__main__":
    main()
