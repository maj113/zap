#!/usr/bin/env python3
"""The release mode, checked between releases: Zap built as zap-release.yml builds it, then audited and smoke-tested.

Usage: release_check.py --tree DIR --profile FILE [--jobs N] [--wsl] [--slot NAME | --no-slot]

The release builds each toolchain with pgo.py: a profile build with --option lto_thin (ThinLTO, -O3 back ends). The
identity gate builds only the default mode, so a change that breaks only the release mode (a symbol that LTO drops,
an option that only ThinLTO passes) shows first in the release workflow. This script builds that mode into DIR, a
persistent tree: each run is an incremental build of the checkout, with the tree's object files and ThinLTO cache.

FILE is a profile of this host, as pgo.py's training writes it (BUILD/zap.profdata) or the release publishes it
(zap-x86_64-<host>.profdata.xz, unpacked). It goes to DIR/zap.profdata only when its bytes differ, because the build
recompiles every source when that file changes. A profile of an older commit still builds: functions that changed
since then are optimised without their counts. Train a new one with pgo.py when the release does.

Steps, in one build slot (see slot.py), stopping at the first failure:
1. build     pgo.py --out DIR --profile DIR/zap.profdata --option lto_thin (build.cmd, or build.sh on Linux).
2. imports   audit_imports.py DIR/toolchain/bin: only ntdll, kernel32 and kernelbase (Linux: libc.so.6 up to
             GLIBC_2.34).
3. loads     check_loads.py DIR/toolchain/bin (Windows): the same DLLs at run time.
4. smoke     smoke/smoke.py --toolchain DIR/toolchain against golden.txt (--wsl: also the Linux x86-64 programs).
Prints each step's time and the toolchain's image sizes. Exit status 0 when every step passes.
"""

import argparse
import filecmp
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from slot import SLOT_JOBS, NoSlot, Slot  # noqa: E402

WINDOWS = os.name == "nt"
PROGRAMS = ("clang", "lld-link" if WINDOWS else "ld.lld", "llvm-ar", "llvm-profdata")


def step(name, command):
    print("release_check: %s: %s" % (name, " ".join(command)), flush=True)
    start = time.monotonic()
    code = subprocess.run(command).returncode
    print("release_check: %s %s (%.0f s)" % (name, "passed" if code == 0 else "FAILED (exit %d)" % code,
                                             time.monotonic() - start), flush=True)
    return code == 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--tree", required=True, help="the persistent build directory")
    ap.add_argument("--profile", required=True, help="a profile of this host (zap.profdata)")
    ap.add_argument("--jobs", type=int, default=SLOT_JOBS)
    ap.add_argument("--wsl", action="store_true", help="smoke: also run the Linux x86-64 programs with wsl")
    ap.add_argument("--slot", default="release_check", help="the name on the build slot")
    ap.add_argument("--no-slot", action="store_true", help="the caller holds a slot already")
    args = ap.parse_args()
    tree = os.path.abspath(args.tree)
    os.makedirs(tree, exist_ok=True)
    profile = os.path.join(tree, "zap.profdata")
    if not (os.path.exists(profile) and filecmp.cmp(args.profile, profile, shallow=False)):
        shutil.copyfile(args.profile, profile)
    bin_dir = os.path.join(tree, "toolchain", "bin")
    python = sys.executable
    steps = [("build", [python, "-u", os.path.join(HERE, "build", "pgo.py"), "--out", tree, "--profile", profile,
                        "--jobs", str(args.jobs), "--option", "lto_thin"]),
             ("imports", [python, os.path.join(HERE, "audit_imports.py"), bin_dir])]
    if WINDOWS:
        steps.append(("loads", [python, os.path.join(HERE, "check_loads.py"), bin_dir]))
    steps.append(("smoke", [python, os.path.join(HERE, "smoke", "smoke.py"), "--toolchain",
                            os.path.join(tree, "toolchain"), "--jobs", str(args.jobs), "--scratch",
                            os.path.join(tree, "smoke")] + (["--wsl"] if args.wsl else [])))
    with NoSlot() if args.no_slot else Slot(args.slot):
        for name, command in steps:
            if not step(name, command):
                return 1
    suffix = ".exe" if WINDOWS else ""
    for program in PROGRAMS:
        path = os.path.join(bin_dir, program + suffix)
        print("release_check: %-13s %12s bytes" % (program, format(os.path.getsize(path), ",")), flush=True)
    print("release_check: the release mode builds and passes the audits and the smoke suite", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
