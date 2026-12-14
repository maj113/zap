#!/usr/bin/env python3
"""Reduces a difftest program while two of its builds still disagree.

Usage: reduce.py PROGRAM.c --tool A=TOOLCHAIN [--tool B=TOOLCHAIN] --good TOOL:OPT[:lto] --bad TOOL:OPT[:lto]
                 [--out REDUCED.c]

The builds are x86-64 Windows ones, run here, as in difftest.py. A build is TOOL (a --tool name), an
optimization level (-O0, -O2, -Oz) and optionally lto. The reduction deletes whole statements and whole
if/for/switch blocks of the generated program, one at a time, keeping each deletion after which both builds
still compile, run and print different checksums. It repeats until a pass deletes nothing.
"""

import argparse
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from difftest import build  # noqa: E402


def output(tools, spec, text, work):
    tool, opt, *rest = spec.split(":")
    src = os.path.join(work, "r.c")
    with open(src, "w", newline="\n") as f:
        f.write(text)
    exe = os.path.join(work, "r-%s%s%s.exe" % (tool, opt, "-lto" if rest else ""))
    rc, _ = build(tools[tool], "x86_64-pc-windows-msvc", opt, bool(rest), src, exe, work, True)
    if rc:
        return None
    try:
        p = subprocess.run([exe], capture_output=True, text=True, timeout=30)
    except subprocess.TimeoutExpired:
        return None
    return p.stdout.strip() if p.returncode == 0 else None


def interesting(tools, good, bad, text, work):
    a = output(tools, good, text, work)
    b = output(tools, bad, text, work)
    return a is not None and b is not None and a != b


def units(lines):
    """Deletable ranges [i, j): statements inside function bodies and whole blocks."""
    out = []
    for i, line in enumerate(lines):
        s = line.strip()
        if not line.startswith("    ") and not line.startswith("  ") or s.startswith(("return", "u64 h")):
            continue
        if s.endswith("{") and s.startswith(("if ", "for ", "switch ")):
            depth, j = 0, i
            while j < len(lines):
                depth += lines[j].count("{") - lines[j].count("}")
                j += 1
                if depth == 0:
                    break
            out.append((i, j))
        elif s.endswith(";") and not s.startswith(("u8 ", "u16 ", "u32 ", "u64 ", "double ", "static ")):
            out.append((i, i + 1))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("program")
    ap.add_argument("--tool", action="append", required=True)
    ap.add_argument("--good", required=True)
    ap.add_argument("--bad", required=True)
    ap.add_argument("--out", default="")
    args = ap.parse_args()
    tools = {}
    for t in args.tool:
        k, v = t.split("=", 1)
        tools[k] = os.path.join(os.path.abspath(v), "bin", "clang.exe")
    lines = open(args.program).read().splitlines()
    with tempfile.TemporaryDirectory() as work:
        if not interesting(tools, args.good, args.bad, "\n".join(lines) + "\n", work):
            print("reduce: the builds agree (or fail) on the input")
            return 1
        progress = True
        while progress:
            progress = False
            for i, j in sorted(units(lines), key=lambda r: r[0] - r[1]):  # the largest first
                if j > len(lines):
                    continue
                trial = lines[:i] + lines[j:]
                if interesting(tools, args.good, args.bad, "\n".join(trial) + "\n", work):
                    lines = trial
                    progress = True
                    print("reduce: %d lines" % len(lines), flush=True)
                    break
    text = "\n".join(lines) + "\n"
    if args.out:
        with open(args.out, "w", newline="\n") as f:
            f.write(text)
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
