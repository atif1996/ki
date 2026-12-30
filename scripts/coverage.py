#!/usr/bin/env python3
"""Measure how much of ki the tests run, and compare it with main.

Subcommands:
    measure  read the profiles of an instrumented test run, and write the lines covered in each file of ki/ as JSON.
    report   write a measurement as Markdown, next to main's if there is one.
    badge    write a measurement as the JSON that shields.io makes the README's badge from.
"""

import argparse
import json
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ELF_MAGIC = b"\x7fELF"


def is_binary(path):
    """Whether path is a program or a shared library."""
    if path.is_symlink() or not path.is_file() or path.suffix == ".o":
        return False
    with path.open("rb") as file:
        return file.read(4) == ELF_MAGIC


def library_file(filename):
    """The path of a source file of the library relative to the repository, or None for tests and other code."""
    path = Path(filename)
    if not path.is_relative_to(ROOT / "ki") or path.name.endswith(".test.cpp"):
        return None
    return path.relative_to(ROOT).as_posix()


def measure(args):
    """Merge the profiles and write each library file's line counts."""
    profiles = sorted(Path(args.profiles).glob("*.profraw"))
    binaries = sorted(path for path in Path(args.build).rglob("*") if is_binary(path))
    if not profiles or not binaries:
        raise SystemExit(f"coverage: {len(profiles)} profiles and {len(binaries)} binaries; nothing to measure")
    merged = Path(args.profiles) / "merged.profdata"
    subprocess.run([args.llvm_profdata, "merge", "-sparse", *profiles, "-o", merged], check=True)
    objects = [arg for binary in binaries[1:] for arg in ("-object", binary)]
    exported = subprocess.run([args.llvm_cov, "export", "-summary-only", f"-instr-profile={merged}", binaries[0], *objects],
                              check=True, capture_output=True, text=True).stdout
    files = {}
    for file in json.loads(exported)["data"][0]["files"]:
        if name := library_file(file["filename"]):
            lines = file["summary"]["lines"]
            files[name] = {"covered": lines["covered"], "count": lines["count"]}
    if not files:
        raise SystemExit("coverage: the profiles name no file of ki/")
    Path(args.output).write_text(json.dumps({"commit": os.environ.get("GITHUB_SHA", ""), "files": files}, indent=1))
    return 0


def percent(lines):
    """The share of lines covered, to one decimal, or None for no lines."""
    return round(100 * lines["covered"] / lines["count"], 1) if lines and lines["count"] else None


def total(files):
    """The line counts of all files together."""
    return {key: sum(lines[key] for lines in files.values()) for key in ("covered", "count")}


def row(name, before, after):
    """A table row for one file, or for the total."""
    def show(value):
        return "–" if value is None else f"{value:.1f}%"
    change = "–" if before is None or after is None else f"{after - before:+.1f}%"
    return f"| {name} | {show(before)} | {show(after)} | {change} |"


def report(args):
    """Write the comparison as Markdown."""
    current = json.loads(Path(args.current).read_text())["files"]
    baseline_file = Path(args.baseline)
    baseline = json.loads(baseline_file.read_text()) if baseline_file.is_file() else {"commit": "", "files": {}}
    before = baseline["files"]
    lines = ["### Test coverage", "", "| Lines run by the tests | main | this PR | change |", "|---|---:|---:|---:|",
             row("**ki**", percent(total(before)), percent(total(current)))]
    if before:
        for name in sorted(before.keys() | current.keys()):
            old, new = percent(before.get(name)), percent(current.get(name))
            if old != new:
                lines.append(row(f"`{name}`", old, new))
        lines += ["", f"Files whose coverage changed, compared with main at {baseline['commit'][:7]}."]
    else:
        lines += ["", "main has not been measured yet, so there is nothing to compare with."]
    Path(args.output).write_text("\n".join(lines) + "\n", encoding="utf-8")
    return 0


def badge(args):
    """Write the total for https://shields.io/badges/endpoint-badge."""
    share = percent(total(json.loads(Path(args.current).read_text())["files"]))
    color = "brightgreen" if share >= 90 else "yellow" if share >= 75 else "red"
    Path(args.output).write_text(json.dumps(
        {"schemaVersion": 1, "label": "coverage", "message": f"{share:.1f}%", "color": color}))
    return 0


def main():
    """Parse arguments and dispatch to the selected subcommand."""
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    measuring = sub.add_parser("measure")
    measuring.add_argument("--build", required=True, help="directory holding the instrumented programs and libraries")
    measuring.add_argument("--profiles", required=True, help="directory holding the .profraw files")
    measuring.add_argument("--output", required=True)
    measuring.add_argument("--llvm-cov", default="llvm-cov-21")
    measuring.add_argument("--llvm-profdata", default="llvm-profdata-21")
    measuring.set_defaults(func=measure)
    reporting = sub.add_parser("report")
    reporting.add_argument("--current", required=True)
    reporting.add_argument("--baseline", required=True, help="main's measurement; it may be missing")
    reporting.add_argument("--output", required=True)
    reporting.set_defaults(func=report)
    badging = sub.add_parser("badge")
    badging.add_argument("--current", required=True)
    badging.add_argument("--output", required=True)
    badging.set_defaults(func=badge)
    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
