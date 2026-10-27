"""Serial link to an F2C23T running OpenScope (docs/REMOTE.md).

No dependencies on macOS / Linux (termios); pyserial on Windows. Only ports
that belong to OpenScope are opened: probing other serial devices can reset
them (Arduino boards reboot when their port is opened).
"""
import glob
import os
import sys
import time

from openscope_proto import parse_idn

VID, PID = 0x2E3C, 0x5720
DEFAULT_TIMEOUT = 3.0


class Port:
    """Minimal byte port: termios on POSIX, pyserial elsewhere."""

    def __init__(self, path):
        self.path = path
        self.fd = None
        self.ser = None
        if os.name == "posix":
            import termios
            import tty
            fd = os.open(path, os.O_RDWR | os.O_NOCTTY)
            try:
                tty.setraw(fd)
                attrs = termios.tcgetattr(fd)
                attrs[2] |= termios.CLOCAL | termios.CREAD
                termios.tcsetattr(fd, termios.TCSANOW, attrs)
                termios.tcflush(fd, termios.TCIOFLUSH)
            except BaseException:
                os.close(fd)
                raise
            self.fd = fd
        else:
            import serial  # pyserial
            self.ser = serial.Serial(path, 115200, timeout=0.05)

    def close(self):
        if self.fd is not None:
            os.close(self.fd)
            self.fd = None
        if self.ser is not None:
            self.ser.close()
            self.ser = None

    def write(self, data):
        if self.fd is not None:
            view = memoryview(data)
            while view:
                view = view[os.write(self.fd, view):]
        else:
            self.ser.write(data)

    def read(self, timeout):
        """Whatever arrives within `timeout` seconds (b'' if nothing)."""
        if self.fd is not None:
            import select
            r, _, _ = select.select([self.fd], [], [], timeout)
            return os.read(self.fd, 65536) if r else b""
        self.ser.timeout = timeout
        return self.ser.read(65536)


def _linux_ports():
    out = []
    for tty in sorted(glob.glob("/sys/class/tty/ttyACM*")):
        dev = os.path.realpath(os.path.join(tty, "device"))
        for up in (dev, os.path.dirname(dev)):
            try:
                vid = int(open(os.path.join(up, "idVendor")).read(), 16)
                pid = int(open(os.path.join(up, "idProduct")).read(), 16)
            except OSError:
                continue
            if (vid, pid) == (VID, PID):
                out.append("/dev/" + os.path.basename(tty))
            break
    return out


def candidate_ports():
    """Serial ports that belong to an OpenScope meter."""
    if sys.platform == "darwin":
        # macOS names CDC ports after the USB serial number: OpenScope's is "OS0…".
        return sorted(glob.glob("/dev/cu.usbmodemOS0*"))
    if sys.platform.startswith("linux"):
        return sorted(glob.glob("/dev/serial/by-id/*OpenScope*")) or _linux_ports()
    try:
        from serial.tools import list_ports
        return [p.device for p in list_ports.comports() if (p.vid, p.pid) == (VID, PID)]
    except ImportError:
        return []


class ProtocolError(Exception):
    pass


