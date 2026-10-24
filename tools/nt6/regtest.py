#!/usr/bin/env python3
"""Run the NT6 regression suites in a headless guest and collect the results.

The image must be built with -DNT6_REGTEST=ON: the live environment then runs
the suites at start up through dbgprint, which sends their output to the kernel
debug output (the serial port). This script boots the image, waits for the
suites to finish and parses the results out of the serial log.
"""

import argparse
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

DONE_MARKER = "NT6REGTEST-DONE"
# The test framework prints one summary line per test:
#   <name>: <n> tests executed (<n> marked as todo, <n> failures), <n> skipped.
SUMMARY_RE = re.compile(
    r"^(?P<name>[^:]+):\s+(?P<total>\d+) tests executed "
    r"\((?P<todo>\d+) marked as todo, (?P<failures>\d+) failures?\), "
    r"(?P<skipped>\d+) skipped\."
)
FAIL_RE = re.compile(r"Test failed:\s*(?P<msg>.*)")
# The harness script announces every suite before launching it. The marker
# cannot start with a dash: dbgprint would parse it as an option.
MARKER_RE = re.compile(r"^NT6SUITE\s+(?P<label>.+?)\s*$")
# A test process that dies leaves an unhandled exception block behind and
# never prints its summary line.
CRASH_RE = re.compile(r"^Unhandled exception\s*$")
EXCEPTION_RE = re.compile(r"^ExceptionCode:\s*(?P<code>\S+)")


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


def run_qemu(iso, disk, serial_log, monitor, timeout, work_dir, memory=2048, smp=2,
             wait_marker=True):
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
        "-drive", f"file={disk},format=qcow2,if=ide,index=0,media=disk",
        "-display", "none",
        "-serial", f"file:{serial_log}",
        "-monitor", f"unix:{monitor},server,nowait",
        "-no-reboot",
    ]

    with open(work_dir / "qemu.log", "a", encoding="utf-8") as log:
        process = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT,
                                   start_new_session=True)

    for delay in (3, 5, 5, 5):
        if process.poll() is not None:
            break
        send_enter(str(monitor), delay)

    started = time.monotonic()
    while process.poll() is None:
        if time.monotonic() - started > timeout:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
            break
        if wait_marker and DONE_MARKER in serial_log.read_text(encoding="utf-8",
                                                               errors="ignore"):
            # The suites are done: give the guest a moment and stop it
            time.sleep(3)
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
            break
        time.sleep(2)

    return serial_log


def boot(iso, timeout, work_dir, memory=2048, smp=2, two_stages=False):
    serial_log = work_dir / "serial.log"
    monitor = work_dir / "monitor.sock"
    disk = work_dir / "disk.qcow2"

    subprocess.run(
        ["qemu-img", "create", "-f", "qcow2", str(disk), "8G"],
        check=True,
        capture_output=True,
    )

    if two_stages:
        # First stage: the installation from the ISO. The installer reboots
        # the machine at the end, and with -no-reboot QEMU exits.
        stage1 = work_dir / "serial-install.log"
        run_qemu(iso, disk, stage1, monitor, timeout, work_dir, memory, smp,
                 wait_marker=False)
        # Second stage: the installed system. On its first boot the OOBE
        # (syssetup) runs and reboots the machine at the end, so a third
        # boot is needed: that is the one where the RunOnce of the installer
        # (and with it the suites) is executed.
        stage2 = work_dir / "serial-oobe.log"
        run_qemu(None, disk, stage2, monitor, timeout, work_dir, memory, smp,
                 wait_marker=False)
        run_qemu(None, disk, serial_log, monitor, timeout, work_dir, memory, smp,
                 wait_marker=True)
        # The output of the installation and of the OOBE are kept with the
        # results
        with serial_log.open("a", encoding="utf-8") as out:
            out.write("\n===== OOBE stage =====\n")
            out.write(stage2.read_text(encoding="utf-8", errors="ignore"))
            out.write("\n===== installation stage =====\n")
            out.write(stage1.read_text(encoding="utf-8", errors="ignore"))
    else:
        run_qemu(iso, disk, serial_log, monitor, timeout, work_dir, memory, smp,
                 wait_marker=True)

    return serial_log


