#!/usr/bin/env python3
"""
openscope.py — control an F2C23T running OpenScope over its USB serial port.

The device shows up as a composite USB device: the usual storage drive plus a
virtual serial port ("OpenScope Remote"). No driver is needed on macOS, Linux
or Windows 10+. This tool has no dependencies on macOS/Linux; on Windows it
uses pyserial (pip install pyserial).

Examples:
    openscope.py idn
    openscope.py meas --watch 0.5 --log readings.csv
    openscope.py mode DCV
    openscope.py stats            |  openscope.py stats --reset
    openscope.py gen --wave sine --freq 1k --amp 2.5 --on
    openscope.py screenshot screen.png
    openscope.py screen SCOPE && openscope.py wave capture.csv
    openscope.py key MENU         |  openscope.py key SAVE --long
    openscope.py shell            # interactive: type protocol commands (HELP)
"""
import argparse
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from openscope_link import ProtocolError, connect  # noqa: E402
from openscope_proto import parse_meas, parse_meas_all, supports_meas_all  # noqa: E402


class Scope:
    """CLI convenience on top of openscope_link.Link: exits with a message on errors."""

    def __init__(self, port_path=None):
        self.link = connect(port_path)
        if not self.link:
            raise SystemExit("No OpenScope serial port found. Is the meter on and running OpenScope "
                             "v2026.10.1-u1 or newer?")
        self.idn = self.link.idn

    def cmd(self, text, timeout=3.0):
        return self.link.cmd(text, timeout)

    def ok(self, text):
        reply = self.cmd(text)
        if not reply.startswith("OK"):
            raise SystemExit(f"{text}: {reply}")
        return reply

    def block(self, text, timeout=30.0):
        try:
            return self.link.block(text, timeout)
        except ProtocolError as exc:
            raise SystemExit(f"{text}: {exc}")

    def close(self):
        self.link.close()


# ---------------------------------------------------------------------------
# commands
# ---------------------------------------------------------------------------

def read_meter(s):
    """One reading as (display line, parsed dict or None)."""
    if supports_meas_all(s.idn):
        r = parse_meas_all(s.cmd("MEAS:ALL?"))
        if not r:
            return "?", None
        flags = " ".join(k.upper() for k in ("hold", "rel", "lock") if r["flags"][k])
        text = f"{r['value'] or '----'} {r['unit']} {r['mode']} {flags}".split()
        return " ".join(text) + ("" if r["dmm"] else "  (not on the DMM screen)"), r
    line = s.cmd("MEAS?")
    return line, parse_meas(line)


def cmd_meas(s, args):
    writer = f = None
    if args.log:
        import csv
        new = not os.path.exists(args.log)
        f = open(args.log, "a", newline="", encoding="utf-8")
        writer = csv.writer(f)
        if new:
            writer.writerow(["time", "value", "unit", "mode", "hold", "rel", "lock"])
    try:
        while True:
            try:
                text, r = read_meter(s)
            except TimeoutError:
                if args.watch is None:
                    raise SystemExit("no reply from the device")
                text, r = "(no reply, retrying)", None   # the link resynchronises itself
            print(f"{time.strftime('%H:%M:%S')}  {text}", flush=True)
            if writer and r and r["value"]:
                fl = r["flags"]
                writer.writerow([time.strftime("%Y-%m-%d %H:%M:%S"), r["value"], r["unit"], r["mode"],
                                 int(fl["hold"]), int(fl["rel"]), int(fl["lock"])])
                f.flush()
            if args.watch is None:
                break
            time.sleep(args.watch)
    except KeyboardInterrupt:
        pass
    finally:
        if f:
            f.close()


def cmd_gen(s, args):
    if args.wave:
        s.ok(f"GEN:WAVE {args.wave}")
    if args.freq:
        s.ok(f"GEN:FREQ {args.freq}")
    if args.duty:
        s.ok(f"GEN:DUTY {args.duty}")
    if args.amp:
        s.ok(f"GEN:AMP {args.amp}")
    if args.on:
        s.ok("GEN:OUT ON")
    if args.off:
        s.ok("GEN:OUT OFF")
    print(s.cmd("GEN?"))


def cmd_screenshot(s, args):
    data = s.block("SCREENSHOT?")
    out = args.file
    if out.lower().endswith(".bmp"):
        open(out, "wb").write(data)
    else:
        try:
            from io import BytesIO
            from PIL import Image
            Image.open(BytesIO(data)).save(out)
        except ImportError:
            out = os.path.splitext(out)[0] + ".bmp"
            open(out, "wb").write(data)
            print("Pillow not installed; saved as BMP instead.")
    print(f"saved {out} ({len(data)} bytes)")


