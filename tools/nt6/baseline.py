#!/usr/bin/env python3
"""Record a reproducible ReactOS build baseline and boot smoke result."""

import argparse
import datetime
import hashlib
import json
import os
import subprocess
import sys
from pathlib import Path

TOOLCHAIN_KEYS = [
    "CMAKE_BUILD_TYPE",
    "ARCH",
    "DLL_EXPORT_VERSION",
    "ENABLE_ROSTESTS",
    "ENABLE_ROSAPPS",
    "GENERATE_DEPENDENCY_GRAPH",
    "NT6_CONTRACTS",
    "NT6_PRODUCT_VERSION",
    "CMAKE_C_COMPILER",
    "CMAKE_CXX_COMPILER",
]

ARTIFACTS = [
    "bootcd.iso",
    "liveimg.iso",
    "ntoskrnl/ntoskrnl.exe",
    "ntoskrnl/ntkrnlmp/ntkrnlmp.exe",
    "dll/ntdll/ntdll.dll",
    "dll/ntdll/nt_0600/ntdll_vista.dll",
    "dll/win32/kernel32/kernel32.dll",
    "dll/win32/kernelbase/kernelbase_ros.dll",
    "win32ss/win32k.sys",
]


def run(command, env=None):
    try:
        result = subprocess.run(
            command,
            capture_output=True,
            text=True,
            env=env,
            check=False,
        )
        return result.returncode, (result.stdout or "") + (result.stderr or "")
    except OSError as exc:
        return 127, str(exc)


def git_info(source):
    info = {}
    for key, args in {
        "branch": ["rev-parse", "--abbrev-ref", "HEAD"],
        "commit": ["rev-parse", "HEAD"],
        "short_commit": ["rev-parse", "--short", "HEAD"],
        "status": ["status", "--porcelain"],
    }.items():
        code, output = run(["git", "-C", str(source), *args])
        info[key] = output.strip() if code == 0 else None
    info["dirty"] = bool(info.get("status"))
    return info


def parse_cache(build_dir):
    cache = {}
    path = build_dir / "CMakeCache.txt"
    if not path.is_file():
        return cache
    for line in path.read_text(encoding="utf-8", errors="ignore").splitlines():
        if not line or line.startswith("//") or line.startswith("#"):
            continue
        key_value = line.split("=", 1)
        if len(key_value) != 2:
            continue
        key_type = key_value[0].split(":", 1)
        if len(key_type) != 2:
            continue
        cache[key_type[0]] = key_value[1]
    return cache


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def collect_artifacts(build_dir):
    artifacts = []
    for relative in ARTIFACTS:
        matches = sorted(build_dir.glob(relative))
        if not matches:
            artifacts.append({"path": relative, "present": False})
            continue
        for path in matches:
            if not path.is_file():
                continue
            artifacts.append(
                {
                    "path": str(path.relative_to(build_dir)),
                    "present": True,
                    "size": path.stat().st_size,
                    "sha256": sha256(path),
                }
            )
    return artifacts


def toolchain(rosbe):
    env = os.environ.copy()
    env["PATH"] = f"{rosbe}/i386/bin:{rosbe}/bin:{env.get('PATH', '')}"
    result = {}
    for name, command in {
        "gcc": ["i686-w64-mingw32-gcc", "--version"],
        "cmake": [f"{rosbe}/bin/cmake", "--version"],
        "ninja": [f"{rosbe}/bin/ninja", "--version"],
    }.items():
        code, output = run(command, env=env)
        result[name] = {
            "command": " ".join(command),
            "returncode": code,
            "version": output.splitlines()[0] if code == 0 and output else None,
        }
    return result


def configure(args, env, cache):
    if args.skip_configure:
        return 0, "configure skipped\n"
    command = [
        f"{args.rosbe}/bin/cmake",
        "-G",
        "Ninja",
        "-S",
        str(args.source),
        "-B",
        str(args.build_dir),
        "-DCMAKE_TOOLCHAIN_FILE=toolchain-gcc.cmake",
        f"-DARCH={args.arch}",
        f"-DCMAKE_BUILD_TYPE={args.build_type}",
        "-DENABLE_CCACHE=0",
        f"-DDLL_EXPORT_VERSION={args.version}",
        f"-DENABLE_ROSTESTS={args.rostests}",
        f"-DENABLE_ROSAPPS={args.rosapps}",
        f"-DGENERATE_DEPENDENCY_GRAPH={args.graph}",
        f"-DNT6_CONTRACTS={'ON' if args.nt6_contracts else 'OFF'}",
        f"-DNT6_PRODUCT_VERSION={'ON' if args.nt6_product_version else 'OFF'}",
    ]
    return run(command, env=env)


def build(args, env):
    command = [
        f"{args.rosbe}/bin/ninja",
        "-C",
        str(args.build_dir),
        args.target,
        f"-j{args.jobs}",
    ]
    return run(command, env=env)


