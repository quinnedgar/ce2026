#!/usr/bin/env python3
"""Turn an ML-KEM test-suite log into a Markdown metrics report.

The device log should contain the METRIC,PLATFORM,CORRECTNESS lines printed by
ml-kem/tests/test_suite.c. Assembly symbol sizes are collected from the test
build with `make symbols`.

Example:
    make run-qemu PLATFORM=qemu > qemu.log
    python3 report_metrics.py --platform qemu qemu.log
"""

from __future__ import annotations

import argparse
import subprocess
import sys
from pathlib import Path


def parse_log(text: str):
    metrics = []
    platform = "unknown"
    correctness = "unknown"

    for raw in text.splitlines():
        line = raw.strip()
        if line.startswith("PLATFORM,"):
            platform = line.split(",", 1)[1]
        elif line.startswith("METRIC,"):
            parts = line.split(",")
            if len(parts) >= 6:
                metrics.append(
                    {
                        "name": parts[1],
                        "repeats": parts[2],
                        "median": int(parts[3]),
                        "min": int(parts[4]),
                        "max": int(parts[5]),
                    }
                )
        elif line.startswith("CORRECTNESS,"):
            correctness = line.split(",", 1)[1]
    return platform, correctness, metrics


def read_symbols(platform: str):
    tests_dir = Path(__file__).resolve().parent
    try:
        proc = subprocess.run(
            [
                "make",
                "--no-print-directory",
                "-C",
                str(tests_dir),
                "symbols",
                f"PLATFORM={platform}",
            ],
            check=True,
            capture_output=True,
            text=True,
        )
    except (OSError, subprocess.CalledProcessError) as exc:
        print(f"warning: could not collect symbol sizes: {exc}", file=sys.stderr)
        return []

    symbols = []
    for raw in proc.stdout.splitlines():
        line = raw.strip()
        if not line.startswith("SIZE,"):
            continue
        parts = line.split(",")
        if len(parts) < 4:
            continue
        name, obj, size_hex = parts[1], parts[2], parts[3]
        try:
            size = int(size_hex, 16)
        except ValueError:
            continue
        symbols.append((name, obj, size))
    return symbols


def find_speedups(metrics):
    by_name = {m["name"]: m for m in metrics}
    pairs = [
        ("ntt_asm", "ntt_c", "NTT"),
        ("invntt_asm", "invntt_c", "invNTT"),
        ("poly_ntt_current", "poly_ntt_c_ref", "poly_ntt (incl. reduce)"),
    ]
    seen = set()
    for asm_name, c_name, label in pairs:
        if asm_name in by_name and c_name in by_name:
            seen.add((asm_name, c_name))
            yield label, by_name[c_name], by_name[asm_name]
    for name in by_name:
        if name.endswith("_asm"):
            c_name = name[:-4] + "_c"
            if c_name in by_name and (name, c_name) not in seen:
                yield name[:-4], by_name[c_name], by_name[name]


def render(platform, correctness, metrics, symbols, source):
    out = []
    out.append("# ML-KEM Test Suite Metrics\n")
    out.append(f"- Log: `{source}`")
    out.append(f"- Platform: `{platform}`")
    out.append(f"- Correctness: **{correctness}**")
    if "QEMU" in platform.upper():
        out.append(
            "- Warning: QEMU cycle counts are not meaningful; run on STM32F407 "
            "for reportable performance numbers."
        )
    out.append("")

    out.append("## Kernel and operation cycles\n")
    out.append("| Metric | Repeats | Median cycles | Min cycles | Max cycles |")
    out.append("|---|---:|---:|---:|---:|")
    for m in metrics:
        out.append(
            f"| `{m['name']}` | {m['repeats']} | {m['median']:,} | "
            f"{m['min']:,} | {m['max']:,} |"
        )
    out.append("")

    speedups = list(find_speedups(metrics))
    if speedups:
        out.append("## Speedups\n")
        out.append("| Operation | C cycles | ASM cycles | Speedup |")
        out.append("|---|---:|---:|---:|")
        for label, c_metric, asm_metric in speedups:
            c_cycles = c_metric["median"]
            asm_cycles = asm_metric["median"]
            speedup = c_cycles / asm_cycles if asm_cycles else 0.0
            out.append(
                f"| {label} | {c_cycles:,} | {asm_cycles:,} | {speedup:.2f}x |"
            )
        out.append("")

    if symbols:
        out.append("## Assembly symbol sizes\n")
        out.append("| Symbol | Object | Bytes |")
        out.append("|---|---|---:|")
        for name, obj, size in symbols:
            out.append(f"| `{name}` | `{obj}` | {size} |")
        out.append("")
        out.append(
            "Twiddle tables (for example `zetas_asm`) are data, not code, and "
            "are excluded from the ML-KEM NTT code-size limit."
        )
        out.append("")

    return "\n".join(out)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", nargs="?", default="-", help="captured test log")
    parser.add_argument("--platform", default="qemu", choices=["qemu", "stm32"])
    parser.add_argument("--output", help="write Markdown to this file")
    args = parser.parse_args()

    if args.log == "-":
        text = sys.stdin.read()
        source = "stdin"
    else:
        path = Path(args.log)
        text = path.read_text(encoding="utf-8")
        source = str(path)

    platform, correctness, metrics = parse_log(text)
    symbols = read_symbols(args.platform)
    markdown = render(platform, correctness, metrics, symbols, source)

    if args.output:
        Path(args.output).write_text(markdown, encoding="utf-8")
    else:
        sys.stdout.write(markdown)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