def parse(serial_log):
    text = serial_log.read_text(encoding="utf-8", errors="ignore")
    suites = {}
    failures = []
    launched = []
    crashes = {}
    current = None
    crash_pending = False

    for raw in text.splitlines():
        line = raw.strip()
        if not line:
            continue

        marker = MARKER_RE.match(line)
        if marker:
            current = marker.group("label").split()[-1]
            launched.append(current)
            crash_pending = False
            continue

        if CRASH_RE.match(line):
            crash_pending = True
            continue

        exception = EXCEPTION_RE.match(line)
        if exception and crash_pending:
            crashes[current] = exception.group("code")
            crash_pending = False
            continue

        match = SUMMARY_RE.match(line)
        if match:
            # A suite can print more than one summary line: the apitest
            # framework groups several test binaries under the same name. The
            # counts are accumulated so no execution is lost.
            if current is not None:
                entry = suites.setdefault(
                    current, {"checks": 0, "failures": 0, "skipped": 0})
                entry["checks"] += int(match.group("total"))
                entry["failures"] += int(match.group("failures"))
                entry["skipped"] += int(match.group("skipped"))
            continue

        fail = FAIL_RE.search(line)
        if fail:
            failures.append(f"{current or '?'}: {fail.group('msg')}")

    # A suite that was launched but produced no summary line died (or failed
    # to start). It has to be reported: otherwise the harness under-reports
    # the coverage and the baseline quietly loses the suite.
    missing = []
    for name in launched:
        if name in suites:
            continue
        code = crashes.get(name)
        if code:
            failures.append(
                f"{name}: el proceso de test termino con una excepcion no "
                f"controlada ({code}) y no produjo resumen"
            )
        else:
            failures.append(f"{name}: se lanzo pero no produjo resumen")
        if name not in missing:
            missing.append(name)

    return {
        "finished": DONE_MARKER in text,
        "suites": suites,
        "failures": failures,
        "launched": len(launched),
        "missing": missing,
        "crashed": sorted(name for name in crashes if name not in suites),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", type=Path, required=True)
    parser.add_argument("--timeout", type=int, default=300)
    parser.add_argument("--json", type=Path, default=None)
    parser.add_argument("--serial-log", type=Path, default=None)
    parser.add_argument("--work-dir", type=Path, default=None)
    parser.add_argument("--two-stages", action="store_true",
                        help="The ISO installs the system and reboots: the suites "
                             "run on the installed system")
    args = parser.parse_args()

    if not args.iso.is_file():
        print(f"missing ISO: {args.iso}", file=sys.stderr)
        return 2
    if shutil.which("qemu-system-i386") is None:
        print("qemu-system-i386 not found", file=sys.stderr)
        return 2

    created = args.work_dir is None
    work_dir = args.work_dir or Path(tempfile.mkdtemp(prefix="nt6-regtest-"))
    work_dir.mkdir(parents=True, exist_ok=True)

    serial_log = boot(args.iso, args.timeout, work_dir,
                      two_stages=args.two_stages)
    result = parse(serial_log)
    result["serial_log"] = str(serial_log)

    if args.serial_log:
        args.serial_log.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(serial_log, args.serial_log)
        result["serial_log"] = str(args.serial_log)

    if args.json:
        args.json.parent.mkdir(parents=True, exist_ok=True)
        args.json.write_text(json.dumps(result, indent=2, ensure_ascii=False) + "\n",
                             encoding="utf-8")

    total = sum(s["checks"] for s in result["suites"].values())
    failed = sum(s["failures"] for s in result["suites"].values())
    incomplete = len(result["missing"])
    print(f"terminado   : {result['finished']}")
    print(f"suites      : {len(result['suites'])} de {result['launched']} lanzadas")
    print(f"tests       : {total}")
    print(f"fallos      : {failed}")
    if incomplete:
        print(f"sin resumen : {', '.join(result['missing'])}")
    for line in result["failures"][:20]:
        print(f"  {line}")

    if created:
        shutil.rmtree(work_dir, ignore_errors=True)

    if not result["finished"]:
        return 2
    return 1 if failed or incomplete else 0


if __name__ == "__main__":
    raise SystemExit(main())
