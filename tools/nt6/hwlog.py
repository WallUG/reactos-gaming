#!/usr/bin/env python3
"""Analyse a serial log captured from a real machine.

The harness of tools/nt6/regtest.py reads the serial port of the guest under
QEMU, but on the real machine the serial console belongs to the user: MobaXterm
(or any other terminal) writes the log to a file and the user copies it here.

This script reads that file and prints what matters for the NT 6.0 work:

  - the boot: the version, the markers and the time it took to reach userland;
  - the suites of the regression: which ones ran, their summary and their
    failures;
  - the crashes: unhandled exceptions and their exception codes;
  - the trouble of the kernel: asserts, bugchecks and timeouts;
  - the evidence of the graphics work: the WDDM, D3DKMT and common-controls
    lines (the versioned class names, for instance).

Usage:
    python3 tools/nt6/hwlog.py <serial.log> [--json <report.json>] [--tail N]
"""

import argparse
import json
import re
import sys

SUMMARY_RE = re.compile(
    r"^(?P<name>[^:]+):\s+(?P<total>\d+) tests executed "
    r"\((?P<todo>\d+) marked as todo, (?P<failures>\d+) failures?\), "
    r"(?P<skipped>\d+) skipped\."
)
FAIL_RE = re.compile(r"^Test failed:\s*(?P<msg>.*)")
MARKER_RE = re.compile(r"^NT6SUITE\s+(?P<label>.+?)\s*$")
CRASH_RE = re.compile(r"^Unhandled exception\s*$")
EXCEPTION_RE = re.compile(r"^ExceptionCode:\s*(?P<code>\S+)")

# The lines that say that something went wrong inside the kernel.
KERNEL_TROUBLE = (
    "ASSERT",
    "BUGCHECK",
    "KeBugCheckEx",
    "PANIC",
    "*** Fatal",
    "KDBG:",
    "TIMEOUT",
    "Timeout",
    "deadlock",
    "Deadlock",
)

# The lines that carry the evidence of the graphics work and of the activation
# context.
GRAPHICS = (
    "dxgkrnl",
    "Dxgk",
    "D3DKMT",
    "d3dkm",
    "wddm",
    "WDDM",
    "dxg",
    "vulkan",
    "Vulkan",
    "vkd3d",
    "d3d9",
    "D3D9",
    "wined3d",
    "comctl32",
    "6.0.2600.2982",
    "MSCommonControls",
)

# The markers that say that the system is alive.
BOOT_MARKERS = (
    "SMSS",
    "winlogon.exe",
    "sminit.c",
    "EventLog service",
    "services.c",
)


def read_lines(path):
    """The serial log is a text file, but it comes from a terminal: it may
    have carriage returns and NUL bytes in it."""
    with open(path, "rb") as handle:
        data = handle.read()
    data = data.replace(b"\x00", b"")
    text = data.decode("utf-8", errors="replace")
    return text.replace("\r\n", "\n").replace("\r", "\n").split("\n")


def analyse(lines):
    suites = []
    failures = []
    crashes = []
    kernel = []
    graphics = []
    markers = []
    current = None

    for index, raw in enumerate(lines):
        line = raw.rstrip()
        if not line:
            continue

        marker = MARKER_RE.match(line)
        if marker:
            current = {"name": marker.group("label"), "summary": None, "failures": []}
            suites.append(current)
            continue

        summary = SUMMARY_RE.match(line)
        if summary:
            entry = {
                "name": summary.group("name").strip(),
                "total": int(summary.group("total")),
                "todo": int(summary.group("todo")),
                "failures": int(summary.group("failures")),
                "skipped": int(summary.group("skipped")),
            }
            if current is not None and current["summary"] is None:
                current["summary"] = entry
            else:
                suites.append({"name": entry["name"], "summary": entry, "failures": []})
            continue

        fail = FAIL_RE.match(line)
        if fail:
            message = fail.group("msg").strip()
            failures.append({"suite": current["name"] if current else None, "message": message})
            if current is not None:
                current["failures"].append(message)
            continue

        if CRASH_RE.match(line):
            code = None
            for ahead in lines[index + 1:index + 8]:
                found = EXCEPTION_RE.match(ahead.strip())
                if found:
                    code = found.group("code")
                    break
            crashes.append({"suite": current["name"] if current else None, "code": code})
            continue

        if any(token in line for token in KERNEL_TROUBLE):
            kernel.append(line)
            continue

        if any(token in line for token in GRAPHICS):
            graphics.append(line)
            continue

        if any(token in line for token in BOOT_MARKERS):
            markers.append(line)

    return {
        "suites": suites,
        "failures": failures,
        "crashes": crashes,
        "kernel": kernel,
        "graphics": graphics,
        "markers": markers,
    }


def report(text, analysis, tail):
    out = []
    out.append("== Resumen ==")
    out.append("Suites vistos: %d" % len(analysis["suites"]))
    with_summary = [s for s in analysis["suites"] if s["summary"]]
    out.append("Suites con resumen: %d" % len(with_summary))
    total = sum(s["summary"]["total"] for s in with_summary)
    failed = sum(s["summary"]["failures"] for s in with_summary)
    out.append("Comprobaciones: %d, fallos declarados: %d" % (total, failed))
    out.append("Fallas sueltas: %d, procesos caidos: %d" % (len(analysis["failures"]), len(analysis["crashes"])))
    out.append("")

    if analysis["crashes"]:
        out.append("== Procesos caidos ==")
        for crash in analysis["crashes"]:
            out.append("  %s: ExceptionCode %s" % (crash["suite"] or "?", crash["code"] or "?"))
        out.append("")

    if analysis["failures"]:
        out.append("== Fallos ==")
        for fail in analysis["failures"]:
            out.append("  [%s] %s" % (fail["suite"] or "?", fail["message"]))
        out.append("")

    if analysis["kernel"]:
        out.append("== Avisos del kernel (primeros 40) ==")
        for line in analysis["kernel"][:40]:
            out.append("  " + line)
        out.append("")

    if analysis["graphics"]:
        out.append("== Evidencia grafica (primeros 60) ==")
        for line in analysis["graphics"][:60]:
            out.append("  " + line)
        out.append("")

    if analysis["markers"]:
        out.append("== Marcadores de arranque ==")
        for line in analysis["markers"][:20]:
            out.append("  " + line)
        out.append("")

    if tail > 0:
        out.append("== Ultimas %d lineas ==" % tail)
        out.extend(text.split("\n")[-tail:])
        out.append("")

    return "\n".join(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", help="the serial log of the real machine")
    parser.add_argument("--json", dest="json_path", help="write the report as JSON")
    parser.add_argument("--tail", type=int, default=40, help="how many tail lines to print")
    args = parser.parse_args()

    try:
        lines = read_lines(args.log)
    except OSError as error:
        print("No se pudo leer el log: %s" % error, file=sys.stderr)
        return 2

    analysis = analyse(lines)
    text = "\n".join(lines)
    print(report(text, analysis, args.tail))

    if args.json_path:
        payload = {
            "log": args.log,
            "lines": len(lines),
            "suites": analysis["suites"],
            "failures": analysis["failures"],
            "crashes": analysis["crashes"],
            "kernel_trouble": analysis["kernel"],
            "graphics": analysis["graphics"],
        }
        with open(args.json_path, "w", encoding="utf-8") as handle:
            json.dump(payload, handle, indent=2)
        print("Informe JSON: %s" % args.json_path)

    return 0


if __name__ == "__main__":
    sys.exit(main())
