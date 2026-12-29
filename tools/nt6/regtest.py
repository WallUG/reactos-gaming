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
import threading
import time
from pathlib import Path

DONE_MARKER = "NT6REGTEST-DONE"
# A guest that stops talking for this long while the suites are still running
# is stuck, not busy. The usual cause is an apitest waiting for a service whose
# thread died after a heap corruption.
STALL_TIMEOUT = 300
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
# The kernel debugger prompt. When the guest stops there, the serial port is
# the only way out: the prompt offers "break repeatedly, break Once, Ignore,
# terminate Process or terminate Thread (boipt)", and "i" is Ignore.
KDB_PROMPT = "kdb:>"
KDB_IGNORE = b"i\n"
# When the debugger is asked for a stack trace, the "boipt" prompt is answered
# with "o" (break once), the following prompt with "bt" (print the stack) and
# the last one with "g" (go). The cycle restarts on the next break.
KDB_STACK_ANSWERS = (b"o\n", b"bt\n", b"g\n")
# The debugger also stops at the pager of a long output (a stack trace, for
# instance) and asks for a single key: "--- Press q to abort, any other key to
# continue ---". The guest waits there forever if nobody answers, and the whole
# run is lost, so any key other than "q" is sent. The newline that goes with it
# leaves an empty command behind instead of half a command.
PAGER_PROMPT = "Press q to abort"
PAGER_ANSWER = b"r\n"
# A guest tool can queue debugger commands by printing lines that start with
# this marker; they are sent one per prompt, before any other answer.
KDB_COMMAND_MARKER = "NT6KDB-CMD "


class SuiteTracker:
    """Follows the suite that is running and how long each one takes.

    The reader thread sees the serial output while it is being written, so it
    can tell when a suite starts (the marker) and when it is over (its summary
    line). The main thread uses it to stop a guest whose suite never ends.
    """

    def __init__(self):
        # A reentrant lock: finish_current() calls finish() with the lock
        # already taken.
        self.lock = threading.RLock()
        self.current = None
        self.started = 0.0
        self.durations = {}
        self.buffer = ""

    def start(self, name):
        with self.lock:
            self.current = name
            self.started = time.monotonic()

    def finish(self, name):
        with self.lock:
            if self.current != name:
                return
            elapsed = time.monotonic() - self.started
            # A suite can print more than one summary line (the framework
            # groups several binaries under the same name): the first one is
            # the moment the suite is done.
            if name not in self.durations:
                self.durations[name] = elapsed
            self.current = None
            self.started = 0.0

    def running(self):
        """The suite that is running and the seconds it has been running."""
        with self.lock:
            if not self.current or not self.started:
                return None, 0.0
            return self.current, time.monotonic() - self.started

    def feed(self, text):
        """Read the serial output. The lines can arrive in pieces."""
        with self.lock:
            self.buffer += text
            lines = self.buffer.split("\n")
            self.buffer = lines.pop()
        for line in lines:
            line = line.strip()
            if not line:
                continue
            marker = MARKER_RE.match(line)
            if marker:
                self.start(marker.group("label").split()[-1])
            elif SUMMARY_RE.match(line):
                self.finish_current()

    def finish_current(self):
        with self.lock:
            if self.current:
                self.finish(self.current)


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


