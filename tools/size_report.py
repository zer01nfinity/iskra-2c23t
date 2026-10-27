#!/usr/bin/env python3
"""Per-object flash/RAM usage from an lld map file, with an optional diff.

    python3 tools/size_report.py build/hw4.0/f2c23t_hello.map
    python3 tools/size_report.py build/hw4.0/f2c23t_hello.map --save size.json
    python3 tools/size_report.py build/hw4.0/f2c23t_hello.map --diff size.json

Flash = .isr_vector + .text (incl. .rodata) + .data load image; RAM = .data + .bss.
"""
import argparse
import json
import re
import sys

LINE = re.compile(r"^\s*([0-9a-f]+)\s+([0-9a-f]+)\s+([0-9a-f]+)\s+(\d+)\s(.*)$")
OUTPUT = re.compile(r"^(\.\S+)$")
INPUT = re.compile(r"^\s+(\S+?\.o):\(")


def parse(path):
    sizes = {}
    section = None
    with open(path, encoding="utf-8") as f:
        for raw in f:
            m = LINE.match(raw)
            if not m:
                continue
            size = int(m.group(3), 16)
            rest = m.group(5)
            out = OUTPUT.match(rest)
            if out:
                section = out.group(1)
                continue
            inp = INPUT.match(rest)
            if not inp or section not in (".isr_vector", ".text", ".data", ".bss"):
                continue
            obj = inp.group(1).rsplit("/", 1)[-1]
            entry = sizes.setdefault(obj, {"flash": 0, "ram": 0})
            if section in (".isr_vector", ".text"):
                entry["flash"] += size
            elif section == ".data":
                entry["flash"] += size
                entry["ram"] += size
            else:
                entry["ram"] += size
    return sizes


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("map")
    ap.add_argument("--save", help="write the per-object table as JSON")
    ap.add_argument("--diff", help="compare against a JSON saved earlier")
    args = ap.parse_args()

    sizes = parse(args.map)
    base = {}
    if args.diff:
        with open(args.diff, encoding="utf-8") as f:
            base = json.load(f)

    names = sorted(set(sizes) | set(base), key=lambda n: -sizes.get(n, {"flash": 0})["flash"])
    print(f"{'object':<28}{'flash':>9}{'ram':>9}" + (f"{'Δflash':>9}{'Δram':>9}" if base else ""))
    tot = {"flash": 0, "ram": 0}
    dtot = {"flash": 0, "ram": 0}
    for n in names:
        cur = sizes.get(n, {"flash": 0, "ram": 0})
        old = base.get(n, {"flash": 0, "ram": 0})
        tot["flash"] += cur["flash"]
        tot["ram"] += cur["ram"]
        line = f"{n:<28}{cur['flash']:>9}{cur['ram']:>9}"
        if base:
            df, dr = cur["flash"] - old["flash"], cur["ram"] - old["ram"]
            dtot["flash"] += df
            dtot["ram"] += dr
            line += f"{df:>+9}{dr:>+9}"
        print(line)
    line = f"{'TOTAL':<28}{tot['flash']:>9}{tot['ram']:>9}"
    if base:
        line += f"{dtot['flash']:>+9}{dtot['ram']:>+9}"
    print(line)

    if args.save:
        with open(args.save, "w", encoding="utf-8") as f:
            json.dump(sizes, f, indent=1, sort_keys=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
