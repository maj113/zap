#!/usr/bin/env python3
"""ZapProfile: process start-up cost and its share of a build (item 2).

Usage: startup.py TOOLCHAIN [--runs N] [--monitor BUILD.tsv ...]

Times (median of RUNS, default 15, after 3 warm-up runs) an empty C++ unit compiled for COFF and ELF with
clang -c (driver and cc1 in one process), lld-link and ld.lld on an empty object, llvm-ar on one object and the
timer floor (cmd /c rem). With --monitor, multiplies each tool's process count in a build (zapprof.exe run
tables) by its start-up cost above the floor and gives the share of the build's CPU time that start-up takes.
"""

import argparse
import collections
import os
import statistics
import subprocess
import sys
import tempfile
import time


def timed(cmd, runs, cwd):
    for _ in range(3):
        subprocess.run(cmd, cwd=cwd, capture_output=True)
    t = []
    for _ in range(runs):
        a = time.perf_counter()
        r = subprocess.run(cmd, cwd=cwd, capture_output=True)
        t.append(time.perf_counter() - a)
        if r.returncode:
            sys.exit("startup: %s failed: %s" % (" ".join(cmd), r.stderr.decode(errors="replace")[:400]))
    return statistics.median(t) * 1000


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("toolchain")
    ap.add_argument("--runs", type=int, default=15)
    ap.add_argument("--monitor", nargs="*", default=[])
    args = ap.parse_args()
    b = os.path.join(os.path.abspath(args.toolchain), "bin")
    d = tempfile.mkdtemp(prefix="zapstart")
    open(os.path.join(d, "e.cpp"), "w").close()
    clang = os.path.join(b, "clang.exe")
    subprocess.run([clang, "-c", "e.cpp", "-o", "w.obj", "--target=x86_64-pc-windows-msvc"], cwd=d, check=True)
    subprocess.run([clang, "-c", "e.cpp", "-o", "l.o", "--target=x86_64-linux-gnu"], cwd=d, check=True)
    # lld-link: Zap's own command line (zap/lld-cli), else the MSVC-style one of the pin and older Zaps.
    link = [os.path.join(b, "lld-link.exe"), "w.obj", "-o", "e.exe", "--entry=main", "--subsystem=console",
            "--nodefaultlib", "--unresolved-symbols=ignore-all"]
    if subprocess.run(link, cwd=d, capture_output=True).returncode:
        link = [os.path.join(b, "lld-link.exe"), "w.obj", "/out:e.exe", "/entry:main", "/subsystem:console",
                "/nodefaultlib", "/force:unresolved"]
    cases = [
        ("timer floor: cmd /c rem", ["cmd", "/c", "rem"], None),
        ("clang -c (x86_64-pc-windows-msvc)", [clang, "-c", "e.cpp", "-o", "w.obj",
                                               "--target=x86_64-pc-windows-msvc"], "clang.exe"),
        ("clang -c (x86_64-linux-gnu)", [clang, "-c", "e.cpp", "-o", "l.o", "--target=x86_64-linux-gnu"], None),
        ("lld-link (empty object, no default libraries)", link, "lld-link.exe"),
        ("ld.lld", [os.path.join(b, "ld.lld.exe"), "l.o", "-o", "e.elf", "--unresolved-symbols=ignore-all"],
         "ld.lld.exe"),
        ("llvm-ar rcs", [os.path.join(b, "llvm-ar.exe"), "rcs", "e.a", "l.o"], "llvm-ar.exe"),
    ]
    cost = {}
    print("| Run | Median ms |\n|---|---:|")
    floor = None
    for name, cmd, image in cases:
        ms = timed(cmd, args.runs, d)
        floor = ms if floor is None else floor
        if image:
            cost[image] = ms - floor
        if name.startswith("clang -c (x86_64-linux"):
            cost["clang.exe (ELF)"] = ms - floor
        print("| %s | %.1f |" % (name, ms))
    cost["clang++.exe"] = cost["clang.exe"]
    if os.path.exists(os.path.join(b, "clang-cl.exe")):  # the pin; Zap from wave 3 on has no clang-cl
        cost["clang-cl.exe"] = cost["clang.exe"]
    if os.path.exists(os.path.join(b, "llvm-lib.exe")):  # the pin; Zap from wave 2 on has llvm-ar only
        cost["llvm-lib.exe"] = cost["llvm-ar.exe"]
    for path in args.monitor:
        counts, cpu = collections.Counter(), 0.0
        with open(path, encoding="utf-8", errors="replace") as f:
            head = f.readline().rstrip("\n").split("\t")
            for line in f:
                if line.startswith("#"):
                    continue
                r = dict(zip(head, line.rstrip("\n").split("\t", len(head) - 1)))
                counts[r["image"]] += 1
                cpu += float(r["user_ms"]) + float(r["kernel_ms"])
        start = sum(n * cost[i] for i, n in counts.items() if i in cost)
        print("\n%s: %s; start-up above the floor %.1f s of %.1f s CPU (%.1f%%)" % (
            os.path.basename(path), ", ".join("%s x%d" % (i, n) for i, n in counts.most_common() if i in cost),
            start / 1000, cpu / 1000, 100 * start / cpu if cpu else 0))


if __name__ == "__main__":
    main()
