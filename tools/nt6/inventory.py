#!/usr/bin/env python3
"""Inventory ReactOS components and NT 6.0 ABI surface."""

import argparse
import json
import os
import re
import subprocess
import sys
import xml.etree.ElementTree as ET
from collections import Counter
from pathlib import Path

SKIP_DIRS = {".git", ".cache", "CMakeFiles", "host-tools"}
SKIP_PREFIXES = ("output-", "build-", "build_")
TOP_CATEGORIES = [
    "base",
    "boot",
    "dll",
    "drivers",
    "hal",
    "modules",
    "ntoskrnl",
    "sdk",
    "subsystems",
    "win32ss",
]
TARGET_RE = re.compile(
    r"\badd_(?:library|executable)\s*\(\s*([A-Za-z0-9_.+-]+)", re.IGNORECASE
)
SPEC_RE = re.compile(
    r"^\s*@\s+(?:stdcall|stub|cdecl|extern|fastcall)\s+([A-Za-z0-9_@?]+)",
    re.IGNORECASE,
)
SVC_RE = re.compile(r"^\s*SVC_\(\s*([A-Za-z0-9_]+)\s*,\s*(\d+)\s*\)")
HOTSPOT_PATTERNS = {
    "EPROCESS": re.compile(r"\bEPROCESS\b"),
    "ETHREAD": re.compile(r"\bETHREAD\b"),
    "KPROCESS": re.compile(r"\bKPROCESS\b"),
    "KTHREAD": re.compile(r"\bKTHREAD\b"),
    "KUSER_SHARED_DATA": re.compile(r"\bKUSER_SHARED_DATA\b"),
    "OBJECT_TYPE_INITIALIZER": re.compile(r"\bOBJECT_TYPE_INITIALIZER\b"),
    "PEB": re.compile(r"\bPEB\b"),
    "TEB": re.compile(r"\bTEB\b"),
    "IRP": re.compile(r"\bIRP\b"),
    "KAPC": re.compile(r"\bKAPC\b"),
    "KDPC": re.compile(r"\bKDPC\b"),
}
HOTSPOT_SCOPES = ["ntoskrnl", "sdk/include", "win32ss", "drivers"]


def iter_files(root, suffixes=None):
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [
            d
            for d in dirnames
            if d not in SKIP_DIRS and not d.startswith(SKIP_PREFIXES)
        ]
        for name in filenames:
            if suffixes and not name.endswith(suffixes):
                continue
            yield Path(dirpath) / name


def read_text(path):
    try:
        return path.read_text(encoding="utf-8", errors="ignore")
    except OSError:
        return ""


def git_info(source):
    def run(*args):
        try:
            return subprocess.check_output(
                ["git", "-C", str(source), *args], text=True, stderr=subprocess.DEVNULL
            ).strip()
        except (OSError, subprocess.CalledProcessError):
            return None

    return {
        "branch": run("rev-parse", "--abbrev-ref", "HEAD"),
        "commit": run("rev-parse", "HEAD"),
        "short_commit": run("rev-parse", "--short", "HEAD"),
        "dirty": bool(run("status", "--porcelain")),
    }


def collect_targets(source):
    targets = []
    for cmake_file in iter_files(source, ("CMakeLists.txt",)):
        rel = cmake_file.relative_to(source)
        category = rel.parts[0] if rel.parts else "root"
        for name in TARGET_RE.findall(read_text(cmake_file)):
            targets.append({"name": name, "category": category, "file": str(rel)})
    return targets


def collect_specs(source):
    specs = []
    for spec in iter_files(source, (".spec",)):
        exports = 0
        stubs = 0
        for line in read_text(spec).splitlines():
            match = SPEC_RE.match(line)
            if not match:
                continue
            exports += 1
            if re.match(r"^\s*@\s+stub\b", line, re.IGNORECASE):
                stubs += 1
        specs.append(
            {
                "file": str(spec.relative_to(source)),
                "exports": exports,
                "stubs": stubs,
            }
        )
    specs.sort(key=lambda item: item["exports"], reverse=True)
    return specs


