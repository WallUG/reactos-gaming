#!/usr/bin/env python3
"""Run a third-party application on the installed regression image.

The installed system of the regression image (bootcdregtest.iso, built with
-DNT6_REGTEST=ON) starts %WINDIR%\\bin\\nt6regtest.cmd from the Run key on
every boot. This tool:

1. ``base``: installs the ISO on a new disk (installation + OOBE, the first two
   boots of ``regtest.py --two-stages``) and keeps it as the base disk.
2. ``run``: copies the base disk, writes the files of ``--app-dir`` to
   ``C:\\nt6app`` and replaces nt6regtest.cmd by ``--script`` directly on the
   FAT partition (mtools, no root needed), boots it and keeps the serial log
   and the screenshots (QEMU monitor ``screendump``).

The script ends by printing ``NT6APP-DONE`` (or ``--done-marker``) with
dbgprint; the guest is stopped when the marker shows up in the serial log or
when the timeout ends.
"""

import argparse
import os
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import regtest  # noqa: E402

DONE_MARKER = "NT6APP-DONE"


def mtools_bin(name, mtools_dir):
    if mtools_dir:
        return str(Path(mtools_dir) / name)
    return name


def partition_offset(raw):
    with open(raw, "rb") as disk:
        mbr = disk.read(512)
    if mbr[510:512] != b"\x55\xaa":
        raise SystemExit(f"{raw}: no MBR signature")
    for i in range(4):
        entry = mbr[446 + 16 * i:446 + 16 * (i + 1)]
        ptype = entry[4]
        lba = struct.unpack_from("<I", entry, 8)[0]
        if ptype and lba:
            return ptype, lba * 512
    raise SystemExit(f"{raw}: no partition")


def monitor_command(path, command):
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as sock:
            sock.settimeout(5)
            sock.connect(str(path))
            time.sleep(0.2)
            sock.sendall(command.encode() + b"\n")
            time.sleep(0.5)
    except OSError:
        pass


def qemu_command(disk, fmt, serial_sock, monitor, memory, smp, iso=None, output=None, cpu="qemu32", extra_disk=None):
    kvm = os.access("/dev/kvm", os.R_OK | os.W_OK)
    command = [
        "qemu-system-i386",
        # The same machine that is used for the tests on the real board: q35
        # with an EHCI controller. The CPU is qemu32 and not host, because the
        # nested virtualization of WSL2 does not expose the host CPU features
        # and the guest does not boot with them.
        "-accel", "kvm" if kvm else "tcg",
        "-cpu", cpu,
        "-M", "q35",
        "-m", str(memory),
        "-smp", str(smp),
    ]
    if iso:
        command += ["-cdrom", str(iso), "-boot", "d"]
    command += [
        "-drive", f"file={disk},format={fmt},if=ide,index=0,media=disk",
        # q35 defaults to e1000e (PCI\VEN_8086&DEV_10D3), which has no ReactOS
        # driver. Use e1000 (DEV_100E, nete1000.inf) so the guest has network
        # access and does not pop up the New Hardware Wizard.
        "-nic", "user,model=e1000",
        "-device", "ich9-usb-ehci1,id=usb",
        "-device", "usb-kbd,bus=usb.0",
        "-device", "usb-mouse,bus=usb.0",
    ]
    if output:
        command += ["-drive", f"file={output},format=raw,if=ide,index=1,media=disk"]
    if extra_disk:
        # Segundo disco crudo (p. ej. un volumen Btrfs formateado en el host)
        command += ["-drive", f"file={extra_disk},format=raw,if=ide,index=2,media=disk"]
    command += [
        "-display", "none",
        "-chardev", f"socket,id=serial0,path={serial_sock},server=on,wait=off",
        "-serial", "chardev:serial0",
        "-monitor", f"unix:{monitor},server,nowait",
        "-no-reboot",
    ]
    return command