def serial_reader(path, serial_log, stop, kdb_stack=False, tracker=None):
    """Copy the guest serial output to the log and answer the debugger.

    The serial port is a socket instead of a plain file so that the kernel
    debugger can be told to carry on. Without this, a guest that stops at the
    "kdb:>" prompt stays there forever and the whole run is lost.

    The answer is repeated: the debugger flushes its input buffer right after
    printing the prompt (KdpFlushTerminalInput in ntoskrnl/kd/kdprompt.c), so
    an answer that arrives too early is discarded and has to be sent again.

    With kdb_stack the debugger is asked for the stack of the faulting
    context before the guest is resumed.

    The pager of the debugger ("Press q to abort") is answered as well: it
    waits for a single key and the guest never comes back from it on its own.
    """
    pending = ""
    queued = []
    partial = ""
    at_prompt = False
    last_prompt = 0.0
    answer = KDB_IGNORE
    prompt_index = 0
    try:
        with open(serial_log, "w", encoding="utf-8", errors="ignore") as out:
            while not stop.is_set():
                try:
                    client = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                    client.settimeout(5)
                    client.connect(str(path))
                except OSError:
                    time.sleep(0.2)
                    continue
                with client:
                    client.settimeout(1.0)
                    while not stop.is_set():
                        try:
                            data = client.recv(4096)
                        except socket.timeout:
                            data = None
                        except OSError:
                            break
                        if data is not None:
                            if not data:
                                break
                            text = data.decode("utf-8", errors="ignore")
                            out.write(text)
                            out.flush()
                            if tracker is not None:
                                tracker.feed(text)
                            partial += text
                            while "\n" in partial:
                                line, partial = partial.split("\n", 1)
                                index = line.find(KDB_COMMAND_MARKER)
                                if index >= 0:
                                    queued.append(line[index + len(KDB_COMMAND_MARKER):].strip().encode() + b"\n")
                            partial = partial[-4096:]
                            pending = (pending + text)[-8192:]
                            if KDB_PROMPT in pending:
                                pending_before = pending
                                pending = ""
                                at_prompt = True
                                last_prompt = time.monotonic()
                                if queued and "(boipt)" not in pending_before:
                                    answer = queued.pop(0)
                                elif kdb_stack:
                                    answer = KDB_STACK_ANSWERS[prompt_index % len(KDB_STACK_ANSWERS)]
                                    prompt_index += 1
                                else:
                                    answer = KDB_IGNORE
                                try:
                                    client.sendall(answer)
                                except OSError:
                                    pass
                            elif PAGER_PROMPT in pending:
                                pending = ""
                                at_prompt = True
                                last_prompt = time.monotonic()
                                answer = PAGER_ANSWER
                                try:
                                    client.sendall(answer)
                                except OSError:
                                    pass
                            elif at_prompt:
                                # The guest keeps talking: it is not waiting
                                # for an answer any more
                                at_prompt = False
                        elif at_prompt and time.monotonic() - last_prompt >= 2.0:
                            # Nothing came back: the answer was flushed, so
                            # send it again
                            at_prompt = False
                            last_prompt = time.monotonic()
                            try:
                                client.sendall(answer)
                            except OSError:
                                pass
    except OSError:
        pass


SOUND_CARDS = {
    "ac97": ["-audiodev", "none,id=snd0", "-device", "AC97,audiodev=snd0"],
    "none": [],
}
SOUND_CARD = "ac97"


def run_qemu(iso, disk, serial_log, monitor, timeout, work_dir, memory=2048, smp=2,
             wait_marker=True, kdb_stack=False, tracker=None, suite_timeout=0):
    kvm = os.access("/dev/kvm", os.R_OK | os.W_OK)
    serial_sock = work_dir / "serial.sock"
    if serial_sock.exists():
        serial_sock.unlink()
    command = [
        "qemu-system-i386",
        # The same machine that is used for the tests on the real board: q35
        # with an EHCI controller. The CPU is qemu32 and not host, because the
        # nested virtualization of WSL2 does not expose the host CPU features
        # and the guest does not boot with them.
        "-accel", "kvm" if kvm else "tcg",
        "-cpu", "qemu32",
        "-M", "q35",
        "-m", str(memory),
        "-smp", str(smp),
    ]
    if iso:
        command += ["-cdrom", str(iso), "-boot", "d"]
    command += [
        "-drive", f"file={disk},format=qcow2,if=ide,index=0,media=disk",
        "-device", "ich9-usb-ehci1,id=usb",
        "-device", "usb-kbd,bus=usb.0",
        "-device", "usb-mouse,bus=usb.0",
        "-display", "none",
        "-chardev", f"socket,id=serial0,path={serial_sock},server=on,wait=off",
        "-serial", "chardev:serial0",
        "-monitor", f"unix:{monitor},server,nowait",
        "-no-reboot",
    ]
    command += SOUND_CARDS[SOUND_CARD]

    stop = threading.Event()
    reader = threading.Thread(target=serial_reader,
                              args=(serial_sock, serial_log, stop, kdb_stack, tracker),
                              daemon=True)
    reader.start()

    with open(work_dir / "qemu.log", "a", encoding="utf-8") as log:
        process = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT,
                                   start_new_session=True)

    for delay in (3, 5, 5, 5):
        if process.poll() is not None:
            break
        send_enter(str(monitor), delay)

    started = time.monotonic()
    last_size = -1
    last_growth = started
    while process.poll() is None:
        if suite_timeout and tracker is not None:
            name, elapsed = tracker.running()
            if name and elapsed > suite_timeout:
                # The suite is not going to end: stop the guest instead of
                # waiting for the whole timeout with the rest of the suites
                # unrun.
                print(f"la suite {name} lleva {elapsed:.0f}s sin terminar: "
                      f"se para el guest", flush=True)
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                break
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
        try:
            size = serial_log.stat().st_size
        except OSError:
            size = 0
        if size != last_size:
            last_size = size
            last_growth = time.monotonic()
        elif wait_marker and time.monotonic() - last_growth > STALL_TIMEOUT:
            # The guest is not saying anything any more: it is stuck (the
            # usual cause is a test that waits for a service whose thread
            # died). Stop it instead of waiting for the whole timeout.
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
            break
        time.sleep(2)

    stop.set()
    reader.join(timeout=2)

    return serial_log


