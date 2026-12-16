#!/usr/bin/env python3
"""Zap's PGO build: an instrumented build, a training run on Zap's own sources, llvm-profdata merge, then the profile
build.

Usage: pgo.py --out BUILD [--train RUN,...] [--jobs N] [--option MODE]... [--keep]
       pgo.py --out BUILD --profile FILE [--jobs N] [--option MODE]...

1. instrument  build.cmd (build.sh) --out BUILD/instrument --option instrument: every program counts with compiler-rt's
               profile runtime (rules/profile.txt). No LTO: the profile matches the functions of an LTO build too.
2. train       training.py's corpus with that toolchain, in BUILD/training: a slice of this checkout built by Zap's
               build tool with full LTO for the host, AArch64 code for Linux, Windows and macOS, and the build tool
               itself, freestanding, with full LTO. A profile trained on one host serves that host's build (Windows
               names a function with internal linkage by its source path, so the profile build runs in this
               checkout). Every process merges its counts at exit into BUILD/profiles/<pool>.profraw
               (LLVM_PROFILE_FILE, a pool of seven files per image, as the rules' default: with one, the processes
               wait for each other's merges). ZAP_POOL=0: a compile worker of the build tool's pool ends without its
               exit hook, so it would write nothing.
3. merge       the instrumented llvm-profdata merges the pool into BUILD/zap.profdata (a full profile: what the
               training never ran is optimised for size).
4. profile     build.cmd (build.sh) --out BUILD --option profile and the --option MODEs (the release: lto_full), which
               reads BUILD/zap.profdata. The toolchain lands in BUILD/toolchain. A new profile empties BUILD/tree
               first: the compile commands name the profile but do not change with it.

--profile FILE skips steps 1 to 3 and builds with FILE (a published profile of the same commit and host). A training
is exact but not repeatable byte for byte (the address layout changes the compiler's hash-table probes), so a release
is rebuilt from its published profile, never from a new training. --train names a subset of training.py's runs
(slice, aarch64, tool), for a short check of the driver. --keep leaves BUILD/instrument, the training's outputs and
the raw profiles.
"""

import argparse
import glob
import os
import shutil
import subprocess
import sys
import time

import training

HERE = os.path.dirname(os.path.abspath(__file__))
WINDOWS = os.name == "nt"


def say(text):
    print("pgo: " + text, flush=True)


def run(command, **kwargs):
    start = time.monotonic()
    code = subprocess.run(command, **kwargs).returncode
    if code:
        sys.exit("pgo: failed (exit %d): %s" % (code, " ".join(command)))
    return time.monotonic() - start


def zap_build(out, jobs, options):
    """Zap's build tool on this checkout, into out."""
    script = os.path.join(HERE, "build.cmd" if WINDOWS else "build.sh")
    command = (["cmd", "/c", script] if WINDOWS else [script]) + ["--out", out]
    if jobs:
        command += ["--jobs", str(jobs)]
    for option in options:
        command += ["--option", option]
    # A stray LLVM_PROFILE_FILE would send an instrumented build's tablegens elsewhere.
    env = {k: v for k, v in os.environ.items() if k != "LLVM_PROFILE_FILE"}
    return run(command, env=env)


def train(build, jobs, runs, keep):
    profiles = os.path.join(build, "profiles")
    shutil.rmtree(profiles, ignore_errors=True)
    env = dict(os.environ, ZAP_POOL="0", LLVM_PROFILE_FILE=os.path.normpath(os.path.join(profiles, "%7m.profraw")))
    start = time.monotonic()
    training.train(os.path.join(build, "instrument", "toolchain"), os.path.join(build, "training"), runs, jobs, env,
                   keep)
    say("trained on %s (%.0f s)" % (", ".join(runs), time.monotonic() - start))
    return profiles


def merge(build, profiles):
    raw = sorted(glob.glob(os.path.join(profiles, "*.profraw")))
    if not raw:
        sys.exit("pgo: the training wrote no profile in " + profiles)
    profdata = os.path.join(build, "instrument", "toolchain", "bin", "llvm-profdata" + (".exe" if WINDOWS else ""))
    out = os.path.join(build, "zap.profdata")
    env = {k: v for k, v in os.environ.items() if k != "LLVM_PROFILE_FILE"}
    run([profdata, "merge", "-o", out] + raw, env=env)
    say("merged %d raw profiles (%d MB) into %s (%d MB)" % (
        len(raw), sum(os.path.getsize(p) for p in raw) >> 20, out, os.path.getsize(out) >> 20))


def new_profile(build):
    """A new BUILD/zap.profdata changes no compile command, so the build tool would keep the objects compiled with
    the old one, and the LTO links refuse objects with two profile summaries: the tree of a build directory that has
    one starts again."""
    shutil.rmtree(os.path.join(build, "tree"), ignore_errors=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True)
    ap.add_argument("--profile", help="build with this profile instead of training one")
    ap.add_argument("--train", help="a subset of the training runs: " + ", ".join(training.RUNS))
    ap.add_argument("--jobs", type=int)
    ap.add_argument("--option", action="append", default=[])
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()
    if "instrument" in args.option or "profile" in args.option:
        ap.error("--option instrument and profile are this script's steps")
    runs = [r for r in training.RUNS if not args.train or r in args.train.split(",")]
    if not runs:
        ap.error("--train names none of " + ", ".join(training.RUNS))
    if args.profile and args.train:
        ap.error("--train trains a profile, --profile builds with one")
    build = os.path.abspath(args.out)
    os.makedirs(build, exist_ok=True)
    if args.profile:
        # The profile can already be the build's own (a rebuild with the profile of an earlier run).
        profile = os.path.join(build, "zap.profdata")
        if not (os.path.exists(profile) and os.path.samefile(args.profile, profile)):
            shutil.copyfile(args.profile, profile)
            new_profile(build)
    else:
        say("instrumented build (%.0f s)" % zap_build(os.path.join(build, "instrument"), args.jobs, ["instrument"]))
        profiles = train(build, args.jobs, runs, args.keep)
        merge(build, profiles)
        new_profile(build)
        if not args.keep:
            for path in (os.path.join(build, "instrument"), os.path.join(build, "training"), profiles):
                shutil.rmtree(path, ignore_errors=True)
    say("profile build (%.0f s)" % zap_build(build, args.jobs, ["profile"] + args.option))
    return 0


if __name__ == "__main__":
    sys.exit(main())
