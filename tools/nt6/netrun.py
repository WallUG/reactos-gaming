#!/usr/bin/env python3
"""Boot the regression image with a network adapter and QEMU user networking.

``base``: installs the ISO on a new disk with the adapter present (the
installation and the OOBE, the first two boots of ``regtest.py --two-stages``)
and keeps the disk and the serial logs of both stages.

``run``: copies the base disk, replaces %WINDIR%\\bin\\nt6regtest.cmd with
``--script`` on the FAT partition (mtools), boots it with the adapter and keeps
the serial log. The script ends by printing ``NT6NET-DONE`` with dbgprint.
With tools/nt6/netcheck.cmd the log is checked: adapter driver, tcpip.sys and
afd.sys loaded, the address given by DHCP, a ping to the gateway, a DNS lookup
and the ws2_32 suites that connect to an Internet host over TCP.

``check``: checks a serial log of ``run`` again.

Without any network option QEMU adds an e1000 with user networking:
``--nic none`` passes ``-nic none``. With QEMU user networking the guest gets
10.0.2.15 by DHCP, the gateway is 10.0.2.2 and the DNS server 10.0.2.3.
"""

import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import regtest  # noqa: E402

DONE_MARKER = "NT6NET-DONE"


def net_args(model):
    if model == "none":
        return ["-nic", "none"]
    return ["-netdev", "user,id=n0", "-device", f"{model},netdev=n0"]


def qemu_command(disk, fmt, serial_sock, monitor, memory, smp, model, iso=None):
    kvm = os.access("/dev/kvm", os.R_OK | os.W_OK)
    command = [
        "qemu-system-i386",
        "-accel", "kvm" if kvm else "tcg",
        "-cpu", "host" if kvm else "qemu32",
        "-M", "pc",
        "-m", str(memory),
        "-smp", str(smp),
    ]
    if iso:
        command += ["-cdrom", str(iso), "-boot", "d"]
    command += [
        "-drive", f"file={disk},format={fmt},if=ide,index=0,media=disk",
        "-display", "none",
        "-chardev", f"socket,id=serial0,path={serial_sock},server=on,wait=off",
        "-serial", "chardev:serial0",
        "-monitor", f"unix:{monitor},server,nowait",
        "-no-reboot",
    ]
    command += net_args(model)
    return command


def boot(command, work, serial_log, timeout, done_marker=None, send_enter=False):
    serial_log.write_text("", encoding="utf-8")
    serial_sock = work / "serial.sock"
    monitor = work / "monitor.sock"
    for path in (serial_sock, monitor):
        if path.exists():
            path.unlink()
    stop = threading.Event()
    reader = threading.Thread(target=regtest.serial_reader,
                              args=(serial_sock, serial_log, stop, False, None),
                              daemon=True)
    reader.start()
    with open(work / "qemu.log", "a", encoding="utf-8") as log:
        log.write(" ".join(command) + "\n")
        log.flush()
        process = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT,
                                   start_new_session=True)
    if send_enter:
        for delay in (3, 5, 5, 5):
            if process.poll() is not None:
                break
            regtest.send_enter(str(monitor), delay)
    started = time.monotonic()
    done = False
    while process.poll() is None:
        if done_marker and done_marker in serial_log.read_text(encoding="utf-8",
                                                               errors="ignore"):
            done = True
            time.sleep(3)
            break
        if time.monotonic() - started > timeout:
            print("timeout", flush=True)
            break
        time.sleep(2)
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
    stop.set()
    reader.join(timeout=2)
    return done


def make_base(args):
    work = args.work_dir
    work.mkdir(parents=True, exist_ok=True)
    disk = work / "disk.qcow2"
    subprocess.run(["qemu-img", "create", "-f", "qcow2", str(disk), "8G"],
                   check=True, capture_output=True)
    for stage, iso in (("install", args.iso), ("oobe", None)):
        command = qemu_command(disk, "qcow2", work / "serial.sock", work / "monitor.sock",
                               args.memory, args.smp, args.nic, iso)
        boot(command, work, work / f"serial-{stage}.log", args.timeout,
             send_enter=iso is not None)
        print(f"{stage}: {work / f'serial-{stage}.log'}", flush=True)
    args.base.parent.mkdir(parents=True, exist_ok=True)
    shutil.move(str(disk), str(args.base))
    print(f"base: {args.base}")
    return 0


def partition_offset(raw):
    with open(raw, "rb") as disk:
        mbr = disk.read(512)
    if mbr[510:512] != b"\x55\xaa":
        raise SystemExit(f"{raw}: no MBR signature")
    for i in range(4):
        entry = mbr[446 + 16 * i:446 + 16 * (i + 1)]
        lba = struct.unpack_from("<I", entry, 8)[0]
        if entry[4] and lba:
            return lba * 512
    raise SystemExit(f"{raw}: no partition")


NIC_DRIVERS = {
    "e1000": "e1000.sys",
    "rtl8139": "rtl8139.sys",
}
TCP_SUITES = ("WSARecv", "ioctlsocket")


