#!/usr/bin/env python3
"""ZapProfile: builds Zap with its build tool (utils/zap/build) in one of three measurement variants.

Usage: variant.py VARIANT BUILD_DIR [--source WORKTREE] [--monitor OUT.tsv] [--jobs N]

  release    the rules unchanged: the configuration whose times are reported.
  trace      the rules plus the host compiler's -ftime-trace (--option trace): one JSON beside each object (front
             end, template instantiation, header and back-end costs of Zap's own sources).
  debuginfo  the rules plus /Z7, unwind tables and /DEBUG /OPT:REF /OPT:ICF (PDBs, the release's section garbage
             collection and folding), without /OPT:LLDBRANCHRELAX (lld-link refuses it with /DEBUG)
             (--option debuginfo): the binaries zapprof.exe samples. Times are never taken from it.

It runs WORKTREE's utils/zap/build/build.cmd --out BUILD_DIR (under zapprof.exe's job monitor with --monitor,
which records CPU, cycles and peak memory of every process): the toolchain lands in BUILD_DIR/toolchain, the
build tree (objects, compile_commands.json, state.txt with each step's time) in BUILD_DIR/tree. The caller holds
the build slot (slot_take for building, slot_take_all for a timed run).
"""

import argparse
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))

VARIANTS = ("release", "trace", "debuginfo")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("variant", choices=VARIANTS)
    parser.add_argument("build_dir")
    parser.add_argument("--source", default=os.path.dirname(os.path.dirname(os.path.dirname(HERE))))
    parser.add_argument("--monitor", help="run the build under zapprof.exe run, writing this TSV")
    parser.add_argument("--zapprof", default=os.path.join(HERE, "zapprof.exe"))
    parser.add_argument("--jobs", type=int, default=int(os.environ.get("SLOT_JOBS", "5")),
                        help="parallel jobs (default: $SLOT_JOBS of slot.sh, else 5)")
    args = parser.parse_args()

    build = [os.environ.get("ComSpec", "cmd.exe"), "/c",
             os.path.join(os.path.abspath(args.source), "utils", "zap", "build", "build.cmd"),
             "--out", os.path.abspath(args.build_dir), "--jobs", str(args.jobs)]
    if args.variant != "release":
        build += ["--option", args.variant]
    if args.monitor:
        build = [args.zapprof, "run", os.path.abspath(args.monitor), "--"] + build
    start = time.monotonic()
    if subprocess.run(build).returncode:
        sys.exit("variant: the build failed")
    print("variant: %s build %.1f s" % (args.variant, time.monotonic() - start), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
