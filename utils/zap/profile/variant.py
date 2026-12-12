#!/usr/bin/env python3
"""ZapProfile: builds Zap with ZapBuild's recipe (utils/zap/build.py) in one of three measurement variants.

Usage: variant.py VARIANT BUILD_DIR [--source WORKTREE] [--monitor OUT.tsv] [--jobs N] [--no-install]

  release    the recipe unchanged: the configuration whose times are reported.
  trace      the recipe plus the host compiler's -ftime-trace: one JSON per object (front end, template
             instantiation, header and back-end costs of Zap's own sources).
  debuginfo  the recipe plus /Z7, unwind tables (LLVM_PE_NO_UNWIND_TABLES=OFF, so stacks can be walked) and
             /DEBUG /OPT:REF /OPT:ICF (PDBs, the release's section garbage collection and folding), without
             /OPT:LLDBRANCHRELAX (lld-link refuses it with /DEBUG): the binaries zapprof.exe samples. Times are
             never taken from it.

The recipe configures; this script then overrides only the cache entries the variant changes, runs ninja (under
zapprof.exe's job monitor with --monitor, which records CPU, cycles and peak memory of every process) and
installs the toolchain like build.py (BUILD_DIR/build, BUILD_DIR/toolchain). The caller holds the build slot
(slot_take for building, slot_take_all for a timed run).
"""

import argparse
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import build as recipe  # noqa: E402  utils/zap/build.py

VARIANTS = ("release", "trace", "debuginfo")


def cache_value(build, name):
    with open(os.path.join(build, "CMakeCache.txt"), encoding="utf-8") as f:
        for line in f:
            m = re.match(r"%s:[A-Z]+=(.*)$" % re.escape(name), line.rstrip("\n"))
            if m:
                return m.group(1)
    return ""


def overrides(variant, build):
    if variant == "release":
        return []
    c, cxx = cache_value(build, "CMAKE_C_FLAGS"), cache_value(build, "CMAKE_CXX_FLAGS")
    if variant == "trace":
        extra = " /clang:-ftime-trace /clang:-ftime-trace-granularity=100"
        return ["-DCMAKE_C_FLAGS=" + c + extra, "-DCMAKE_CXX_FLAGS=" + cxx + extra]
    # lld-link refuses /OPT:LLDBRANCHRELAX with /DEBUG: the variant's branches keep their long forms.
    link = cache_value(build, "CMAKE_EXE_LINKER_FLAGS").replace("/OPT:LLDBRANCHRELAX", "")
    return ["-DCMAKE_C_FLAGS=" + c + " /Z7", "-DCMAKE_CXX_FLAGS=" + cxx + " /Z7",
            "-DCMAKE_EXE_LINKER_FLAGS=" + link + " /DEBUG /OPT:REF /OPT:ICF", "-DLLVM_PE_NO_UNWIND_TABLES=OFF"]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("variant", choices=VARIANTS)
    parser.add_argument("build_dir")
    parser.add_argument("--source", default=os.path.dirname(os.path.dirname(os.path.dirname(HERE))))
    parser.add_argument("--host", default=recipe.BOOTSTRAP)
    parser.add_argument("--monitor", help="run ninja under zapprof.exe run, writing this TSV")
    parser.add_argument("--zapprof", default=os.path.join(HERE, "zapprof.exe"))
    parser.add_argument("--jobs", type=int, default=int(os.environ.get("SLOT_JOBS", "5")),
                        help="ninja -j (default: $SLOT_JOBS of slot.sh, else 5)")
    parser.add_argument("--no-install", action="store_true")
    args = parser.parse_args()

    source = os.path.abspath(args.source)
    build = os.path.join(os.path.abspath(args.build_dir), "build")
    env = recipe.msvc_environment()
    if not os.path.exists(os.path.join(build, "build.ninja")):
        recipe.configure(source, build, env, args.host, {"lto": None, "profile": None, "instrument": False},
                         args.jobs)
        extra = overrides(args.variant, build)
        if extra:
            subprocess.run(["cmake", build] + extra, env=env, check=True, stdout=subprocess.DEVNULL)
            with open(os.path.join(build, "zap-variant.txt"), "w") as f:
                f.write(args.variant + "\n")
    ninja = ["ninja", "-C", build, "-j", str(args.jobs)] + recipe.TARGETS
    if args.monitor:
        ninja = [args.zapprof, "run", os.path.abspath(args.monitor), "--"] + ninja
    start = time.monotonic()
    if subprocess.run(ninja, env=env).returncode:
        sys.exit("variant: ninja failed")
    print("variant: %s ninja %.1f s" % (args.variant, time.monotonic() - start), flush=True)
    if not args.no_install:
        recipe.install(source, build, os.path.join(os.path.abspath(args.build_dir), "toolchain"), env)
    return 0


if __name__ == "__main__":
    sys.exit(main())
