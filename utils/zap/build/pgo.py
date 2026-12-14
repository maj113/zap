#!/usr/bin/env python3
"""Zap's PGO build: an instrumented build, a training run on the reference app, llvm-profdata merge, then the profile build.

Usage: pgo.py --out BUILD --refapp CHECKOUT [--train RUN,...] [--jobs N] [--option MODE]... [--keep]
       pgo.py --out BUILD --profile FILE [--jobs N] [--option MODE]...

1. instrument  build.cmd (build.sh) --out BUILD/instrument --option instrument: every program counts with compiler-rt's
               profile runtime (rules/profile.txt). No LTO: the profile matches the functions of an LTO build too.
2. train       the reference app's clients built with that toolchain from empty build directories, as utils/zap/identity.py builds
               them: on Windows the client and libapp.so, on Linux the Linux client. A profile trained on one
               host serves that host's build (Windows names a function with internal linkage by its source path, so
               the profile build runs in this checkout). Every process merges its counts at exit into
               BUILD/profiles/<pool>.profraw (LLVM_PROFILE_FILE, a pool of seven files per image, as the rules'
               default: with one, the processes wait for each other's merges). ZAP_POOL=0: a compile worker of the
               build tool's pool ends without its exit hook, so it would write nothing.
3. merge       the instrumented llvm-profdata merges the pool into BUILD/zap.profdata (a full profile: what the
               training never ran is optimised for size).
4. profile     build.cmd (build.sh) --out BUILD --option profile and the --option MODEs (the release: lto_thin), which
               reads BUILD/zap.profdata. The toolchain lands in BUILD/toolchain.

CHECKOUT is a the reference app checkout at the commit of training.json (CI checks it out there), or a the reference app repository: then
a detached worktree of that commit goes to BUILD/training/the reference app. The the reference app build reaches the toolchain through
BUILD/training/tc/<the reference app's pin tag>, so its build tool applies the pinned fork's options to Zap, as identity.py
does; Windows gets its own LOCALAPPDATA build-tool cache and Linux its own ZAP_TOOLCHAIN_CACHE. --profile FILE
skips steps 1 to 3 and builds with FILE (a published profile of the same commit and host). --train names a subset of
the host's runs (Release, Android; Linux), for a short check of the driver. --keep leaves BUILD/instrument, the
training trees and the raw profiles.
"""

import argparse
import glob
import json
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
WINDOWS = os.name == "nt"
# The training runs of each host: (name, the reference app build options). Android builds libapp.so, not the APK (which needs
# the Android SDK and a JDK).
RUNS = [("Release", []), ("Android", ["-Android", "the reference app"])] if WINDOWS else [("Linux", [])]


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


def git(checkout, *args):
    return subprocess.run(["git", "-C", checkout] + list(args), check=True, capture_output=True,
                          text=True).stdout.strip()


def training_checkout(refapp, training):
    """CHECKOUT at the pinned commit as is, else a detached worktree of the pin from that repository. A tree without
    .git (a git archive of the pin) is taken as is."""
    with open(os.path.join(HERE, "training.json")) as f:
        pin = json.load(f)["commit"]
    if not os.path.exists(os.path.join(refapp, ".git")):
        say("training on %s as given (no .git: taken to be the reference app %s)" % (refapp, pin[:10]))
        return os.path.abspath(refapp), pin
    if git(refapp, "rev-parse", "HEAD") == git(refapp, "rev-parse", pin + "^{commit}"):
        return os.path.abspath(refapp), pin
    path = os.path.join(training, "the reference app")
    if not os.path.exists(path):
        git(refapp, "worktree", "add", "--detach", path, pin)
    git(path, "checkout", "--quiet", "--detach", pin)
    return path, pin


def unlink_directory(link):
    """Removes a junction or symbolic link, never what it points to."""
    if os.path.lexists(link):
        os.rmdir(link) if WINDOWS else os.unlink(link)


def link_directory(link, target):
    """link -> target: a junction on Windows (no privilege needed), a symbolic link elsewhere."""
    unlink_directory(link)
    os.makedirs(os.path.dirname(link), exist_ok=True)
    if WINDOWS:
        run(["cmd", "/c", "mklink", "/J", os.path.normpath(link), os.path.normpath(target)],
            stdout=subprocess.DEVNULL)
    else:
        os.symlink(target, link)


def training_links(training):
    """The junctions or symbolic links training_env made."""
    links = glob.glob(os.path.join(training, "tc", "*"))
    return links + glob.glob(os.path.join(training, "appdata", "Zap-toolchain", "*"))


