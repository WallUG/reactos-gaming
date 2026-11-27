#!/usr/bin/env python3
"""Boot a ReactOS ISO in QEMU and classify the serial log."""

import argparse
import hashlib
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

SUCCESS_MARKERS = [
    "BOOT DRIVERS LOADED",
]
USER_MARKERS = [
    "winlogon.exe",
    "services.c",
    "EventLog service",
    "sminit.c",
]
# Markers that show that the session and the service control manager are up.
SESSION_MARKERS = [
    "SMSS",
    "winlogon.exe",
    "services.c",
    "EventLog service",
]
FAILURE_MARKERS = [
    "Fatal System Error",
    "*** STOP",
    "KeBugCheck",
    "Assertion failed",
]
DEBUGGER_MARKERS = [
    "kdb:>",
]
VERSION_RE = re.compile(r"NT version\s+(\d+)\.(\d+)")


def read_text(path):
    try:
        return path.read_text(encoding="utf-8", errors="ignore")
    except OSError:
        return ""


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def send_enter(monitor_path, delay):
    time.sleep(delay)
    try:
        client = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        client.settimeout(5)
        client.connect(monitor_path)
        try:
            client.recv(4096)
        except OSError:
            pass
        client.sendall(b"sendkey ret\n")
        time.sleep(0.3)
        client.close()
    except OSError:
        pass


def use_kvm():
    try:
        return os.access("/dev/kvm", os.R_OK | os.W_OK)
    except OSError:
        return False