def section(text, marker):
    start = text.find(marker)
    if start < 0:
        return ""
    ends = [i for i in (text.find("NT6NET-", start + len(marker)),
                        text.find("NT6SUITE", start + len(marker))) if i >= 0]
    return text[start:min(ends) if ends else len(text)]


def check(serial_log, nic):
    text = serial_log.read_text(encoding="utf-8", errors="ignore")
    checks = []
    driver = NIC_DRIVERS.get(nic)
    if driver:
        checks.append((f"driver {driver}",
                       re.search(rf"Loading: .*\\{re.escape(driver)} ", text, re.I) is not None))
    for name in ("tcpip.sys", "afd.sys"):
        checks.append((f"driver {name}",
                       re.search(rf"Loading: .*\\{re.escape(name)} ", text, re.I) is not None))
    checks.append(("IPv4 10.0.2.15",
                   re.search(r"IPv4 Address[ .]*: 10\.0\.2\.15", text) is not None))
    checks.append(("ping 10.0.2.2",
                   "Received = 3" in section(text, "NT6NET-PING-GW")))
    lookup = section(text, "NT6NET-NSLOOKUP")
    checks.append(("DNS example.com",
                   re.search(r"Name:\s+example\.com\s+Address(es)?:\s+\d", lookup) is not None))
    summaries = {m["name"].strip(): m for m in
                 (regtest.SUMMARY_RE.match(line) for line in text.splitlines()) if m}
    for name in TCP_SUITES:
        m = summaries.get(name)
        checks.append((f"ws2_32 {name} (TCP a Internet)",
                       m is not None and int(m["total"]) > 0 and m["failures"] == "0"))
    for label, passed in checks:
        print(f"{'OK  ' if passed else 'FAIL'} {label}")
    for name, m in sorted(summaries.items()):
        print(f"     ws2_32 {name}: {m['total']} tests, {m['failures']} fallos, "
              f"{m['skipped']} skipped")
    return all(passed for _, passed in checks)


def run(args):
    work = args.work_dir
    work.mkdir(parents=True, exist_ok=True)
    raw = work / "disk.raw"
    if raw.exists():
        raw.unlink()
    subprocess.run(["qemu-img", "convert", "-O", "raw", str(args.base), str(raw)],
                   check=True)
    image = f"{raw}@@{partition_offset(raw)}"
    env = dict(os.environ, MTOOLS_SKIP_CHECK="1")
    mcopy = str(Path(args.mtools_dir) / "mcopy") if args.mtools_dir else "mcopy"
    copies = [(str(args.script), f"::/{args.windir}/bin/nt6regtest.cmd")]
    for extra in args.copy or []:
        src, dst = extra.split("=", 1)
        copies.append((src, f"::/{dst}"))
    for src, dst in copies:
        out = subprocess.run([mcopy, "-i", image, "-o", src, dst], env=env,
                             capture_output=True, text=True)
        if out.returncode:
            raise SystemExit(f"mcopy {src} {dst}: {out.stderr.strip()}")
    command = qemu_command(raw, "raw", work / "serial.sock", work / "monitor.sock",
                           args.memory, args.smp, args.nic)
    serial_log = work / "serial.log"
    done = boot(command, work, serial_log, args.timeout, done_marker=args.done_marker)
    if not args.keep_disk:
        raw.unlink()
    print(f"serial log: {serial_log}")
    print(f"finished: {done}")
    if not done:
        return 2
    return 0 if check(serial_log, args.nic) else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="mode", required=True)
    base = sub.add_parser("base")
    base.add_argument("--iso", type=Path, required=True)
    base.add_argument("--base", type=Path, required=True)
    base.add_argument("--work-dir", type=Path, required=True)
    base.add_argument("--timeout", type=int, default=900)
    run_parser = sub.add_parser("run")
    run_parser.add_argument("--base", type=Path, required=True)
    run_parser.add_argument("--work-dir", type=Path, required=True)
    run_parser.add_argument("--script", type=Path, required=True)
    run_parser.add_argument("--copy", action="append",
                            help="host=guest extra file, guest path relative to C:")
    run_parser.add_argument("--windir", default="Windows")
    run_parser.add_argument("--mtools-dir")
    run_parser.add_argument("--timeout", type=int, default=600)
    run_parser.add_argument("--keep-disk", action="store_true")
    run_parser.add_argument("--done-marker", default=DONE_MARKER)
    check_parser = sub.add_parser("check")
    check_parser.add_argument("--serial-log", type=Path, required=True)
    for sub_parser in (base, run_parser, check_parser):
        sub_parser.add_argument("--nic", default="e1000",
                                help="QEMU network device model, or none")
        sub_parser.add_argument("--memory", type=int, default=2048)
        sub_parser.add_argument("--smp", type=int, default=2)
    args = parser.parse_args()
    if args.mode == "base":
        return make_base(args)
    if args.mode == "check":
        return 0 if check(args.serial_log, args.nic) else 1
    return run(args)


if __name__ == "__main__":
    raise SystemExit(main())