def training_env(training, toolchain, checkout, profiles):
    """The the reference app build's environment: the toolchain under the reference app's pin tag, its own build-tool cache, the profile
    pool, no compile pool."""
    with open(os.path.join(checkout, "tools", "llvm_toolchain.json")) as f:
        tag = json.load(f)["tag"]
    link = os.path.join(training, "tc", tag)
    link_directory(link, toolchain)
    env = dict(os.environ, ZAP_LLVM_BIN=os.path.normpath(os.path.join(link, "bin")), ZAP_POOL="0",
               LLVM_PROFILE_FILE=os.path.normpath(os.path.join(profiles, "%7m.profraw")))
    if WINDOWS:
        # build.cmd keeps one launcher for every checkout in LOCALAPPDATA: this run's own, beside junctions to the
        # real cache's toolchains (the Zap bootstrap among them).
        real = os.path.join(os.environ["LOCALAPPDATA"], "Zap-toolchain")
        local = os.path.join(training, "appdata")
        cache = os.path.join(local, "Zap-toolchain")
        os.makedirs(cache, exist_ok=True)
        for name in os.listdir(real) if os.path.isdir(real) else []:
            if name != "build-tool" and not os.path.lexists(os.path.join(cache, name)):
                link_directory(os.path.join(cache, name), os.path.join(real, name))
        shutil.rmtree(os.path.join(cache, "build-tool"), ignore_errors=True)
        env["LOCALAPPDATA"] = os.path.normpath(local)
    else:
        env["ZAP_TOOLCHAIN_CACHE"] = os.path.join(training, "cache")
        env["ZAP_LINUX_BUILD"] = os.path.join(training, "the reference app-build", "Linux")
    return env


def train(build, refapp, jobs, runs):
    training = os.path.join(build, "training")
    profiles = os.path.join(build, "profiles")
    shutil.rmtree(profiles, ignore_errors=True)
    checkout, pin = training_checkout(refapp, training)
    env = training_env(training, os.path.join(build, "instrument", "toolchain"), checkout, profiles)
    for name, options in runs:
        # build.cmd's build directory is CHECKOUT/../the reference app-build/NAME; build.sh's ZAP_LINUX_BUILD
        tree = env.get("ZAP_LINUX_BUILD") or os.path.join(os.path.dirname(checkout), "the reference app-build", name)
        shutil.rmtree(tree, ignore_errors=True)
        command = ["cmd", "/c", "tools\\build.cmd"] if WINDOWS else ["sh", "tools/build.sh"]
        command += options + (["--jobs", str(jobs)] if jobs else [])
        seconds = run(command, cwd=checkout, env=env)
        say("trained on the reference app %s %s (%.0f s)" % (pin[:10], name, seconds))
        shutil.rmtree(tree, ignore_errors=True)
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


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True)
    ap.add_argument("--refapp", help="a the reference app checkout at training.json's commit, or a the reference app repository")
    ap.add_argument("--profile", help="build with this profile instead of training one")
    ap.add_argument("--train", help="a subset of the host's training runs: " + ", ".join(n for n, _ in RUNS))
    ap.add_argument("--jobs", type=int)
    ap.add_argument("--option", action="append", default=[])
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()
    if bool(args.refapp) == bool(args.profile):
        ap.error("give --refapp (train) or --profile (a trained profile)")
    if "instrument" in args.option or "profile" in args.option:
        ap.error("--option instrument and profile are this script's steps")
    runs = [r for r in RUNS if not args.train or r[0] in args.train.split(",")]
    if not runs:
        ap.error("--train names none of " + ", ".join(n for n, _ in RUNS))
    build = os.path.abspath(args.out)
    os.makedirs(build, exist_ok=True)
    if args.profile:
        # The profile can already be the build's own (a rebuild with the profile of an earlier run).
        profile = os.path.join(build, "zap.profdata")
        if not (os.path.exists(profile) and os.path.samefile(args.profile, profile)):
            shutil.copyfile(args.profile, profile)
    else:
        say("instrumented build (%.0f s)" % zap_build(os.path.join(build, "instrument"), args.jobs, ["instrument"]))
        profiles = train(build, args.refapp, args.jobs, runs)
        merge(build, profiles)
        if not args.keep:
            training = os.path.join(build, "training")
            if os.path.isdir(os.path.join(training, "the reference app")):
                subprocess.run(["git", "-C", args.refapp, "worktree", "remove", "--force",
                                os.path.join(training, "the reference app")], check=False)
            for link in training_links(training):
                if os.path.basename(link) != "build-tool":
                    unlink_directory(link)
            for path in (os.path.join(build, "instrument"), training, profiles):
                shutil.rmtree(path, ignore_errors=True)
    say("profile build (%.0f s)" % zap_build(build, args.jobs, ["profile"] + args.option))
    return 0


if __name__ == "__main__":
    sys.exit(main())