def collect_syscalls(source):
    sysfuncs = source / "ntoskrnl" / "include" / "sysfuncs.h"
    nt5 = []
    nt6 = []
    section = None
    for line in read_text(sysfuncs).splitlines():
        if line.startswith("#ifndef SYSFUNCS_NT6_ONLY"):
            section = "nt5"
            continue
        if line.startswith("#ifndef SYSFUNCS_NT5_ONLY"):
            section = "nt6"
            continue
        match = SVC_RE.match(line)
        if match and section:
            item = (match.group(1), int(match.group(2)))
            (nt5 if section == "nt5" else nt6).append(item)
    syscall_list = source / "ntoskrnl" / "sysfuncs.lst"
    listed = [
        line.split()[0]
        for line in read_text(syscall_list).splitlines()
        if line.strip() and not line.lstrip().startswith("#")
    ]
    nt5_names = [f"Nt{name}" for name, _ in nt5]
    return {
        "listed": len(listed),
        "nt5": len(nt5),
        "nt6": len(nt6),
        "nt5_names": nt5_names,
        "nt6_names": [name for name, _ in nt6],
        "listed_missing_nt5": [
            name for name in nt5_names if name not in listed
        ],
        "list_only": [name for name in listed if name not in nt5_names],
        "expected_nt5": 297,
        "expected_nt6": 22,
    }


def collect_dependencies(graph_path):
    if not graph_path or not graph_path.is_file():
        return None
    try:
        root = ET.parse(graph_path).getroot()
    except ET.ParseError:
        return None
    nodes = [node.get("id") for node in root.iter("node") if node.get("id")]
    edges = [
        (edge.get("source"), edge.get("target"))
        for edge in root.iter("edge")
        if edge.get("source") and edge.get("target")
    ]
    out_degree = Counter(source for source, _ in edges)
    in_degree = Counter(target for _, target in edges)
    return {
        "nodes": len(nodes),
        "edges": len(edges),
        "top_out": out_degree.most_common(15),
        "top_in": in_degree.most_common(15),
    }


def collect_hotspots(source):
    result = {}
    for label, pattern in HOTSPOT_PATTERNS.items():
        files = 0
        occurrences = 0
        for scope in HOTSPOT_SCOPES:
            scope_path = source / scope
            if not scope_path.is_dir():
                continue
            for path in iter_files(scope_path, (".c", ".h", ".cpp")):
                text = read_text(path)
                count = len(pattern.findall(text))
                if count:
                    files += 1
                    occurrences += count
        result[label] = {"files": files, "occurrences": occurrences}
    return result


def build_inventory(source, graph_path):
    targets = collect_targets(source)
    specs = collect_specs(source)
    by_category = Counter(target["category"] for target in targets)
    target_names = Counter(target["name"] for target in targets)
    files_by_category = {}
    for category in TOP_CATEGORIES:
        path = source / category
        files_by_category[category] = (
            sum(1 for _ in iter_files(path)) if path.is_dir() else 0
        )
    return {
        "git": git_info(source),
        "summary": {
            "targets": len(targets),
            "unique_targets": len(target_names),
            "spec_files": len(specs),
            "spec_exports": sum(spec["exports"] for spec in specs),
            "spec_stubs": sum(spec["stubs"] for spec in specs),
        },
        "categories": {
            category: {
                "files": files_by_category.get(category, 0),
                "targets": by_category.get(category, 0),
            }
            for category in TOP_CATEGORIES
        },
        "targets": {
            "total": len(targets),
            "top": target_names.most_common(20),
            "duplicates": [
                [name, count] for name, count in target_names.items() if count > 1
            ],
        },
        "specs": {
            "files": len(specs),
            "exports": sum(spec["exports"] for spec in specs),
            "stubs": sum(spec["stubs"] for spec in specs),
            "top": specs[:15],
        },
        "syscalls": collect_syscalls(source),
        "dependencies": collect_dependencies(graph_path),
        "hotspots": collect_hotspots(source),
    }


