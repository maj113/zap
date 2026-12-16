#!/usr/bin/env python3
"""Differential testing: random UB-free C programs (gen.py) built by two toolchains at several optimization levels,
with and without LTO; every build of a program must print the same checksum.

Usage: difftest.py --zap TOOLCHAIN --pin TOOLCHAIN --seeds FIRST-LAST --scratch DIR [--jobs N]
                   [--linux-seeds FIRST-LAST] [--out RESULTS.json]

TOOLCHAIN is a directory with bin/clang.exe (utils/zap/build's BUILD_DIR/toolchain, or a Zap
release). Each seed is built for x86-64 Windows with the MSVC runtime at -O0, -O2 and -Oz, each with and without
-flto, and at -O2 -flto with interprocedural register allocation, the machine outliner and no unwind tables (on
Windows also the internal call contract), by both toolchains (14 programs), and run here. The seeds of
--linux-seeds are also built for x86-64 and AArch64 Linux, without a C library (runtime.h's system calls), into
SCRATCH/linux/<target>/<seed>/; the script
SCRATCH/linux/run.sh runs them all under WSL (AArch64 through qemu-user's binfmt) and prints each seed whose
builds disagree. RESULTS.json lists each seed whose Windows builds disagree (with every build's output) or that
failed to build; such a seed's directory is kept, the others are deleted. Exit status 0 when nothing disagreed.
"""

import argparse
import json
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from gen import Gen  # noqa: E402

OPTS = ("-O0", "-O2", "-Oz")
COMMON = ["-std=c11", "-ffp-contract=off", "-w", "-fno-ident"]
LINUX = {"linux-x64": "x86_64-linux-gnu", "linux-arm64": "aarch64-linux-gnu"}
# The link-time code generation options of the "ipra" variant (-O2 -flto).
IPRA = ["-enable-ipra", "-enable-machine-outliner", "-enable-shrink-wrap=true"]


def variants(tools):
    for tool in tools:
        for opt in OPTS:
            for lto in (False, True):
                yield tool, opt, lto
        yield tool, "ipra", True


def name(tool, opt, lto):
    return "%s%s%s" % (tool, opt, "-lto" if lto else "")


def build(clang, target, opt, lto, src, out, cwd, hosted):
    flags = [opt]
    if opt == "ipra":
        link = IPRA + (["-x86-internal-cc"] if hosted else [])
        flags = ["-O2", "-fno-asynchronous-unwind-tables"] + ["-Wl,--mllvm=" + o for o in link]
    cmd = [clang, "--target=" + target] + flags + COMMON + ["-I", HERE, src, "-o", out, "-fuse-ld=lld"]
    if lto:
        cmd.append("-flto")
    if hosted:
        cmd += ["-DDIFFTEST_HOSTED", "-mno-incremental-linker-compatible", "-Wl,--brepro"]
    else:
        cmd += ["-ffreestanding", "-fno-stack-protector", "-nostdlib", "-static", "-Wl,-e,difftest_start",
                "-Wl,--build-id=none"]
        if target.startswith("aarch64"):
            cmd.append("-mno-outline-atomics")
    p = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, errors="replace", timeout=600)
    return p.returncode, (p.stdout + p.stderr)[-2000:]


def one(seed, args, tools):
    """Builds and runs one seed; returns None when every Windows build agrees, else a record."""
    work = os.path.join(args.scratch, "win", str(seed))
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    src = os.path.join(work, "p.c")
    with open(src, "w", newline="\n") as f:
        f.write(Gen(seed).program())
    outputs, failures = {}, {}
    for tool, opt, lto in variants(tools):
        key = name(tool, opt, lto)
        exe = os.path.join(work, key + ".exe")
        rc, log = build(tools[tool], "x86_64-pc-windows-msvc", opt, lto, src, exe, work, True)
        if rc:
            failures[key] = log
            continue
        try:
            p = subprocess.run([exe], capture_output=True, text=True, timeout=30)
            outputs[key] = p.stdout.strip() if p.returncode == 0 else "exit %d" % p.returncode
        except subprocess.TimeoutExpired:
            outputs[key] = "timeout"
    if seed in args.linux:
        for plat, target in LINUX.items():
            dest = os.path.join(args.scratch, "linux", plat, str(seed))
            os.makedirs(dest, exist_ok=True)
            for tool, opt, lto in variants(tools):
                key = name(tool, opt, lto)
                rc, log = build(tools[tool], target, opt, lto, src, os.path.join(dest, key), dest, False)
                if rc:
                    failures["%s/%s" % (plat, key)] = log
    agree = len(set(outputs.values())) <= 1
    if agree and not failures:
        shutil.rmtree(work, ignore_errors=True)
        return None
    return {"seed": seed, "outputs": outputs, "failures": failures, "dir": work}


RUN_SH = r"""#!/bin/sh
# Runs every Linux build of difftest.py and prints each seed whose builds disagree.
cd "$(dirname "$0")"
bad=0
for plat in linux-x64 linux-arm64; do
  [ -d "$plat" ] || continue
  for seed in $(ls "$plat" | sort -n); do
    outs=""
    for exe in "$plat/$seed"/*; do
      outs="$outs$(basename "$exe")=$(timeout 30 "./$exe" 2>&1 || echo "exit $?")
"
    done
    if [ "$(printf '%s' "$outs" | sed 's/^[^=]*=//' | sort -u | wc -l)" -gt 1 ]; then
      bad=$((bad + 1))
      echo "DIFF $plat seed $seed"
      printf '%s' "$outs" | sed 's/^/  /'
    fi
  done
done
echo "difftest linux: $bad disagreeing seeds"
"""


def seeds(text):
    first, _, last = text.partition("-")
    return range(int(first), int(last or first) + 1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--zap", required=True)
    ap.add_argument("--pin", required=True)
    ap.add_argument("--seeds", required=True)
    ap.add_argument("--linux-seeds", default="")
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--jobs", type=int, default=5)
    ap.add_argument("--out", default="")
    args = ap.parse_args()
    args.scratch = os.path.abspath(args.scratch)
    args.linux = set(seeds(args.linux_seeds)) if args.linux_seeds else set()
    tools = {t: os.path.join(os.path.abspath(d), "bin", "clang.exe") for t, d in (("zap", args.zap), ("pin", args.pin))}
    os.makedirs(os.path.join(args.scratch, "linux"), exist_ok=True)
    with open(os.path.join(args.scratch, "linux", "run.sh"), "w", newline="\n") as f:
        f.write(RUN_SH)
    found, done = [], 0
    todo = list(seeds(args.seeds))
    with ThreadPoolExecutor(args.jobs) as pool:
        for r in pool.map(lambda s: one(s, args, tools), todo):
            done += 1
            if r:
                found.append(r)
                print("difftest: seed %d: %s" % (r["seed"], "build failure" if r["failures"] else "DIFF"),
                      flush=True)
            if done % 100 == 0:
                print("difftest: %d/%d seeds, %d findings" % (done, len(todo), len(found)), flush=True)
    if args.out:
        with open(args.out, "w") as f:
            json.dump(found, f, indent=1)
    print("difftest: %d seeds, %d disagree or fail to build" % (len(todo), len(found)))
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
