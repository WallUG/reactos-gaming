#!/usr/bin/env python3
"""Run 32-bit (WoW64) programs on the amd64 bootcd, in its Live environment.

The amd64 image has no installed regression disk yet, so this boots
bootcd.iso (default entry, "Live (Debug)": serial debug output on COM1) in
qemu-system-x86_64 with a FAT disk attached as C: (writable, unlike X:),
goes through the LiveCD wizard, and types each --command in the Run dialog
with QEMU sendkey (US layout, the default of the Live environment). It keeps
the serial log and screenshots, and finally prints the files written on C:.

    tools/nt6/wow64live.py --iso ~/build-nt6-amd64/bootcd.iso --out /tmp/opencode/wow64 \\
        --file tools/nt6/wow64/wow64test.exe \\
        --command 'cmd /c %SystemRoot%\\SysWOW64\\cmd.exe /c echo wow64-ok > C:\\echo.txt' \\
        --command 'cmd /c C:\\wow64test.exe C:\\ > C:\\test.txt 2>&1'

The i386 test programs in tools/nt6/wow64 build with the RosBE i386 compiler:
    i686-w64-mingw32-gcc -O1 -o wow64test.exe wow64test.c -ladvapi32
    i686-w64-mingw32-gcc -O1 -o wow64gui.exe wow64gui.c -luser32

--gdb-script attaches gdb to the QEMU gdbstub right before the first command
is entered (a script of gdb commands; "target remote" is added).
"""

import argparse
import os
import socket
import struct
import subprocess
import sys
import time
from pathlib import Path

KEYS = {
    " ": "spc", "\n": "ret", "/": "slash", "\\": "backslash", "-": "minus",
    ".": "dot", ",": "comma", ";": "semicolon", ":": "shift-semicolon",
    "%": "shift-5", "\"": "shift-apostrophe", "'": "apostrophe", "=": "equal",
    "_": "shift-minus", ">": "shift-dot", "<": "shift-comma", "&": "shift-7",
    "|": "shift-backslash", "*": "shift-8", "(": "shift-9", ")": "shift-0",
}

DISK_SIZE = 64 * 1024 * 1024
PART_OFFSET = 2048 * 512


class Monitor:
    def __init__(self, path):
        self.path = path
        self.sock = None

    def connect(self, timeout=15):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                sock.connect(self.path)
                sock.settimeout(10)
                self.sock = sock
                self._prompt()
                return True
            except OSError:
                time.sleep(0.2)
        return False

    def _prompt(self):
        data = b""
        while not data.endswith(b"(qemu) "):
            chunk = self.sock.recv(4096)
            if not chunk:
                break
            data += chunk
        return data

    def cmd(self, text):
        self.sock.sendall(text.encode() + b"\n")
        return self._prompt()


def mtool(args, name):
    return str(Path(args.mtools_dir) / name) if args.mtools_dir else name


def make_disk(args, path):
    """64 MB raw disk with one FAT16 partition at 1 MB holding --file."""
    sectors = DISK_SIZE // 512 - 2048
    mbr = bytearray(512)
    mbr[446:462] = struct.pack("<B3sB3sII", 0x80, b"\0\0\0", 0x06, b"\0\0\0", 2048, sectors)
    mbr[510:512] = b"\x55\xaa"
    with open(path, "wb") as disk:
        disk.write(mbr)
        disk.truncate(DISK_SIZE)
    env = dict(os.environ, MTOOLS_SKIP_CHECK="1")
    image = f"{path}@@{PART_OFFSET}"
    subprocess.run([mtool(args, "mformat"), "-i", image, "-T", str(sectors), "-h", "16", "-s", "63",
                    "-H", "2048", "-v", "PRUEBAS", "::"], env=env, check=True, capture_output=True)
    for item in args.file:
        subprocess.run([mtool(args, "mcopy"), "-i", image, "-o", str(item), "::/"],
                       env=env, check=True, capture_output=True)


def list_disk(args, path):
    env = dict(os.environ, MTOOLS_SKIP_CHECK="1")
    image = f"{path}@@{PART_OFFSET}"
    names = subprocess.run([mtool(args, "mdir"), "-i", image, "-b", "::/"], env=env,
                           capture_output=True, text=True).stdout.split()
    for name in names:
        if name.lower().endswith((".txt", ".log")):
            text = subprocess.run([mtool(args, "mtype"), "-i", image, name], env=env,
                                  capture_output=True, text=True, errors="replace").stdout
            print(f"--- C:{name[2:]}\n{text}")


def key_for(ch):
    if ch in KEYS:
        return KEYS[ch]
    if ch.isalpha():
        return f"shift-{ch.lower()}" if ch.isupper() else ch
    if ch.isdigit():
        return ch
    raise SystemExit(f"no key for {ch!r}")


def type_text(mon, text):
    for ch in text:
        mon.cmd(f"sendkey {key_for(ch)}")
        time.sleep(0.08)


