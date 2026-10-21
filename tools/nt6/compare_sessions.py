#!/usr/bin/env python3
"""Compare two boot serial logs (baseline and candidate) at session level."""

import argparse
import json
import re
from collections import Counter
from pathlib import Path

SESSION_MARKERS = [
    "SMSS",
    "winlogon.exe",
    "services.c",
    "EventLog service",
    "sminit.c",
    "BOOT DRIVERS LOADED",
    "ApiSetResolveToHost",
    "KSE: version lie",
]

ERROR_RE = re.compile(
    r"^(err|ERR|error|WARNING|Warning|assertion failed|\*\*\*|Fatal)",
    re.IGNORECASE,
)


def read_lines(path):
    return path.read_text(encoding="utf-8", errors="ignore").splitlines()


def fingerprint(path):
    lines = read_lines(path)
    markers = {marker: sum(1 for line in lines if marker in line) for marker in SESSION_MARKERS}
    errors = Counter()
    for line in lines:
        if ERROR_RE.match(line.strip()):
            # Keep the class of the message, not the details
            key = line.split(":")[0].strip()
            errors[key] += 1
    return {"lines": len(lines), "markers": markers, "errors": errors}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path, help="Serial log of the baseline image")
    parser.add_argument("candidate", type=Path, help="Serial log of the candidate image")
    parser.add_argument("--json", type=Path, default=None)
    args = parser.parse_args()

    base = fingerprint(args.baseline)
    cand = fingerprint(args.candidate)

    missing = [m for m, c in cand["markers"].items() if c == 0 and base["markers"].get(m)]
    new_errors = {k: v for k, v in cand["errors"].items() if k not in base["errors"]}
    lost_errors = {k: v for k, v in base["errors"].items() if k not in cand["errors"]}

    report = {
        "baseline": str(args.baseline),
        "candidate": str(args.candidate),
        "baseline_lines": base["lines"],
        "candidate_lines": cand["lines"],
        "missing_markers": missing,
        "new_error_classes": new_errors,
        "resolved_error_classes": lost_errors,
        "markers": {m: {"baseline": base["markers"][m], "candidate": cand["markers"][m]}
                    for m in SESSION_MARKERS},
    }
    report["equivalent"] = not missing and not new_errors

    if args.json:
        args.json.parent.mkdir(parents=True, exist_ok=True)
        args.json.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n",
                             encoding="utf-8")

    print(f"baseline  : {base['lines']} lineas")
    print(f"candidato : {cand['lines']} lineas")
    print(f"marcadores que faltan en el candidato : {missing or 'ninguno'}")
    print(f"clases de error nuevas en el candidato : {new_errors or 'ninguna'}")
    print(f"clases de error resueltas             : {lost_errors or 'ninguna'}")
    print("RESULTADO: " + ("equivalente" if report["equivalent"] else "DIFIERENTE"))
    return 0 if report["equivalent"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
