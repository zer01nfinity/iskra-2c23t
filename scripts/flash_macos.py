#!/usr/bin/env python3
"""
flash_macos.py — flash the FNIRSI 2C23T over its stock USB bootloader from macOS.

Why this exists
---------------
In bootloader mode (hold MENU, press Power, screen shows "boot loader 0%")
the device exposes a tiny FAT12 volume named "FNIRSI IAP" containing Ready.TXT.
The bootloader parses the sectors the host writes *live*: it expects a single
F2C23T*.bin directory entry plus its data clusters.

On macOS every file created on that volume also gets an AppleDouble "._name"
sidecar (extended attributes such as com.apple.provenance are stored there).
The bootloader sees that 4 KB "._F2C23T-….bin" entry first, treats it as a
broken firmware image and gives up, so Finder / cp / dd all fail.

This tool bypasses the macOS FAT driver: it snapshots the raw volume, injects
the firmware into the snapshot with mtools, then writes back ONLY the changed
sectors to the raw device.  That is exactly the "FAT + directory + data" write
that Windows performs, without any sidecar files.  The same approach is used by
DavidClawson/OpenScope-2C53T's scripts/iap_flash.py for the sibling device.

Requirements
------------
    brew install mtools
    Administrator rights for the raw-disk phase. By default the script uses sudo,
    which shows a Touch ID prompt once macOS is configured for it (one-time):
        sudo sh -c 'echo "auth sufficient pam_tid.so" > /etc/pam.d/sudo_local'
    With --dialog it uses the macOS authorization window (password only) instead.

Usage
-----
    python3 scripts/flash_macos.py dist/F2C23T-v2026.07.2-HW4.0-08007000.bin
    python3 scripts/flash_macos.py --dry-run <image>   # show what would be written
    python3 scripts/flash_macos.py --status            # what is the device doing?

Run it, then put the device into bootloader mode (MENU held + Power) while it
is connected.  The script waits for the "FNIRSI IAP" volume to appear.
"""
from __future__ import annotations

import argparse
import os
import plistlib
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

IAP_LABEL = "FNIRSI IAP"
IAP_MAX_BYTES = 4 * 1024 * 1024        # the IAP volume is ~1 MB; storage is 8 MB
USB_VID_PID = ("0x2e3c", "0x5720")     # Artery AT32 MSC, used by bootloader + app
WAIT_FOR_IAP_S = 180
FLASH_TIMEOUT_S = 90


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, **kw)


def die(msg, code=1):
    print(f"✗ {msg}", file=sys.stderr)
    sys.exit(code)


# ───────────────────────── device discovery ─────────────────────────

def usb_identity():
    """Return (manufacturer, product, serial) of the 2e3c:5720 device, or None."""
    r = run(["system_profiler", "SPUSBDataType", "-json"])
    if r.returncode != 0:
        return None
    import json
    try:
        tree = json.loads(r.stdout)
    except json.JSONDecodeError:
        return None

    def walk(items):
        for it in items or []:
            vid = str(it.get("vendor_id", "")).lower()
            pid = str(it.get("product_id", "")).lower()
            if vid.startswith(USB_VID_PID[0]) and pid.startswith(USB_VID_PID[1]):
                return (it.get("manufacturer", ""), it.get("_name", ""),
                        it.get("serial_num", ""))
            found = walk(it.get("_items"))
            if found:
                return found
        return None

    return walk(tree.get("SPUSBDataType", []))


def list_disks():
    r = run(["diskutil", "list", "-plist"])
    if r.returncode != 0:
        return []
    return plistlib.loads(r.stdout.encode()).get("AllDisks", [])


def disk_info(dev):
    r = run(["diskutil", "info", "-plist", dev])
    if r.returncode != 0:
        return {}
    return plistlib.loads(r.stdout.encode())


def find_iap_disk():
    """Return (device_identifier, info) for the FNIRSI IAP volume, else None."""
    for dev in list_disks():
        info = disk_info(dev)
        if info.get("Internal"):
            continue
        name = (info.get("VolumeName") or "").strip()
        size = info.get("TotalSize") or info.get("Size") or 0
        if name.upper() == IAP_LABEL and size <= IAP_MAX_BYTES:
            return dev, info
    return None