def classify(serial_text, timeout, expect_version, profile="boot"):
    failures = [marker for marker in FAILURE_MARKERS if marker in serial_text]
    debuggers = [marker for marker in DEBUGGER_MARKERS if marker in serial_text]
    booted = any(marker in serial_text for marker in SUCCESS_MARKERS)
    markers = SESSION_MARKERS if profile == "session" else USER_MARKERS
    userland = [marker for marker in markers if marker in serial_text]
    version_match = VERSION_RE.search(serial_text)
    version = f"{version_match.group(1)}.{version_match.group(2)}" if version_match else None

    details = {
        "failures": failures,
        "debugger": debuggers,
        "booted": booted,
        "userland": userland,
        "version": version,
    }
    if failures:
        return False, f"failure marker: {failures[0]}", details
    if debuggers:
        return False, f"debugger entered: {debuggers[0]}", details
    if not booted:
        return False, "missing kernel boot marker", details
    if not userland:
        reason = "timeout before userland markers" if timeout else "missing userland marker"
        return False, reason, details
    if expect_version:
        if version is None:
            return False, "no NT version in serial log (Debug build required)", details
        if version != expect_version:
            return False, f"expected NT version {expect_version}, got {version}", details
    return True, "booted to userland", details


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", type=Path, required=True)
    parser.add_argument("--timeout", type=int, default=150)
    parser.add_argument("--memory", type=int, default=2048)
    parser.add_argument("--smp", type=int, default=2)
    parser.add_argument("--disk-size", default="1G")
    parser.add_argument("--json-out", type=Path, default=None)
    parser.add_argument("--serial-log", type=Path, default=None)
    parser.add_argument("--work-dir", type=Path, default=None)
    parser.add_argument("--keep", action="store_true")
    parser.add_argument("--expect-nt-version", default=None)
    parser.add_argument("--profile", choices=["boot", "session"], default="boot",
                        help="boot: userland is up; session: the session manager "
                             "and the service control manager are up")
    parser.add_argument("--qemu", default="qemu-system-i386")
    args = parser.parse_args()

    if not args.iso.is_file():
        print(f"missing ISO: {args.iso}", file=sys.stderr)
        return 2
    if shutil.which(args.qemu) is None:
        print(f"qemu binary not found: {args.qemu}", file=sys.stderr)
        return 2
    if shutil.which("qemu-img") is None:
        print("qemu-img not found", file=sys.stderr)
        return 2
    if not re.fullmatch(r"[0-9]+[KMGTP]?", args.disk_size):
        print(f"invalid --disk-size: {args.disk_size}", file=sys.stderr)
        return 2
    if "," in str(args.work_dir or ""):
        print("--work-dir must not contain a comma", file=sys.stderr)
        return 2

    created_tmp = args.work_dir is None
    work_dir = args.work_dir or Path(tempfile.mkdtemp(prefix="nt6-smoke-"))
    work_dir.mkdir(parents=True, exist_ok=True)
    qemu_log = work_dir / "qemu.log"
    monitor = work_dir / "qemu-monitor.sock"
    disk = work_dir / "disk.qcow2"
    serial_log = work_dir / "serial.log"
    for path in (qemu_log, monitor, serial_log):
        try:
            path.unlink()
        except FileNotFoundError:
            pass

    result = subprocess.run(
        ["qemu-img", "create", "-f", "qcow2", str(disk), args.disk_size],
        capture_output=True,
        text=True,
        check=False,
    )
    if result.returncode != 0:
        print(f"qemu-img failed: {result.stderr.strip()}", file=sys.stderr)
        if created_tmp and not args.keep:
            shutil.rmtree(work_dir, ignore_errors=True)
        return 2

    kvm = use_kvm()
    iso_sha256 = sha256(args.iso)
    # The machine is the same one that is used for the tests on the real board:
    # q35 with an EHCI controller and a USB keyboard and mouse. The CPU is
    # qemu32 and not host, because the nested virtualization of WSL2 does not
    # expose the host CPU features and the guest does not boot with it.
    command = [
        args.qemu,
        "-accel",
        "kvm" if kvm else "tcg",
        "-cpu",
        "qemu32",
        "-M",
        "q35",
        "-m",
        str(args.memory),
        "-smp",
        str(args.smp),
        "-cdrom",
        str(args.iso),
        "-boot",
        "d",
        "-drive",
        f"file={disk},format=qcow2,if=ide,index=0,media=disk,snapshot=on",
        "-device",
        "ich9-usb-ehci1,id=usb",
        "-device",
        "usb-kbd,bus=usb.0",
        "-device",
        "usb-mouse,bus=usb.0",
        "-display",
        "none",
        "-serial",
        f"file:{serial_log}",
        "-monitor",
        f"unix:{monitor},server,nowait",
        "-no-reboot",
    ]

    started = time.monotonic()
    with qemu_log.open("w", encoding="utf-8") as log_handle:
        process = subprocess.Popen(
            command,
            stdout=log_handle,
            stderr=subprocess.STDOUT,
            start_new_session=True,
        )
    for delay in (3, 5, 5):
        if process.poll() is not None:
            break
        send_enter(str(monitor), delay)

    timeout = False
    while process.poll() is None:
        serial_text = read_text(serial_log)
        if any(marker in serial_text for marker in FAILURE_MARKERS):
            break
        if any(marker in serial_text for marker in DEBUGGER_MARKERS):
            break
        if any(marker in serial_text for marker in SUCCESS_MARKERS) and any(
            marker in serial_text for marker in USER_MARKERS
        ):
            time.sleep(3)
            break
        if time.monotonic() - started >= args.timeout:
            timeout = True
            break
        time.sleep(1)

    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)

    elapsed = round(time.monotonic() - started, 1)
    serial_text = read_text(serial_log)
    passed, reason, details = classify(serial_text, timeout, args.expect_nt_version,
                                        args.profile)
    if sha256(args.iso) != iso_sha256:
        passed = False
        reason = "the ISO changed while the smoke test was running"
    summary = {
        "passed": passed,
        "reason": reason,
        "timeout": timeout,
        "profile": args.profile,
        "elapsed_seconds": elapsed,
        "iso": str(args.iso),
        "iso_sha256": iso_sha256,
        "serial_log": str(serial_log),
        "qemu_log": str(qemu_log),
        **details,
    }
    if args.serial_log:
        args.serial_log.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(serial_log, args.serial_log)
        summary["serial_log"] = str(args.serial_log)
    if created_tmp and not args.keep:
        shutil.rmtree(work_dir, ignore_errors=True)
        if not args.serial_log:
            summary["serial_log"] = None
            summary["qemu_log"] = None
    if args.json_out:
        args.json_out.parent.mkdir(parents=True, exist_ok=True)
        args.json_out.write_text(
            json.dumps(summary, indent=2, ensure_ascii=False) + "\n",
            encoding="utf-8",
        )
    print(
        f"{'PASS' if passed else 'FAIL'}: {reason} "
        f"({elapsed}s, serial={summary['serial_log']})"
    )
    if not passed:
        print("\n".join(serial_text.splitlines()[-20:]))
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