def render_markdown(inventory):
    git = inventory["git"]
    summary = inventory["summary"]
    lines = [
        "# Inventario NT 5.2 -> NT 6.0",
        "",
        f"Generado desde `{git['short_commit'] or 'desconocido'}` "
        f"(`{git['branch'] or 'desconocida'}`).",
        "",
        "## Resumen",
        "",
        "| Metrica | Valor |",
        "| --- | ---: |",
        f"| Targets CMake | {summary['targets']} |",
        f"| Targets unicos | {summary['unique_targets']} |",
        f"| Ficheros .spec | {summary['spec_files']} |",
        f"| Lineas de export declaradas | {summary['spec_exports']} |",
        f"| Lineas de stub declaradas | {summary['spec_stubs']} |",
        f"| Syscalls listadas | {inventory['syscalls']['listed']} |",
        f"| Syscalls NT 5.2 | {inventory['syscalls']['nt5']} |",
        f"| Syscalls NT 6.0 | {inventory['syscalls']['nt6']} |",
    ]
    dependencies = inventory["dependencies"]
    if dependencies:
        lines.extend(
            [
                f"| Nodos de dependencia | {dependencies['nodes']} |",
                f"| Aristas de dependencia | {dependencies['edges']} |",
            ]
        )
    lines.extend(
        [
            "",
            "## Componentes por categoria",
            "",
            "| Categoria | Ficheros | Targets |",
            "| --- | ---: | ---: |",
        ]
    )
    for category, data in inventory["categories"].items():
        lines.append(f"| `{category}` | {data['files']} | {data['targets']} |")
    syscalls = inventory["syscalls"]
    if syscalls["nt5"] != syscalls["expected_nt5"] or syscalls["nt6"] != syscalls["expected_nt6"]:
        lines.extend(
            [
                "",
                f"> AVISO: el reparto de syscalls cambio "
                f"(NT5 esperado {syscalls['expected_nt5']}, real {syscalls['nt5']}; "
                f"NT6 esperado {syscalls['expected_nt6']}, real {syscalls['nt6']}). "
                "Revisar `ntoskrnl/include/sysfuncs.h`.",
            ]
        )
    lines.extend(
        [
            "",
            "## Syscalls NT 6.0",
            "",
            f"La tabla `sysfuncs.h` contiene "
            f"{syscalls['nt5']} syscalls NT 5.2 y "
            f"{syscalls['nt6']} adiciones NT 6.0.",
            f"`sysfuncs.lst` lista {syscalls['listed']} entradas.",
            "",
        ]
    )
    if syscalls["listed_missing_nt5"]:
        lines.extend(
            [
                "Entradas presentes en `sysfuncs.h` pero ausentes de "
                "`sysfuncs.lst`:",
                "",
                *[f"- `{name}`" for name in syscalls["listed_missing_nt5"]],
                "",
            ]
        )
    if syscalls["list_only"]:
        lines.extend(
            [
                "Entradas presentes solo en `sysfuncs.lst`:",
                "",
                *[f"- `{name}`" for name in syscalls["list_only"]],
                "",
            ]
        )
    if dependencies:
        lines.extend(
            [
                "## Dependencias",
                "",
                "Top consumidores (out-degree):",
                "",
                "| Componente | Dependencias |",
                "| --- | ---: |",
            ]
        )
        for name, count in dependencies["top_out"]:
            lines.append(f"| `{name}` | {count} |")
        lines.extend(
            [
                "",
                "Top dependencias (in-degree):",
                "",
                "| Componente | Consumidores |",
                "| --- | ---: |",
            ]
        )
        for name, count in dependencies["top_in"]:
            lines.append(f"| `{name}` | {count} |")
        lines.append("")
    lines.extend(
        [
            "## Hotspots ABI",
            "",
            "| Contrato | Ficheros | Ocurrencias |",
            "| --- | ---: | ---: |",
        ]
    )
    for label, data in inventory["hotspots"].items():
        lines.append(f"| `{label}` | {data['files']} | {data['occurrences']} |")
    lines.extend(
        [
            "",
            "Los recuentos de exports y stubs cuentan lineas de `.spec` "
            "declaradas, no la tabla de exports final.",
            "## Top .spec",
            "",
            "| Fichero | Exports | Stubs |",
            "| --- | ---: | ---: |",
        ]
    )
    for spec in inventory["specs"]["top"]:
        lines.append(
            f"| `{spec['file']}` | {spec['exports']} | {spec['stubs']} |"
        )
    lines.append("")
    return "\n".join(lines)