def make_base(args):
    work = args.work_dir
    work.mkdir(parents=True, exist_ok=True)
    disk = work / "disk.qcow2"
    subprocess.run(["qemu-img", "create", "-f", "qcow2", str(disk), "8G"],
                   check=True, capture_output=True)
    monitor = work / "monitor.sock"
    stage1 = work / "serial-install.log"
    regtest.run_qemu(args.iso, disk, stage1, monitor, args.timeout, work,
                     wait_marker=False)
    stage2 = work / "serial-oobe.log"
    regtest.run_qemu(None, disk, stage2, monitor, args.timeout, work,
                     wait_marker=False)
    args.base.parent.mkdir(parents=True, exist_ok=True)
    shutil.move(str(disk), str(args.base))
    print(f"base: {args.base}")
    return 0


OUTPUT_SIZE = 64 * 1024 * 1024
OUTPUT_OFFSET = 2048 * 512


def base_cache(base):
    base = Path(base).resolve()
    cache = base.with_suffix(".raw")
    if not cache.exists() or cache.stat().st_mtime < base.stat().st_mtime:
        print(f"creando la cache del disco base {cache} (solo la primera vez)", flush=True)
        tmp = cache.with_suffix(".raw.tmp")
        subprocess.run(["qemu-img", "convert", "-O", "raw", str(base), str(tmp)], check=True)
        tmp.rename(cache)
    return cache


def make_overlay(backing, disk):
    if disk.exists():
        disk.unlink()
    subprocess.run(["qemu-img", "create", "-q", "-f", "qcow2", "-F", "raw",
                    "-b", str(backing), str(disk)], check=True)


def make_output_disk(path, mtools_dir, env):
    import struct
    sectors = OUTPUT_SIZE // 512 - 2048
    mbr = bytearray(512)
    mbr[446:462] = struct.pack("<B3sB3sII", 0x80, b"\0\0\0", 0x06, b"\0\0\0", 2048, sectors)
    mbr[510:512] = b"\x55\xaa"
    with open(path, "wb") as disk:
        disk.write(mbr)
        disk.truncate(OUTPUT_SIZE)
    image = f"{path}@@{OUTPUT_OFFSET}"
    subprocess.run([mtools_bin("mformat", mtools_dir), "-i", image, "-T", str(sectors),
                    "-h", "16", "-s", "63", "-H", "2048", "-v", "SALIDA", "::"],
                   env=env, check=True, capture_output=True)
    marker = Path(path).with_suffix(".marca")
    marker.write_text("salida nt6\r\n")
    subprocess.run([mtools_bin("mcopy", mtools_dir), "-i", image, str(marker), "::/salida.txt"],
                   env=env, check=True, capture_output=True)
    marker.unlink()


