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
import glob
import os
import sys
import time

DEFAULT_TIMEOUT = 3.0


# ---------------------------------------------------------------------------
# transport
# ---------------------------------------------------------------------------

class Port:
    """Minimal serial port: termios on POSIX, pyserial elsewhere."""

    def __init__(self, path):
        self.path = path
        self._buf = b""
        if os.name == "posix":
            import termios
            import tty
            self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY)
            tty.setraw(self.fd)
            attrs = termios.tcgetattr(self.fd)
            attrs[2] |= termios.CLOCAL | termios.CREAD
            termios.tcsetattr(self.fd, termios.TCSANOW, attrs)
            termios.tcflush(self.fd, termios.TCIOFLUSH)
            self.ser = None
        else:
            import serial  # pyserial
            self.ser = serial.Serial(path, 115200, timeout=0.05)
            self.fd = None

    def close(self):
        if self.fd is not None:
            os.close(self.fd)
        if self.ser is not None:
            self.ser.close()

    def write(self, data: bytes):
        if self.fd is not None:
            view = memoryview(data)
            while view:
                n = os.write(self.fd, view)
                view = view[n:]
        else:
            self.ser.write(data)

    def _fill(self, timeout):
        if self.fd is not None:
            import select
            r, _, _ = select.select([self.fd], [], [], timeout)
            if not r:
                return False
            chunk = os.read(self.fd, 65536)
        else:
            self.ser.timeout = timeout
            chunk = self.ser.read(65536)
        if not chunk:
            return False
        self._buf += chunk
        return True

    def read_exact(self, n, timeout=DEFAULT_TIMEOUT):
        """Read n bytes; the timeout restarts whenever data keeps arriving."""
        deadline = time.monotonic() + timeout
        while len(self._buf) < n:
            left = deadline - time.monotonic()
            if left <= 0:
                raise TimeoutError(f"expected {n} bytes, got {len(self._buf)}")
            if self._fill(min(left, 0.2)):
                deadline = time.monotonic() + timeout
        data, self._buf = self._buf[:n], self._buf[n:]
        return data

    def read_line(self, timeout=DEFAULT_TIMEOUT):
        deadline = time.monotonic() + timeout
        while b"\n" not in self._buf:
            left = deadline - time.monotonic()
            if left <= 0:
                raise TimeoutError("no reply from the device")
            self._fill(min(left, 0.2))
        line, self._buf = self._buf.split(b"\n", 1)
        return line.decode("utf-8", "replace").rstrip("\r")

    def drain(self):
        while self._fill(0.05):
            pass
        self._buf = b""


def candidate_ports():
    if sys.platform == "darwin":
        return sorted(glob.glob("/dev/cu.usbmodem*"))
    if sys.platform.startswith("linux"):
        by_id = sorted(glob.glob("/dev/serial/by-id/*OpenScope*")) + sorted(glob.glob("/dev/serial/by-id/*F2C23T*"))
        return by_id + sorted(glob.glob("/dev/ttyACM*"))
    try:
        from serial.tools import list_ports
        return [p.device for p in list_ports.comports() if (p.vid, p.pid) == (0x2E3C, 0x5720)]
    except ImportError:
        return []


class Scope:
    def __init__(self, port_path=None):
        paths = [port_path] if port_path else candidate_ports()
        if not paths:
            raise SystemExit("No OpenScope serial port found. Is the device on and running OpenScope "
                             "v2026.10.1-u1 or newer?")
        last_error = None
        for path in paths:
            try:
                port = Port(path)
                port.drain()
                port.write(b"\n*IDN?\n")
                for _ in range(3):
                    line = port.read_line(1.5)
                    if line.startswith("OpenScope"):
                        self.port, self.idn = port, line
                        return
                port.close()
            except (OSError, TimeoutError) as exc:
                last_error = exc
        raise SystemExit(f"Found serial ports {paths} but none answered as OpenScope ({last_error}).")

    def cmd(self, text, timeout=DEFAULT_TIMEOUT):
        self.port.write(text.encode() + b"\n")
        return self.port.read_line(timeout)

    def ok(self, text):
        reply = self.cmd(text)
        if not reply.startswith("OK"):
            raise SystemExit(f"{text}: {reply}")
        return reply

    def block(self, text, timeout=30.0):
        self.port.write(text.encode() + b"\n")
        head = self.port.read_exact(1, timeout)
        if head != b"#":
            rest = self.port.read_line(timeout)
            raise SystemExit(f"{text}: {(head + rest.encode()).decode(errors='replace')}")
        ndigits = int(self.port.read_exact(1, timeout))
        length = int(self.port.read_exact(ndigits, timeout))
        data = self.port.read_exact(length, timeout)
        self.port.read_exact(1, timeout)   # trailing newline
        return data


# ---------------------------------------------------------------------------
# commands
# ---------------------------------------------------------------------------

def cmd_meas(s, args):
    writer = None
    if args.log:
        import csv
        new = not os.path.exists(args.log)
        f = open(args.log, "a", newline="")
        writer = csv.writer(f)
        if new:
            writer.writerow(["time", "value", "unit", "mode", "flags"])
    try:
        while True:
            reply = s.cmd("MEAS?")
            stamp = time.strftime("%H:%M:%S")
            print(f"{stamp}  {reply}", flush=True)
            if writer and reply != "NONE":
                parts = reply.split()
                value = parts[0]
                unit = parts[1] if len(parts) > 2 else ""
                mode = parts[2] if len(parts) > 2 else parts[1]
                writer.writerow([time.strftime("%Y-%m-%d %H:%M:%S"), value, unit, mode, " ".join(parts[3:])])
                f.flush()
            if args.watch is None:
                break
            time.sleep(args.watch)
    except KeyboardInterrupt:
        pass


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
    print(f"connected: {s.idn}  (type HELP, empty line or Ctrl-D to quit)")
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
        s.port.write(line.encode() + b"\n")
        first = s.port.read_line()
        print(first)
        if line.upper() in ("HELP", "?"):
            while first != "OK":
                first = s.port.read_line()
                print(first)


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
    sub.add_parser("shell", help="interactive protocol shell")
    args = ap.parse_args()

    s = Scope(args.port)
    try:
        if args.command == "idn":
            print(s.idn)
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
        elif args.command == "raw":
            print(s.cmd(" ".join(args.text)))
        elif args.command == "shell":
            cmd_shell(s, args)
    finally:
        s.port.close()


if __name__ == "__main__":
    main()