def cmd_wave(s, args):
    data = s.block("WAVE?")
    open(args.file, "wb").write(data)
    rows = data.count(b"\n") - 3
    print(f"saved {args.file} ({rows} samples)")


def cmd_shell(s, _args):
    print(f"connected: {s.idn['model']} {s.idn['hw']} {s.idn['version']}  (type HELP, empty line or Ctrl-D to quit)")
    while True:
        try:
            line = input("openscope> ").strip()
        except EOFError:
            break
        if not line:
            break
        if line.upper() in ("WAVE?", "SCREENSHOT?"):
            data = s.block(line)
            print(f"<{len(data)} bytes; use the 'wave' or 'screenshot' commands to save>")
            continue
        try:
            if line.upper() in ("HELP", "?"):
                print(s.cmd(line))
                for more in s.link.lines_until("OK"):
                    print(more)
            else:
                print(s.cmd(line))
        except (TimeoutError, ValueError) as exc:
            print(f"! {exc}")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("--port", help="serial port (default: auto-detect)")
    sub = ap.add_subparsers(dest="command", required=True)
    sub.add_parser("idn", help="identify the device")
    p = sub.add_parser("meas", help="read the multimeter")
    p.add_argument("--watch", type=float, nargs="?", const=0.5, help="repeat every N seconds")
    p.add_argument("--log", help="append readings to a CSV file")
    p = sub.add_parser("mode", help="set the multimeter function")
    p.add_argument("name", help="AUTO DCV ACV RES DIODE CAP LIVE TEMP AC10A DC10A ACMA DCMA")
    p = sub.add_parser("stats", help="MIN/AVG/MAX of the current session")
    p.add_argument("--reset", action="store_true")
    p = sub.add_parser("gen", help="query or set the signal generator")
    p.add_argument("--wave", help="SINE SQUARE SAW HALF FULL STEPUP STEPDN EXPUP EXPDN DC MULTI SINK LORENTZ TRI NOISE ARB")
    p.add_argument("--freq", help="Hz, e.g. 1000, 2.5k, 1M")
    p.add_argument("--duty", help="percent")
    p.add_argument("--amp", help="volts peak-to-peak, 0.1 .. 3.3")
    p.add_argument("--on", action="store_true")
    p.add_argument("--off", action="store_true")
    p = sub.add_parser("screen", help="switch screen")
    p.add_argument("name", help="DMM SCOPE GEN MENU SETTINGS")
    p = sub.add_parser("screenshot", help="save the current screen")
    p.add_argument("file", help="output .png or .bmp")
    p = sub.add_parser("wave", help="save the last oscilloscope capture as CSV")
    p.add_argument("file")
    p = sub.add_parser("key", help="press a button")
    p.add_argument("name", help="MENU OK UP DOWN LEFT RIGHT F1 F2 F3 F4 AUTO SAVE CH1 CH2")
    p.add_argument("--long", action="store_true")
    p = sub.add_parser("raw", help="send one protocol command")
    p.add_argument("text", nargs="+")
    sub.add_parser("sys", help="load, render time, battery")
    sub.add_parser("shell", help="interactive protocol shell")
    args = ap.parse_args()

    s = Scope(args.port)
    try:
        if args.command == "idn":
            print(f"OpenScope,{s.idn['model']},{s.idn['hw']},{s.idn['version']}")
        elif args.command == "meas":
            cmd_meas(s, args)
        elif args.command == "mode":
            s.ok(f"MEAS:MODE {args.name}")
        elif args.command == "stats":
            if args.reset:
                s.ok("MEAS:STAT:RESET")
            else:
                print(s.cmd("MEAS:STAT?"))
        elif args.command == "gen":
            cmd_gen(s, args)
        elif args.command == "screen":
            s.ok(f"SCREEN {args.name}")
        elif args.command == "screenshot":
            cmd_screenshot(s, args)
        elif args.command == "wave":
            cmd_wave(s, args)
        elif args.command == "key":
            s.ok(f"KEY {args.name}" + (" LONG" if args.long else ""))
        elif args.command == "sys":
            print(s.cmd("SYS?"))
        elif args.command == "raw":
            print(s.cmd(" ".join(args.text)))
        elif args.command == "shell":
            cmd_shell(s, args)
    finally:
        s.close()


if __name__ == "__main__":
    main()