def find_storage_disk():
    for dev in list_disks():
        info = disk_info(dev)
        if info.get("Internal"):
            continue
        name = (info.get("VolumeName") or "").strip().upper()
        size = info.get("TotalSize") or info.get("Size") or 0
        if name in ("NO NAME", "") and 6_000_000 <= size <= 9_000_000 \
                and (info.get("BusProtocol") == "USB"):
            return dev, info
    return None


def describe_status():
    ident = usb_identity()
    iap = find_iap_disk()
    storage = find_storage_disk()
    if iap:
        dev, info = iap
        print(f"● Bootloader mode: volume '{IAP_LABEL}' on /dev/{dev} "
              f"({info.get('TotalSize', 0)} bytes) — ready to flash.")
        return "iap"
    if ident and ident[0] == "F2C23T":
        print("● OpenScope firmware is running (USB 'F2C23T Runtime Storage').")
        return "openscope"
    if storage or (ident and ident[0] == "Artery"):
        print("● Normal mode: stock firmware storage (8 MB 'NO NAME'). "
              "Enter bootloader mode: power off, hold MENU, press Power.")
        return "normal"
    print("● No 2C23T detected on USB.")
    return "none"


# ───────────────────────── raw FAT handling ─────────────────────────

def bpb_sector_size(image: bytes) -> int:
    if len(image) < 512 or image[510] != 0x55 or image[511] != 0xAA:
        die("snapshot does not look like a FAT boot sector (bad 0x55AA signature)")
    bps = image[11] | (image[12] << 8)
    if bps not in (512, 1024, 2048, 4096):
        die(f"unexpected bytes-per-sector {bps} in boot sector")
    return bps


def changed_runs(before: bytes, after: bytes, sect: int):
    if len(before) != len(after):
        die("snapshot size changed during mcopy (should not happen)")
    runs = []
    n = len(before) // sect
    i = 0
    while i < n:
        a, b = before[i * sect:(i + 1) * sect], after[i * sect:(i + 1) * sect]
        if a != b:
            start = i
            while i < n and before[i * sect:(i + 1) * sect] != after[i * sect:(i + 1) * sect]:
                i += 1
            runs.append((start, i - start))
        else:
            i += 1
    return runs


def mtools_inject(image_path: Path, firmware: Path, dest_name: str):
    mcopy = shutil.which("mcopy")
    if not mcopy:
        die("mtools not found — install with: brew install mtools")
    env = dict(os.environ, MTOOLS_SKIP_CHECK="1")
    r = subprocess.run([mcopy, "-o", "-i", str(image_path), str(firmware), f"::/{dest_name}"],
                       capture_output=True, text=True, env=env)
    if r.returncode != 0:
        die("mcopy failed: " + (r.stderr or r.stdout).strip())
    mdir = shutil.which("mdir")
    if mdir:
        r = subprocess.run([mdir, "-i", str(image_path), "::/"], capture_output=True,
                           text=True, env=env)
        print(r.stdout.strip())


USE_DIALOG = False
USE_SERIAL = True
WAIT_SECONDS = WAIT_FOR_IAP_S


def run_privileged(argv):
    """Run argv as root: via sudo (Touch ID when pam_tid is enabled) or, with
    --dialog, through the macOS authorization window (password)."""
    import shlex
    if not USE_DIALOG:
        return subprocess.run(["sudo"] + argv, capture_output=True, text=True)
    cmd = shlex.join(argv)
    esc = cmd.replace("\\", "\\\\").replace('"', '\\"')
    script = f'do shell script "{esc}" with administrator privileges'
    return subprocess.run(["osascript", "-e", script], capture_output=True, text=True)