def shot(mon, out, name):
    try:
        mon.cmd(f"screendump {out / name} -f png")
    except OSError:
        pass  # QEMU is gone (reset with -no-reboot)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--iso", type=Path, required=True)
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--file", type=Path, action="append", default=[], help="file copied to C:\\")
    p.add_argument("--command", action="append", default=[], help="text typed in the Run dialog")
    p.add_argument("--mtools-dir", help="directory of mformat/mcopy/mdir/mtype")
    p.add_argument("--ready-marker", action="append", default=["msports/classinst.c", "browser.c"])
    p.add_argument("--prelude", default="ret:4,ret:35",
                   help="sendkey:seconds pairs for the LiveCD wizard (Next, Run Live CD)")
    p.add_argument("--settle", type=int, default=25)
    p.add_argument("--after", type=int, default=60, help="seconds to keep running after the commands")
    p.add_argument("--timeout", type=int, default=420)
    p.add_argument("--smp", type=int, default=2)
    p.add_argument("--memory", type=int, default=2048)
    p.add_argument("--cpu", default="qemu64")
    p.add_argument("--gdb-script", type=Path)
    p.add_argument("--gdb-port", type=int, default=47231)
    p.add_argument("--boot-keys", default="",
                   help="keys for the freeldr menu, comma separated (e.g. home,down,down,ret: the third entry)")
    p.add_argument("--boot-keys-delay", type=float, default=6,
                   help="seconds after start before the boot keys, while the menu waits")
    p.add_argument("--usb-boot", action="store_true",
                   help="boot the ISO as a USB stick on an xHCI controller (as a dd-written hybrid ISO "
                        "on a real PC), not from the CD drive")
    p.add_argument("--qemu-arg", action="append", default=[],
                   help="extra QEMU argument (repeatable), e.g. --qemu-arg=-d --qemu-arg=cpu_reset")
    args = p.parse_args()

    out = args.out
    out.mkdir(parents=True, exist_ok=True)
    serial = out / "serial.log"
    monsock = out / "monitor.sock"
    disk = out / "pruebas.raw"
    for f in (serial, monsock):
        if f.exists():
            f.unlink()
    make_disk(args, disk)

    kvm = os.access("/dev/kvm", os.R_OK | os.W_OK)
    qemu = [
        "qemu-system-x86_64", "-accel", "kvm" if kvm else "tcg", "-cpu", args.cpu,
        "-M", "q35", "-m", str(args.memory), "-smp", str(args.smp),
        "-vga", "std", "-display", "none",
        "-drive", f"file={disk},format=raw,if=ide,index=0,media=disk",
        "-serial", f"file:{serial}", "-monitor", f"unix:{monsock},server,nowait",
        "-no-reboot",
    ]
    if args.usb_boot:
        # A snapshot keeps the ISO itself read-only for the guest
        qemu += ["-device", "qemu-xhci,id=xhci",
                 "-drive", f"file={args.iso},format=raw,if=none,id=usbstick,snapshot=on",
                 "-device", "usb-storage,bus=xhci.0,drive=usbstick,bootindex=0"]
    else:
        qemu += ["-cdrom", str(args.iso), "-boot", "d"]
    if args.gdb_script:
        qemu += ["-gdb", f"tcp:127.0.0.1:{args.gdb_port}"]
    qemu += args.qemu_arg
    started = time.monotonic()
    proc = subprocess.Popen(qemu, stdout=open(out / "qemu.log", "w"), stderr=subprocess.STDOUT,
                            start_new_session=True)
    mon = Monitor(str(monsock))
    if not mon.connect():
        proc.kill()
        raise SystemExit("no QEMU monitor")
    if args.boot_keys:
        if not args.usb_boot:
            # The CD boot sector waits for a key first (see the enters below)
            time.sleep(2)
            mon.cmd("sendkey ret")
            time.sleep(max(args.boot_keys_delay - 2, 0))
        else:
            time.sleep(args.boot_keys_delay)
        shot(mon, out, "00-menu.png")
        for key in args.boot_keys.split(","):
            mon.cmd(f"sendkey {key}")
            time.sleep(0.4)

    def serial_text():
        try:
            return serial.read_text(encoding="utf-8", errors="ignore")
        except OSError:
            return ""

    # With a hard disk attached the CD boot sector waits for a key; Enter in
    # the FreeLoader menu then takes the default entry.
    enters = [2.0, 4.0, 6.0, 9.0]
    ready_at = None
    status = "timeout"
    while proc.poll() is None:
        now = time.monotonic() - started
        if enters and now >= enters[0]:
            enters.pop(0)
            mon.cmd("sendkey ret")
        text = serial_text()
        if "Fatal System Error" in text:
            status = "bugcheck"
            break
        if ready_at is None and any(m in text for m in args.ready_marker):
            ready_at = now
        if ready_at is not None and now - ready_at >= args.settle:
            status = "ready"
            break
        if now > args.timeout:
            break
        time.sleep(0.5 if enters else 1)
    print(f"status: {status} after {time.monotonic() - started:.0f}s", flush=True)
    shot(mon, out, "00-desktop.png")

    if status == "ready":
        for n, item in enumerate(x for x in args.prelude.split(",") if x):
            key, _, wait = item.partition(":")
            mon.cmd(f"sendkey {key}")
            time.sleep(float(wait or 2))
            shot(mon, out, f"00-prelude-{n}.png")
        gdb = None
        for i, command in enumerate(args.command):
            mon.cmd("sendkey meta_l-r")
            time.sleep(3)
            type_text(mon, command)
            time.sleep(0.5)
            if args.gdb_script and gdb is None:
                script = out / "attach.gdb"
                script.write_text(f"set pagination off\nset confirm off\n"
                                  f"target remote 127.0.0.1:{args.gdb_port}\n" + args.gdb_script.read_text())
                gdb = subprocess.Popen(["gdb", "-q", "-batch", "-x", str(script)],
                                       stdout=open(out / "gdb.log", "w"), stderr=subprocess.STDOUT)
                time.sleep(4)
            mon.cmd("sendkey ret")
            time.sleep(8)
            shot(mon, out, f"{i + 1:02d}-after.png")
        deadline = time.monotonic() + args.after
        k = 0
        while time.monotonic() < deadline and proc.poll() is None:
            time.sleep(10)
            if "Fatal System Error" in serial_text():
                status = "bugcheck"
                break
            shot(mon, out, f"z{k:02d}.png")
            k += 1

    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
    print(f"serial log: {serial}")
    list_disk(args, disk)
    return 0 if status == "ready" else 2


if __name__ == "__main__":
    sys.exit(main())
