"""Host tools (tools/openscope_link.py, tools/openscope_proto.py) against a
scripted port and the protocol golden replies. Run: make test-tools."""
import os
import sys
import unittest
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import openscope_link  # noqa: E402
from openscope_link import Link, ProtocolError  # noqa: E402
from openscope_proto import (arb_commands, arb_from_values, arb_values_from_csv, bmp24,  # noqa: E402
                             decode_rle565, parse_idn, parse_kv, parse_meas, parse_meas_all,
                             supports_meas_all, supports_u8, supports_u9)

IDN = "OpenScope,F2C23T,HW4.0,v2026.10.1-u7"


def fixture():
    out = {}
    with open(os.path.join(ROOT, "tests", "fixtures", "remote_replies.txt"), encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\n")
            if line and not line.startswith("#"):
                cmd, reply = line.split("\t")
                out[cmd] = reply
    return out


class FakePort:
    """Replies via `respond(line) -> bytes`; `pending` holds stale input."""

    path = "/dev/cu.usbmodemOS02102"

    def __init__(self, respond, pending=b""):
        self.respond = respond
        self.inbox = [pending] if pending else []
        self.sent = []
        self.closed = False
        self.rx = b""

    def write(self, data):
        self.rx += data
        while b"\n" in self.rx:
            line, self.rx = self.rx.split(b"\n", 1)
            line = line.decode()
            if not line:
                continue
            self.sent.append(line)
            reply = self.respond(line)
            if reply:
                self.inbox.append(reply if isinstance(reply, bytes) else reply.encode())

    def read(self, timeout):
        return self.inbox.pop(0) if self.inbox else b""

    def close(self):
        self.closed = True


def device(line):
    if line == "*IDN?":
        return IDN + "\n"
    if line == "SCREENSHOT?":
        payload = bytes(range(256)) * 4
        return b"#41024" + payload + b"\n"
    if line == "WAVE?":
        return "ERR no captured frame (open the scope screen)\n"
    return line.lower() + "\n"


class ParserTests(unittest.TestCase):
    def test_golden_replies(self):
        f = fixture()
        self.assertEqual(parse_idn(f["*IDN?"])["build"], (2026, 10, 1, 1))
        r = parse_meas_all(f["MEAS:ALL?"])
        self.assertEqual((r["value"], r["unit"], r["mode"], r["dmm"]), ("12.345", "V", "ACV", True))
        self.assertEqual(r["flags"], {"hold": False, "rel": True, "lock": True, "hazard": 2})
        self.assertEqual(r["stats"]["count"], 42)
        m = parse_meas(f["MEAS?"])
        self.assertEqual((m["value"], m["unit"], m["mode"]), ("12.345", "V", "ACV"))
        self.assertEqual(parse_kv(f["GEN?"])["FREQ"], "1000")
        self.assertEqual(parse_kv(f["SYS?"])["BATT"], "3950")
        self.assertIsNone(parse_meas_all(f["MEAS:MODE CONT"]))

    def test_meas_without_unit_keeps_columns(self):
        m = parse_meas("OPEN DCV HOLD")   # was logged as unit=DCV, mode=HOLD
        self.assertEqual((m["value"], m["unit"], m["mode"]), ("OPEN", "", "DCV"))
        self.assertTrue(m["flags"]["hold"])

    def test_version_gate(self):
        self.assertFalse(supports_meas_all(parse_idn("OpenScope,F2C23T,HW4.0,v2026.10.1-u2")))
        self.assertTrue(supports_meas_all(parse_idn(IDN)))
        self.assertFalse(supports_u8(parse_idn(IDN)))
        self.assertTrue(supports_u8(parse_idn("OpenScope,F2C23T,HW4.0,v2026.10.1-u8")))
        self.assertFalse(supports_u9(parse_idn("OpenScope,F2C23T,HW4.0,v2026.10.1-u8")))
        self.assertTrue(supports_u9(parse_idn("OpenScope,F2C23T,HW4.0,v2026.10.1-u9")))
        self.assertIsNone(parse_idn("Arduino Uno"))

    def test_arb_upload_lines(self):
        values = arb_values_from_csv("time,volts\n0,-1\n1,1\n2,-1\n")
        self.assertEqual(values, [-1.0, 1.0, -1.0])
        self.assertEqual(arb_values_from_csv("10\n20; x\n30\n"), [10.0, 30.0])
        samples = arb_from_values(values, 5)
        self.assertEqual(samples, [0, 128, 255, 128, 0])
        lines = arb_commands(list(range(100)))
        self.assertEqual(lines[0], "ARB:LOAD 100")
        self.assertEqual(lines[-1], "ARB:END")
        self.assertEqual(len(lines), 2 + 3)   # 40 + 40 + 20 samples
        self.assertTrue(lines[1].startswith("ARB:DATA 000102"))
        self.assertTrue(all(len(line) <= 95 for line in lines))
        with self.assertRaises(ValueError):
            arb_commands([0])
        with self.assertRaises(ValueError):
            arb_commands([0, 256])
        with self.assertRaises(ValueError):
            arb_from_values([1.0], 10)

    def test_rle_screenshot(self):
        # 2x2: a run of three red pixels, then one literal blue pixel
        data = b"R565" + bytes([2, 0, 2, 0]) + bytes([2, 0x00, 0xF8]) + bytes([0x80, 0x1F, 0x00])
        w, h, rgb = decode_rle565(data)
        self.assertEqual((w, h), (2, 2))
        self.assertEqual(rgb, bytes([255, 0, 0] * 3 + [0, 0, 255]))
        bmp = bmp24(w, h, rgb)
        self.assertEqual(bmp[:2], b"BM")
        self.assertEqual(len(bmp), 54 + 8 * 2)
        with self.assertRaises(ValueError):
            decode_rle565(data[:-2])
        with self.assertRaises(ValueError):
            decode_rle565(b"BM" + data[2:])


class LinkTests(unittest.TestCase):
    def link(self, respond=device, pending=b""):
        link = Link(FakePort(respond, pending))
        link.drain = lambda *a, **k: None   # the fake has no real timing
        return link

    def test_resync_skips_stale_lines(self):
        link = self.link(pending=b"stale\nMEAS:ALL?\n")
        link.buf = b"left over\n"
        self.assertEqual(link.cmd("SCREEN?"), "screen?")
        self.assertEqual(link.idn["hw"], "HW4.0")

    def test_block_and_error_instead_of_block(self):
        link = self.link()
        data = link.block("SCREENSHOT?")
        self.assertEqual(len(data), 1024)
        self.assertEqual(data[:3], bytes([0, 1, 2]))
        with self.assertRaises(ProtocolError) as cm:
            link.block("WAVE?")
        self.assertTrue(str(cm.exception).startswith("ERR no captured frame"))
        self.assertEqual(link.cmd("X"), "x")   # still in step

    def test_malformed_block_header_forces_resync(self):
        link = self.link(lambda l: IDN + "\n" if l == "*IDN?" else b"#x12\n")
        with self.assertRaises(ProtocolError):
            link.block("SCREENSHOT?")
        self.assertTrue(link.needs_resync)

    def test_timeout_then_resync(self):
        answers = {"SLOW": None}
        link = self.link(lambda l: IDN + "\n" if l == "*IDN?" else answers.get(l, l + "\n"))
        link.cmd("A")
        with mock.patch("openscope_link.DEFAULT_TIMEOUT", 0.05):
            with self.assertRaises(TimeoutError):
                link.cmd("SLOW", timeout=0.05)
        self.assertTrue(link.needs_resync)
        self.assertEqual(link.cmd("B"), "B")
        self.assertEqual(link.port.sent.count("*IDN?"), 2)

    def test_stream_lines_do_not_break_replies(self):
        def respond(line):
            if line == "*IDN?":
                return IDN + "\n"
            if line == "SCREENSHOT?":
                return b"=1.0;V;DCV;;;;;;0;DMM\n#13abc\n"
            return "=1.0;V;DCV;;;;;;0;DMM\n=1.1;V;DCV;;;;;;0;DMM\n" + line.lower() + "\n"
        link = self.link(respond)
        self.assertEqual(link.cmd("SCREEN?"), "screen?")
        self.assertEqual(link.block("SCREENSHOT?"), b"abc")
        self.assertEqual(link.next_reading(0.1), "1.0;V;DCV;;;;;;0;DMM")
        self.assertEqual(len(link.stream), 2)
        link.stream.clear()
        self.assertIsNone(link.next_reading(0.05))
        self.assertFalse(link.needs_resync)   # quiet stream is not a lost reply
        self.assertEqual(parse_meas_all("1.0;V;DCV;;;;;;0;DMM")["value"], "1.0")

    def test_command_must_be_one_line(self):
        link = self.link()
        for bad in ("", "A\nB", "X" * 96):
            with self.assertRaises(ValueError):
                link.cmd(bad)


class PortSelectionTests(unittest.TestCase):
    def test_macos_only_openscope_ports(self):
        with mock.patch.object(openscope_link.sys, "platform", "darwin"), \
                mock.patch.object(openscope_link.glob, "glob", lambda pat: ["/dev/cu.usbmodemOS02102"]
                                  if pat == "/dev/cu.usbmodemOS0*" else ["/dev/cu.usbmodem1101"]):
            self.assertEqual(openscope_link.candidate_ports(), ["/dev/cu.usbmodemOS02102"])

    def test_connect_closes_ports_that_do_not_answer(self):
        opened = []

        class Silent(FakePort):
            def __init__(self, path):
                super().__init__(lambda l: None)
                self.path = path
                opened.append(self)

        with mock.patch.object(openscope_link, "Port", Silent), \
                mock.patch.object(openscope_link.Link, "drain", lambda self, *a, **k: None):
            self.assertIsNone(openscope_link.connect("/dev/cu.usbmodemOS02102", quiet=True))
        self.assertTrue(opened and all(p.closed for p in opened))


if __name__ == "__main__":
    unittest.main()