def raw_write_phase(raw, firmware: Path, dest_name: str, mcopy: str):
    """Privileged phase (runs as root): snapshot the raw volume, inject the firmware
    with mtools into the snapshot and write back only the changed sectors."""
    with tempfile.TemporaryDirectory() as td:
        before_p = Path(td) / "before.img"
        after_p = Path(td) / "after.img"
        r = subprocess.run(["dd", f"if={raw}", f"of={before_p}", "bs=65536"], capture_output=True, text=True)
        if r.returncode != 0:
            die("snapshot failed: " + r.stderr.strip())
        before = before_p.read_bytes()
        sect = bpb_sector_size(before)
        shutil.copyfile(before_p, after_p)
        env = dict(os.environ, MTOOLS_SKIP_CHECK="1")
        m = subprocess.run([mcopy, "-o", "-i", str(after_p), str(firmware), f"::/{dest_name}"],
                           capture_output=True, text=True, env=env)
        if m.returncode != 0:
            die("mcopy failed: " + (m.stderr or m.stdout).strip())
        after = after_p.read_bytes()
        runs = changed_runs(before, after, sect)
        if not runs:
            die("mcopy changed nothing")
        print(f"sector {sect} B, volume {len(before)} B, changed runs: "
              + ", ".join(f"{s}+{n}" for s, n in runs))
        for start, count in runs:
            w = subprocess.run(["dd", f"if={after_p}", f"of={raw}", f"bs={sect}", f"skip={start}",
                                f"seek={start}", f"count={count}", "conv=notrunc"],
                               capture_output=True, text=True)
            if w.returncode != 0:
                err = w.stderr.lower()
                if any(x in err for x in ("no such device", "not configured", "input/output")):
                    print("device rebooted mid-write (flashed)")
                    return
                die("write failed: " + w.stderr.strip())
        print("raw write complete")


# ───────────────────────── main flow ─────────────────────────

def request_bootloader_over_serial():
    """If OpenScope v2026.10.1-u4+ is running, ask it to reboot into the bootloader."""
    import glob, select, termios, tty
    for path in sorted(glob.glob("/dev/cu.usbmodem*")):
        try:
            fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        except OSError:
            continue
        try:
            tty.setraw(fd)
            termios.tcflush(fd, termios.TCIOFLUSH)
            os.write(fd, b"\n*IDN?\n")
            reply = b""
            deadline = time.time() + 1.5
            while time.time() < deadline and b"\n" not in reply.split(b"OpenScope", 1)[-1]:
                r, _, _ = select.select([fd], [], [], 0.2)
                if r:
                    try:
                        reply += os.read(fd, 256)
                    except BlockingIOError:
                        pass
            if b"OpenScope" not in reply:
                continue
            os.write(fd, b"BOOTLOADER CONFIRM\n")
            time.sleep(0.3)
            try:
                answer = os.read(fd, 256)
            except OSError:
                answer = b""
            if b"ERR" in answer:
                print("  firmware does not support BOOTLOADER yet - use MENU + Power")
                return False
            print(f"  asked OpenScope on {path} to reboot into the bootloader")
            return True
        except OSError:
            continue
        finally:
            try:
                os.close(fd)
            except OSError:
                pass
    return False


def wait_for_iap(timeout_s, ask_over_serial):
    """Waits for the bootloader volume. Until it shows up, a meter that is (or
    gets) switched on with OpenScope is asked over USB serial to enter it."""
    t0 = time.time()
    announced = False
    asked = False
    while time.time() - t0 < timeout_s:
        iap = find_iap_disk()
        if iap:
            return iap
        if ask_over_serial and not asked:
            asked = request_bootloader_over_serial()
        if not announced:
            describe_status()
            print(f"  waiting up to {timeout_s}s for the '{IAP_LABEL}' volume…")
            announced = True
        time.sleep(2)
    return None