class Link:
    """Request/response on a Port. Replies are matched by order, so after a
    timeout the link resynchronises before the next command."""

    def __init__(self, port):
        self.port = port
        self.buf = b""
        self.idn = None
        self.needs_resync = True
        self.stream = []   # MEAS:STREAM readings ("=" lines) seen while waiting for replies

    # ---- framing
    def _fill(self, timeout):
        chunk = self.port.read(timeout)
        self.buf += chunk
        return bool(chunk)

    def read_line(self, timeout=DEFAULT_TIMEOUT):
        deadline = time.monotonic() + timeout
        while b"\n" not in self.buf:
            left = deadline - time.monotonic()
            if left <= 0:
                self.needs_resync = True
                raise TimeoutError("no reply from the device")
            self._fill(min(left, 0.2))
        line, self.buf = self.buf.split(b"\n", 1)
        return line.decode("utf-8", "replace").rstrip("\r")

    def read_exact(self, n, timeout=DEFAULT_TIMEOUT):
        """n bytes; the timeout restarts whenever data keeps arriving."""
        deadline = time.monotonic() + timeout
        while len(self.buf) < n:
            left = deadline - time.monotonic()
            if left <= 0:
                self.needs_resync = True
                raise TimeoutError(f"expected {n} bytes, got {len(self.buf)}")
            if self._fill(min(left, 0.2)):
                deadline = time.monotonic() + timeout
        data, self.buf = self.buf[:n], self.buf[n:]
        return data

    def drain(self, quiet=0.15, limit=3.0):
        """Drops input until the line has been quiet for `quiet` seconds."""
        end = time.monotonic() + limit
        while time.monotonic() < end and self._fill(quiet):
            pass
        self.buf = b""

    # ---- protocol
    def resync(self, timeout=DEFAULT_TIMEOUT):
        self.drain()
        self.port.write(b"\n*IDN?\n")
        deadline = time.monotonic() + timeout
        while True:
            line = self.read_line(max(0.05, deadline - time.monotonic()))
            if line.startswith("OpenScope,"):
                self.idn = parse_idn(line)
                self.needs_resync = False
                return line

    @staticmethod
    def _check(text):
        if not text or "\n" in text or "\r" in text or len(text.encode()) > 95:
            raise ValueError(f"not a single protocol line: {text!r}")

    def reply_line(self, timeout=DEFAULT_TIMEOUT):
        """Next reply line; stream readings in between go to self.stream."""
        while True:
            line = self.read_line(timeout)
            if not line.startswith("="):
                return line
            self.stream.append(line[1:])

    def cmd(self, text, timeout=DEFAULT_TIMEOUT):
        self._check(text)
        if self.needs_resync:
            self.resync()
        self.port.write(text.encode() + b"\n")
        return self.reply_line(timeout)

    def next_reading(self, timeout=DEFAULT_TIMEOUT):
        """Next MEAS:STREAM reading (the MEAS:ALL? fields), or None on timeout."""
        if self.stream:
            return self.stream.pop(0)
        deadline = time.monotonic() + timeout
        while True:
            left = deadline - time.monotonic()
            if left <= 0:
                return None
            try:
                line = self.read_line(left)
            except TimeoutError:
                self.needs_resync = False   # silence between readings is normal
                return None
            if line.startswith("="):
                return line[1:]

    def lines_until(self, last, timeout=DEFAULT_TIMEOUT):
        """For multi-line replies (HELP ends with 'OK')."""
        while True:
            line = self.reply_line(timeout)
            yield line
            if line == last:
                return

    def block(self, text, timeout=10.0):
        """A '#<n><len><bytes>\\n' reply; ProtocolError with the device's
        ERR text if it sent one instead."""
        self._check(text)
        if self.needs_resync:
            self.resync()
        self.port.write(text.encode() + b"\n")
        head = self.read_exact(1, timeout)
        while head == b"=":   # a stream reading arrived just before the block
            self.stream.append(self.read_line(timeout))
            head = self.read_exact(1, timeout)
        if head != b"#":
            raise ProtocolError((head + self.read_line(timeout).encode()).decode("utf-8", "replace"))
        digits = self.read_exact(1, timeout)
        if not digits.isdigit() or digits == b"0":
            self.needs_resync = True
            raise ProtocolError("malformed block header")
        length = self.read_exact(int(digits), timeout)
        if not length.isdigit():
            self.needs_resync = True
            raise ProtocolError("malformed block length")
        data = self.read_exact(int(length), timeout)
        self.read_exact(1, timeout)   # trailing newline
        return data

    def close(self):
        self.port.close()


def connect(path=None, quiet=False):
    """Opens the first port that answers as OpenScope; returns a Link or None."""
    errors = []
    for p in ([path] if path else candidate_ports()):
        port = None
        try:
            port = Port(p)
            link = Link(port)
            link.resync(1.5)
            return link
        except (OSError, TimeoutError) as exc:
            errors.append(f"{p}: {exc}")
            if port:
                port.close()
    if errors and not quiet:
        print("no OpenScope answered: " + "; ".join(errors), file=sys.stderr)
    return None