def boot(iso, timeout, work_dir, memory=2048, smp=2, two_stages=False,
         kdb_stack=False, tracker=None, suite_timeout=0):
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
                 wait_marker=False, kdb_stack=kdb_stack, tracker=tracker,
                 suite_timeout=0)
        # Second stage: the installed system. On its first boot the OOBE
        # (syssetup) runs and reboots the machine at the end, so a third
        # boot is needed: that is the one where the RunOnce of the installer
        # (and with it the suites) is executed.
        stage2 = work_dir / "serial-oobe.log"
        run_qemu(None, disk, stage2, monitor, timeout, work_dir, memory, smp,
                 wait_marker=False, kdb_stack=kdb_stack, tracker=tracker,
                 suite_timeout=0)
        run_qemu(None, disk, serial_log, monitor, timeout, work_dir, memory, smp,
                 wait_marker=True, kdb_stack=kdb_stack, tracker=tracker,
                 suite_timeout=suite_timeout)
        # The output of the installation and of the OOBE are kept with the
        # results
        with serial_log.open("a", encoding="utf-8") as out:
            out.write("\n===== OOBE stage =====\n")
            out.write(stage2.read_text(encoding="utf-8", errors="ignore"))
            out.write("\n===== installation stage =====\n")
            out.write(stage1.read_text(encoding="utf-8", errors="ignore"))
    else:
        run_qemu(iso, disk, serial_log, monitor, timeout, work_dir, memory, smp,
                 wait_marker=True, kdb_stack=kdb_stack, tracker=tracker,
                 suite_timeout=suite_timeout)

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
    parser.add_argument("--kdb-stack", action="store_true",
                        help="Print the stack of the context that breaks into the "
                             "debugger before resuming the guest")
    parser.add_argument("--suite-timeout", type=int, default=240,
                        help="Seconds a suite may take before the guest is "
                             "stopped (0: no limit). It has to be bigger than "
                             "the timeout of dbgprint in the launcher script, "
                             "so that the script can go on by itself")
    parser.add_argument("--sound-card", choices=sorted(SOUND_CARDS), default="ac97",
                        help="Emulated sound card of the guest (the audio goes "
                             "to the none backend of QEMU)")
    args = parser.parse_args()

    global SOUND_CARD
    SOUND_CARD = args.sound_card

    if not args.iso.is_file():
        print(f"missing ISO: {args.iso}", file=sys.stderr)
        return 2
    if shutil.which("qemu-system-i386") is None:
        print("qemu-system-i386 not found", file=sys.stderr)
        return 2

    created = args.work_dir is None
    work_dir = args.work_dir or Path(tempfile.mkdtemp(prefix="nt6-regtest-"))
    work_dir.mkdir(parents=True, exist_ok=True)

    tracker = SuiteTracker()
    serial_log = boot(args.iso, args.timeout, work_dir,
                      two_stages=args.two_stages, kdb_stack=args.kdb_stack,
                      tracker=tracker, suite_timeout=args.suite_timeout)
    result = parse(serial_log)
    result["serial_log"] = str(serial_log)
    result["suite_durations"] = {name: round(value, 1)
                                 for name, value in tracker.durations.items()}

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
    slowest = sorted(tracker.durations.items(), key=lambda item: -item[1])[:5]
    if slowest:
        print("mas lentas  : " +
              ", ".join(f"{name} {value:.0f}s" for name, value in slowest))
    for line in result["failures"][:20]:
        print(f"  {line}")

    if created:
        shutil.rmtree(work_dir, ignore_errors=True)

    if not result["finished"]:
        return 2
    return 1 if failed or incomplete else 0


if __name__ == "__main__":
    raise SystemExit(main())