def flash(firmware: Path, dry_run: bool):
    if not firmware.is_file():
        die(f"firmware not found: {firmware}")
    size = firmware.stat().st_size
    name = firmware.name
    if "F2C23T" not in name.upper() or not name.lower().endswith(".bin"):
        die("firmware file name must contain 'F2C23T' and end with .bin")
    data = firmware.read_bytes()
    sp = int.from_bytes(data[0:4], "little")
    pc = int.from_bytes(data[4:8], "little")
    print(f"Image: {name} ({size} bytes)  SP=0x{sp:08X}  Reset=0x{pc:08X}")
    if not (0x20000000 <= sp <= 0x20040000) or not (0x08000000 <= pc < 0x08100000):
        die("image does not start with a valid Cortex-M vector table")

    if not dry_run and not shutil.which("mcopy"):
        die("mtools not found — install with: brew install mtools")

    iap = wait_for_iap(WAIT_SECONDS, USE_SERIAL)
    if not iap:
        die("bootloader volume never appeared. Hold MENU, press Power, keep USB connected.")
    dev, info = iap
    raw = f"/dev/r{dev}"
    total = int(info.get("TotalSize") or info.get("Size") or 0)
    print(f"Bootloader volume: /dev/{dev}  ({total} bytes)")

    run(["diskutil", "unmountDisk", "force", dev])

    with tempfile.TemporaryDirectory() as td:
        before_p = Path(td) / "before.img"
        after_p = Path(td) / "after.img"
        print("Snapshotting volume…")
        if dry_run:
            # Without root we cannot read the raw device; build a formatted stand-in.
            mformat = shutil.which("mformat")
            if not mformat:
                die("mtools not found — install with: brew install mtools")
            with open(before_p, "wb") as f:
                f.truncate(total or 1024 * 1024)
            subprocess.run([mformat, "-i", str(before_p), "-v", IAP_LABEL, "::"],
                           check=True, capture_output=True)
        else:
            if USE_DIALOG:
                print("Writing through the macOS authorization window…")
            else:
                print("Writing with sudo (Touch ID or password prompt)…")
                if subprocess.run(["sudo", "-v"]).returncode != 0:
                    die("sudo authentication failed")
            r = run_privileged([sys.executable, str(Path(__file__).resolve()), "--raw-write", raw,
                                str(firmware), name, shutil.which("mcopy")])
            if r.returncode != 0:
                die("privileged write failed: " + (r.stderr or r.stdout).strip())
            print(r.stdout.strip())
            before = b""
        if dry_run:
            before = before_p.read_bytes()
        else:
            before = b""
        if dry_run:
            sect = bpb_sector_size(before)
            print(f"FAT sector size: {sect} bytes, volume {len(before)} bytes")
            shutil.copyfile(before_p, after_p)
            mtools_inject(after_p, firmware, name)
            after = after_p.read_bytes()
            runs = changed_runs(before, after, sect)
            nsect = sum(n for _, n in runs)
            print(f"Changed sectors: {nsect} in {len(runs)} run(s): "
                  + ", ".join(f"{s}+{n}" for s, n in runs[:12]) + (" …" if len(runs) > 12 else ""))
            print("Dry run — nothing written.")
            return
        print("Write complete. Watch the device screen for the percentage.")

    t0 = time.time()
    gone = False
    while time.time() - t0 < FLASH_TIMEOUT_S:
        ident = usb_identity()
        if ident is None:
            gone = True
        elif gone:
            print(f"Device re-enumerated as: {ident[1]!r} by {ident[0]!r} (serial {ident[2]})")
            if ident[0] == "F2C23T":
                print("✓ OpenScope is running.")
            else:
                print("! Still Artery bootloader/stock identity — check the screen.")
            return
        time.sleep(2)
    print("Timed out waiting for the device to reboot; check the screen. "
          "If it still shows the bootloader, re-enter bootloader mode and retry.")


def main():
    if len(sys.argv) >= 6 and sys.argv[1] == "--raw-write":
        raw_write_phase(sys.argv[2], Path(sys.argv[3]), sys.argv[4], sys.argv[5])
        return
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("firmware", nargs="?", type=Path, help="F2C23T*.bin to flash")
    ap.add_argument("--dry-run", action="store_true", help="compute changed sectors only")
    ap.add_argument("--status", action="store_true", help="report device mode and exit")
    ap.add_argument("--wait", type=int, default=WAIT_FOR_IAP_S,
                    help="seconds to wait for bootloader mode (default %(default)s)")
    ap.add_argument("--no-serial", action="store_true",
                    help="do not ask a running OpenScope to enter the bootloader over USB serial")
    ap.add_argument("--dialog", action="store_true",
                    help="use the macOS authorization window instead of sudo")
    args = ap.parse_args()
    global USE_DIALOG, WAIT_SECONDS, USE_SERIAL
    USE_SERIAL = not args.no_serial
    USE_DIALOG = args.dialog
    WAIT_SECONDS = args.wait
    if sys.platform != "darwin":
        die("this script targets macOS; on Linux use: mcopy -o -i /dev/sdX fw.bin ::/")
    if args.status or not args.firmware:
        describe_status()
        if not args.firmware:
            return
    flash(args.firmware.resolve(), args.dry_run)


if __name__ == "__main__":
    main()