def validate_syscalls(inventory, strict=False):
    """Comprueba que `sysfuncs.lst` y `sysfuncs.h` describan la misma tabla.

    `sysfuncs.h` es la tabla activa (la consumen `ntdll.S`, `ntdll_nt6.S`,
    `zw.S` e `internal/napi.h`). `sysfuncs.lst` es su espejo documental: una
    entrada que solo existe en la lista describe una syscall que el kernel no
    expone, y una entrada que solo existe en la cabecera describe una que no
    esta inventariada.
    """
    syscalls = inventory["syscalls"]
    errors = [
        f"`{name}` esta en `sysfuncs.lst` pero no en `sysfuncs.h`: "
        "la tabla del kernel no la expone"
        for name in syscalls["list_only"]
    ]
    warnings = [
        f"`{name}` esta en `sysfuncs.h` pero no en `sysfuncs.lst`: "
        "la tabla del kernel no la inventaria"
        for name in syscalls["listed_missing_nt5"]
    ]
    if strict:
        errors += warnings
    return errors, warnings


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--source",
        type=Path,
        default=Path(__file__).resolve().parents[2],
        help="ReactOS source tree",
    )
    parser.add_argument(
        "--graph",
        type=Path,
        default=None,
        help="dependencies.graphml generated with -DGENERATE_DEPENDENCY_GRAPH=ON",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=None,
        help="Markdown output path (default: docs/nt6/INVENTARIO.md)",
    )
    parser.add_argument(
        "--json",
        type=Path,
        default=None,
        help="JSON output path (default: docs/nt6/inventory.json)",
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Solo validar: no escribe el informe ni el JSON",
    )
    parser.add_argument(
        "--strict",
        action="store_true",
        help="Tratar tambien como error las entradas que faltan en sysfuncs.lst",
    )
    parser.add_argument("--quiet", action="store_true")
    args = parser.parse_args()

    source = args.source.resolve()
    output = args.output or source / "docs" / "nt6" / "INVENTARIO.md"
    json_output = args.json or source / "docs" / "nt6" / "inventory.json"

    inventory = build_inventory(source, args.graph)
    errors, warnings = validate_syscalls(inventory, strict=args.strict)

    if not args.check:
        output.parent.mkdir(parents=True, exist_ok=True)
        json_output.parent.mkdir(parents=True, exist_ok=True)
        json_output.write_text(
            json.dumps(inventory, indent=2, ensure_ascii=False) + "\n", encoding="utf-8"
        )
        output.write_text(render_markdown(inventory) + "\n", encoding="utf-8")

    if not args.quiet:
        summary = inventory["summary"]
        print(
            f"targets={summary['targets']} specs={summary['spec_files']} "
            f"exports={summary['spec_exports']} "
            f"syscalls_nt6={inventory['syscalls']['nt6']}"
        )
        if inventory["dependencies"]:
            print(
                f"graph_nodes={inventory['dependencies']['nodes']} "
                f"graph_edges={inventory['dependencies']['edges']}"
            )
        if not args.check:
            print(f"wrote {output}")
            print(f"wrote {json_output}")

    for warning in warnings:
        print(f"AVISO: {warning}", file=sys.stderr)
    for error in errors:
        print(f"ERROR: {error}", file=sys.stderr)
    if errors:
        print(
            "El contrato de la tabla de syscalls no se cumple.", file=sys.stderr
        )
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