def smoke(args, artifacts):
    script = Path(__file__).resolve().parent / "smoke.py"
    iso = args.build_dir / "bootcd.iso"
    json_out = args.build_dir / "nt6-smoke.json"
    serial_log = args.build_dir / "nt6-smoke-serial.log"
    if not iso.is_file():
        return {
            "returncode": 127,
            "passed": False,
            "error": f"missing ISO: {iso}",
        }
    command = [
        sys.executable,
        str(script),
        "--iso",
        str(iso),
        "--timeout",
        str(args.smoke_timeout),
        "--json-out",
        str(json_out),
        "--serial-log",
        str(serial_log),
    ]
    if args.expect_nt_version:
        command.extend(["--expect-nt-version", args.expect_nt_version])
    command.extend(["--profile", args.profile])
    try:
        json_out.unlink()
    except FileNotFoundError:
        pass
    code, output = run(command)
    summary = {"returncode": code, "passed": code == 0, "output": output}
    if json_out.is_file():
        try:
            data = json.loads(json_out.read_text(encoding="utf-8"))
        except json.JSONDecodeError:
            data = None
        if data:
            summary.update(data)
            summary["returncode"] = code
            summary["passed"] = bool(data.get("passed")) and code == 0
    expected = next(
        (item.get("sha256") for item in artifacts if item.get("path") == "bootcd.iso"),
        None,
    )
    if expected and summary.get("iso_sha256") and summary["iso_sha256"] != expected:
        summary["passed"] = False
        summary["reason"] = "smoke ran against a different ISO than the recorded one"
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--source",
        type=Path,
        default=Path(__file__).resolve().parents[2],
        help="ReactOS source tree",
    )
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--version", default="0x502", help="DLL_EXPORT_VERSION")
    parser.add_argument("--label", default=None, help="Manifest label (default: version)")
    parser.add_argument("--arch", default="i386")
    parser.add_argument("--build-type", default="Debug")
    parser.add_argument("--target", default="bootcd")
    parser.add_argument("--jobs", type=int, default=8)
    parser.add_argument("--rosbe", default=os.environ.get("ROSBE", "/home/demox/RosBE"))
    parser.add_argument("--rostests", default="1")
    parser.add_argument("--rosapps", default="1")
    parser.add_argument("--graph", default="ON")
    parser.add_argument("--nt6-contracts", action="store_true")
    parser.add_argument("--nt6-product-version", action="store_true")
    parser.add_argument("--configure", action="store_true")
    parser.add_argument("--reconfigure", action="store_true")
    parser.add_argument("--skip-configure", action="store_true")
    parser.add_argument("--build", action="store_true")
    parser.add_argument("--smoke", action="store_true")
    parser.add_argument("--smoke-timeout", type=int, default=150)
    parser.add_argument("--expect-nt-version", default=None)
    parser.add_argument("--profile", choices=["boot", "session"], default="boot",
                        help="Level that the smoke has to reach")
    parser.add_argument(
        "--output",
        type=Path,
        default=None,
        help="JSON output path (default: docs/nt6/baseline-<version>.json)",
    )
    args = parser.parse_args()

    source = args.source.resolve()
    args.source = source
    args.build_dir = args.build_dir.resolve()
    label = args.label or args.version
    output = args.output or source / "docs" / "nt6" / f"baseline-{label}.json"

    env = os.environ.copy()
    env["PATH"] = f"{args.rosbe}/i386/bin:{args.rosbe}/bin:{env.get('PATH', '')}"

    cache = parse_cache(args.build_dir)
    if args.configure or args.reconfigure or (args.build and not cache):
        code, output_text = configure(args, env, cache)
        if code != 0:
            print(output_text)
            return code
        cache = parse_cache(args.build_dir)

    if not cache:
        print(
            f"no CMake cache in {args.build_dir}; configure the build first",
            file=sys.stderr,
        )
        return 2

    configured_version = cache.get("DLL_EXPORT_VERSION")
    if configured_version and configured_version.lower() != args.version.lower():
        print(
            f"build is configured for DLL_EXPORT_VERSION={configured_version}, "
            f"but {args.version} was requested",
            file=sys.stderr,
        )
        return 2
    if cache.get("ARCH") and cache.get("ARCH") != args.arch:
        print(
            f"build is configured for ARCH={cache.get('ARCH')}, "
            f"but {args.arch} was requested",
            file=sys.stderr,
        )
        return 2
    for flag, key in (
        (args.nt6_contracts, "NT6_CONTRACTS"),
        (args.nt6_product_version, "NT6_PRODUCT_VERSION"),
    ):
        wanted = "ON" if flag else "OFF"
        configured = (cache.get(key) or "OFF").upper()
        if configured != wanted:
            print(
                f"build is configured with {key}={configured}, but {wanted} was "
                f"requested; re-run with --configure",
                file=sys.stderr,
            )
            return 2

    if args.expect_nt_version and (cache.get("CMAKE_BUILD_TYPE") or "") != "Debug":
        print(
            "--expect-nt-version needs a Debug build: the NT version is only "
            "reported by the kernel debug log",
            file=sys.stderr,
        )
        return 2

    record = {
        "schema": 1,
        "generated_at": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "git": git_info(source),
        "version": configured_version or args.version,
        "label": label,
        "build_dir": str(args.build_dir),
        "configure": None,
        "build": None,
        "smoke": None,
        "artifacts": [],
    }

    record["config"] = {key: cache.get(key) for key in TOOLCHAIN_KEYS}
    record["toolchain"] = toolchain(args.rosbe)

    if args.build:
        code, output_text = build(args, env)
        record["build"] = {"target": args.target, "returncode": code, "tail": output_text[-8000:]}
        if code != 0:
            print(output_text)
    else:
        record["build"] = {"target": args.target, "returncode": None}

    record["artifacts"] = collect_artifacts(args.build_dir)

    if args.smoke:
        record["smoke"] = smoke(args, record["artifacts"])

    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(
        json.dumps(record, indent=2, ensure_ascii=False) + "\n", encoding="utf-8"
    )
    print(f"wrote {output}")
    if record["build"]["returncode"] not in (None, 0):
        return record["build"]["returncode"]
    if args.smoke and not record["smoke"].get("passed"):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
