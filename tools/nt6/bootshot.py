#!/usr/bin/env python3
"""Boot a ReactOS ISO in QEMU (same machine as smoke.py) and take periodic screenshots.

Writes <out>/shot-<seconds>.png every --interval seconds and <out>/timeline.json with
the elapsed time of every screenshot and of the first appearance of each serial marker.
"""

import argparse
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from PIL import Image

MARKERS = [
    "BOOT DRIVERS LOADED",
    "sminit.c",
    "SMSS",
    "services.c",
    "winlogon.exe",
    "EventLog service",
    "userinit",
]
USER_MARKERS = ["winlogon.exe", "services.c", "EventLog service", "sminit.c"]


class Monitor:
    def __init__(self, path):
        self.path = path
        self.sock = None

    def connect(self, timeout=10):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                sock.connect(self.path)
                sock.settimeout(5)
                self.sock = sock
                self._read_prompt()
                return True
            except OSError:
                time.sleep(0.1)
        return False

    def _read_prompt(self):
        data = b""
        while not data.endswith(b"(qemu) "):
            chunk = self.sock.recv(4096)
            if not chunk:
                break
            data += chunk
        return data

    def command(self, text):
        self.sock.sendall(text.encode() + b"\n")
        return self._read_prompt()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--interval", type=float, default=1.0)
    parser.add_argument("--timeout", type=int, default=240)
    parser.add_argument("--after-user", type=float, default=20.0,
                        help="seconds to keep capturing after the userland markers")
    parser.add_argument("--memory", type=int, default=2048)
    parser.add_argument("--smp", type=int, default=2)
    parser.add_argument("--menu-keys", default="",
                        help="comma separated QEMU sendkey names typed in the boot menu "
                             "before the first Enter (e.g. home,down)")
    parser.add_argument("--qemu", default="qemu-system-i386")
    args = parser.parse_args()

    if not args.iso.is_file():
        print(f"missing ISO: {args.iso}", file=sys.stderr)
        return 2
    args.out.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="nt6-bootshot-"))
    monitor_path = work / "mon.sock"
    serial_log = args.out / "serial.log"
    disk = work / "disk.qcow2"
    subprocess.run(["qemu-img", "create", "-f", "qcow2", str(disk), "1G"],
                   check=True, capture_output=True)
    kvm = os.access("/dev/kvm", os.R_OK | os.W_OK)
    command = [
        args.qemu, "-accel", "kvm" if kvm else "tcg", "-cpu", "host" if kvm else "qemu32",
        "-M", "pc", "-m", str(args.memory), "-smp", str(args.smp),
        "-cdrom", str(args.iso), "-boot", "d",
        "-drive", f"file={disk},format=qcow2,if=ide,index=0,media=disk,snapshot=on",
        "-display", "none", "-serial", f"file:{serial_log}",
        "-monitor", f"unix:{monitor_path},server,nowait", "-no-reboot",
    ]
    started = time.monotonic()
    process = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT,
                               start_new_session=True)
    mon = Monitor(str(monitor_path))
    if not mon.connect():
        process.kill()
        print("could not connect to the QEMU monitor", file=sys.stderr)
        return 2

    keys = [k for k in args.menu_keys.split(",") if k]
    enters = [3.0, 8.0, 13.0]
    shots = []
    first_seen = {}
    user_at = None
    next_shot = 0.0
    ppm = work / "screen.ppm"
    while process.poll() is None:
        now = time.monotonic() - started
        if keys and now >= 3.0:
            mon.command(f"sendkey {keys.pop(0)}")
            time.sleep(0.2)
            continue
        if enters and now >= enters[0]:
            enters.pop(0)
            mon.command("sendkey ret")
        if now >= next_shot:
            try:
                mon.command(f"screendump {ppm}")
                image = Image.open(ppm)
                name = f"shot-{now:06.1f}.png"
                image.save(args.out / name)
                shots.append({"t": round(now, 1), "file": name, "size": list(image.size)})
            except (OSError, ValueError):
                pass
            next_shot += args.interval
        try:
            serial_text = serial_log.read_text(encoding="utf-8", errors="ignore")
        except OSError:
            serial_text = ""
        for marker in MARKERS:
            if marker not in first_seen and marker in serial_text:
                first_seen[marker] = round(now, 1)
        if user_at is None and "BOOT DRIVERS LOADED" in first_seen and any(
                m in first_seen for m in USER_MARKERS):
            user_at = round(now, 1)
        if user_at is not None and now - user_at >= args.after_user:
            break
        if now >= args.timeout:
            break
        time.sleep(0.05)

    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
    shutil.rmtree(work, ignore_errors=True)
    timeline = {"iso": str(args.iso), "userland_at": user_at, "markers": first_seen,
                "shots": shots}
    (args.out / "timeline.json").write_text(json.dumps(timeline, indent=2) + "\n")
    print(json.dumps({"userland_at": user_at, "markers": first_seen,
                      "shots": len(shots)}, indent=2))
    return 0 if user_at is not None else 1


if __name__ == "__main__":
    sys.exit(main())