def run_app(args):
    work = args.work_dir
    work.mkdir(parents=True, exist_ok=True)
    stale = work / "disk.raw"
    if stale.exists():
        stale.unlink()
    raw = base_cache(args.base)
    if args.copy:
        private = work / "base-inyectada.raw"
        subprocess.run(["cp", "--sparse=always", str(raw), str(private)], check=True)
        raw = private
    disk = work / "disk.qcow2"
    ptype, offset = partition_offset(raw)
    print(f"partition type 0x{ptype:02x} at offset {offset}")
    image = f"{raw}@@{offset}"
    env = dict(os.environ, MTOOLS_SKIP_CHECK="1")

    def mt(*cmd):
        out = subprocess.run([mtools_bin(cmd[0], args.mtools_dir), "-i", image, *cmd[1:]],
                             env=env, capture_output=True, text=True)
        if out.returncode:
            raise SystemExit(f"{' '.join(cmd)}: {out.stderr.strip()}")
        return out.stdout

    windir = args.windir
    if args.app_dir:
        probe = subprocess.run([mtools_bin("mdir", args.mtools_dir), "-i", image, "-b", "::/nt6app"],
                               env=env, capture_output=True, text=True)
        if probe.returncode:
            mt("mmd", "::/nt6app")
        for item in sorted(Path(args.app_dir).iterdir()):
            mt("mcopy", "-s", "-o", str(item), "::/nt6app/")
        print(mt("mdir", "-/", "::/nt6app"))
    mt("mcopy", "-o", str(args.script), f"::/{windir}/bin/nt6regtest.cmd")
    for extra in args.copy or []:
        src, dst = extra.split("=", 1)
        subprocess.run([mtools_bin("mattrib", args.mtools_dir), "-i", image, "-r", f"::/{dst}"],
                       env=env, capture_output=True)
        mt("mcopy", "-o", src, f"::/{dst}")
    make_overlay(raw, disk)
    output = work / "salida.raw"
    make_output_disk(output, args.mtools_dir, env)

    serial_log = work / "serial.log"
    serial_log.write_text("", encoding="utf-8")
    serial_sock = work / "serial.sock"
    monitor = work / "monitor.sock"
    for path in (serial_sock, monitor):
        if path.exists():
            path.unlink()
    stop = threading.Event()
    reader = threading.Thread(target=regtest.serial_reader,
                              args=(serial_sock, serial_log, stop, os.environ.get("NT6_KDB_STACK") == "1", None),
                              daemon=True)
    reader.start()
    with open(work / "qemu.log", "a", encoding="utf-8") as log:
        process = subprocess.Popen(
            qemu_command(disk, "qcow2", serial_sock, monitor, args.memory, args.smp, output=output, cpu=args.cpu, extra_disk=args.extra_disk),
            stdout=log, stderr=subprocess.STDOUT, start_new_session=True)

    started = time.monotonic()
    shots = 0
    next_shot = started + args.shot_every
    done_at = None
    while process.poll() is None:
        now = time.monotonic()
        text = serial_log.read_text(encoding="utf-8", errors="ignore")
        if done_at is None and args.done_marker in text:
            done_at = now
        if now >= next_shot or (done_at and now - done_at > 1 and shots >= 0):
            monitor_command(monitor, f"screendump {work / f'shot-{shots:02d}.png'} -f png")
            shots += 1
            next_shot = now + args.shot_every
        if done_at and now - done_at > 3:
            break
        if now - started > args.timeout:
            print("timeout", flush=True)
            break
        time.sleep(1)
    monitor_command(monitor, f"screendump {work / 'shot-final.png'} -f png")
    process.terminate()
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        process.kill()
    stop.set()
    reader.join(timeout=2)
    if not args.keep_disk:
        disk.unlink()
    print(f"serial log: {serial_log}")
    print(f"finished: {done_at is not None}")
    return 0 if done_at is not None else 2


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="mode", required=True)
    base = sub.add_parser("base")
    base.add_argument("--iso", type=Path, required=True)
    base.add_argument("--base", type=Path, required=True)
    base.add_argument("--work-dir", type=Path, required=True)
    base.add_argument("--timeout", type=int, default=900)
    run = sub.add_parser("run")
    run.add_argument("--base", type=Path, required=True)
    run.add_argument("--work-dir", type=Path, required=True)
    run.add_argument("--script", type=Path, required=True)
    run.add_argument("--app-dir", type=Path)
    run.add_argument("--copy", action="append",
                     help="host=guest extra file, guest path relative to C:")
    run.add_argument("--windir", default="ReactOS")
    run.add_argument("--mtools-dir")
    run.add_argument("--timeout", type=int, default=600)
    run.add_argument("--shot-every", type=int, default=60)
    run.add_argument("--memory", type=int, default=2048)
    run.add_argument("--smp", type=int, default=2)
    run.add_argument("--extra-disk", type=Path, default=None,
                     help="imagen raw adicional que se conecta como tercer disco IDE")
    run.add_argument("--cpu", default="qemu32")
    run.add_argument("--keep-disk", action="store_true")
    run.add_argument("--done-marker", default=DONE_MARKER)
    args = parser.parse_args()
    if args.mode == "base":
        return make_base(args)
    return run_app(args)


if __name__ == "__main__":
    raise SystemExit(main())
