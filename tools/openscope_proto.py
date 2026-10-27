"""Parsers for the OpenScope remote protocol replies (docs/REMOTE.md).

Shared by tools/openscope.py and scripts/flash_macos.py; the golden replies
in tests/fixtures/remote_replies.txt are checked by tests/test_tools.py.
"""
import re

MODES = {"AUTO", "DCV", "ACV", "RES", "DIODE", "CAP", "LIVE", "CONT", "TEMP",
         "AC10A", "DC10A", "ACMA", "DCMA"}


def is_error(line):
    return isinstance(line, str) and line.startswith("ERR")


def parse_idn(line):
    """'OpenScope,F2C23T,HW4.0,v2026.10.1-u7' -> dict or None."""
    f = (line or "").split(",")
    if f[0] != "OpenScope" or len(f) < 4:
        return None
    m = re.match(r"v?(\d+)\.(\d+)\.(\d+)(?:-u(\d+))?", f[3])
    build = tuple(int(x or 0) for x in m.groups()) if m else (0, 0, 0, 0)
    return {"model": f[1], "hw": f[2], "version": ",".join(f[3:]), "build": build}


def supports_meas_all(idn):
    return bool(idn) and idn["build"] >= (2026, 10, 1, 3)


def supports_u8(idn):
    """MEAS:STREAM, SCREENSHOT:RLE?, BODE?, LOG:*."""
    return bool(idn) and idn["build"] >= (2026, 10, 1, 8)


def _flags(s):
    return {"hold": "H" in s, "rel": "R" in s, "lock": "L" in s,
            "hazard": 2 if "D" in s else 1 if "W" in s else 0}


def parse_meas_all(line):
    """MEAS:ALL? -> dict or None."""
    if not isinstance(line, str) or is_error(line):
        return None
    f = line.split(";")
    if len(f) < 10:
        return None
    count = int(f[8]) if f[8].isdigit() else 0
    return {
        "value": f[0], "unit": f[1], "mode": f[2], "flags": _flags(f[3]),
        "stats": {"min": f[4], "avg": f[5], "max": f[6], "unit": f[7], "count": count} if count else None,
        "dmm": f[9] == "DMM",
    }


def parse_meas(line):
    """MEAS? -> dict, value '' for NONE; None for an error."""
    if not isinstance(line, str) or is_error(line):
        return None
    if line == "NONE":
        return {"value": "", "unit": "", "mode": "", "flags": _flags("")}
    p = line.split()
    value = p.pop(0)
    unit = p.pop(0) if p and p[0] not in MODES else ""
    mode = p.pop(0) if p else ""
    return {"value": value, "unit": unit, "mode": mode,
            "flags": {"hold": "HOLD" in p, "rel": "REL" in p, "lock": "LOCK" in p, "hazard": 0}}


def parse_kv(line):
    """'K=V K=V' replies (GEN?, SYS?) -> dict or None."""
    if not isinstance(line, str) or is_error(line):
        return None
    out = {}
    for part in line.split():
        k, sep, v = part.partition("=")
        if sep:
            out[k] = v
    return out or None


def decode_rle565(data):
    """SCREENSHOT:RLE? payload -> (width, height, RGB bytes)."""
    if len(data) < 8 or data[:4] != b"R565":
        raise ValueError("not an R565 image")
    w = data[4] | data[5] << 8
    h = data[6] | data[7] << 8
    total = w * h
    px = []
    p = 8
    while p < len(data) and len(px) < total:
        head = data[p]
        p += 1
        if p + (2 if head < 0x80 else 2 * (head - 0x7F)) > len(data):
            raise ValueError("corrupt R565 image")
        if head < 0x80:
            px.extend([data[p] | data[p + 1] << 8] * (head + 1))
            p += 2
        else:
            n = head - 0x7F
            px.extend(data[q] | data[q + 1] << 8 for q in range(p, p + 2 * n, 2))
            p += 2 * n
    if len(px) != total or p != len(data):
        raise ValueError("corrupt R565 image")
    rgb = bytearray(3 * total)
    for i, v in enumerate(px):
        rgb[3 * i] = (v >> 11) * 255 // 31
        rgb[3 * i + 1] = ((v >> 5) & 0x3F) * 255 // 63
        rgb[3 * i + 2] = (v & 0x1F) * 255 // 31
    return w, h, bytes(rgb)


def bmp24(w, h, rgb):
    """A 24-bit BMP file (no dependencies) from top-down RGB bytes."""
    import struct
    row = (3 * w + 3) & ~3
    out = bytearray(b"BM" + struct.pack("<IHHI", 54 + row * h, 0, 0, 54))
    out += struct.pack("<IiiHHIIiiII", 40, w, h, 1, 24, 0, row * h, 2835, 2835, 0, 0)
    for y in range(h - 1, -1, -1):
        line = bytearray()
        for x in range(w):
            r, g, b = rgb[3 * (y * w + x):3 * (y * w + x) + 3]
            line += bytes((b, g, r))
        out += line + b"\0" * (row - 3 * w)
    return bytes(out)
