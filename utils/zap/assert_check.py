#!/usr/bin/env python3
"""Zap assertions check: do the files a change touches still compile with assertions on?

Zap's builds define NDEBUG, so code that only assertions compile (assert() arguments, #ifndef NDEBUG
blocks, LLVM_DEBUG) is never built and a deletion can leave it calling something that is gone. This runs
a syntax-only compile (clang-cl /Zs) without NDEBUG over

  - the C and C++ sources changed in BASE..HEAD, and
  - the sources of the build that directly #include a header changed in BASE..HEAD,

using the build's own commands (BUILD_DIR/tree/compile_commands.json) with the precompiled header
replaced by its source header. A file that fails without NDEBUG is compiled once more with it; only
files that compile with NDEBUG and fail without it are reported (the others are not about assertions).

Usage: assert_check.py --build BUILD_DIR [--root DIR] --base REV [--head REV] [--jobs N]
  --root is the source checkout the build used (default: this checkout); --head defaults to HEAD.
Exit status: 0 clean, 1 assertion-only failures found.
"""

import argparse
import json
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

SOURCE = re.compile(r"\.(c|cc|cpp)$")
HEADER = re.compile(r"\.(h|inc|def)$")
INCLUDE = re.compile(rb'^\s*#\s*include\s*[<"]([^>"]+)[>"]', re.M)


def git(root, *args):
    return subprocess.run(["git", "-C", root, *args], check=True, capture_output=True,
                          text=True).stdout


def command_of(entry):
    if "command" in entry:
        return entry["command"]
    return subprocess.list2cmdline(entry["arguments"])


def syntax_command(cmd, asserts):
    # The PCH was built with NDEBUG: include its source header instead.
    cmd = re.sub(r'\s/Yu\S+|\s/Fp\S+|\s/Fo\S+|\s-clang:-MD|\s-clang:-MF\S+', "", cmd)
    cmd = cmd.replace(" -c ", " /Zs ")
    if asserts:
        cmd = cmd.replace(" /DNDEBUG", " /UNDEBUG").replace(" -DNDEBUG", " -UNDEBUG")
    return cmd


def compile_ok(entry, asserts):
    r = subprocess.run(syntax_command(command_of(entry), asserts), shell=True,
                       cwd=entry["directory"], capture_output=True, text=True)
    return r.returncode == 0, r.stdout + r.stderr


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--build", required=True)
    p.add_argument("--root", default=os.path.dirname(os.path.dirname(os.path.dirname(
        os.path.abspath(__file__)))))
    p.add_argument("--base", required=True)
    p.add_argument("--head", default="HEAD")
    p.add_argument("--jobs", type=int, default=2)
    a = p.parse_args()

    root = os.path.abspath(a.root)
    changed = git(root, "diff", "--name-only", "--diff-filter=AMRD", f"{a.base}..{a.head}").split()
    sources = {f for f in changed if SOURCE.search(f)}
    headers = {os.path.basename(f) for f in changed if HEADER.search(f)}

    with open(os.path.join(a.build, "tree", "compile_commands.json")) as f:
        db = json.load(f)
    by_file = {}
    for e in db:
        path = os.path.normpath(e["file"])
        rel = os.path.relpath(path, root).replace("\\", "/") if path.lower().startswith(
            root.lower()) else None
        if rel and not rel.startswith(".."):
            by_file[rel] = e

    selected = {f for f in sources if f in by_file}
    if headers:
        for rel in by_file:
            if rel in selected:
                continue
            try:
                with open(os.path.join(root, rel), "rb") as f:
                    text = f.read()
            except OSError:
                continue
            for inc in INCLUDE.findall(text):
                if os.path.basename(inc.decode(errors="replace")) in headers:
                    selected.add(rel)
                    break

    files = sorted(selected)
    print(f"assert_check: {len(files)} files ({len(sources)} changed sources, "
          f"{len(headers)} changed headers)", flush=True)

    def check(rel):
        ok, out = compile_ok(by_file[rel], asserts=True)
        if ok:
            return None
        ok_release, _ = compile_ok(by_file[rel], asserts=False)
        return (rel, out) if ok_release else None

    failures = []
    with ThreadPoolExecutor(a.jobs) as pool:
        for result in pool.map(check, files):
            if result:
                failures.append(result)
                rel, out = result
                print(f"FAIL {rel}\n{out.strip()[-2000:]}\n", flush=True)
    print(f"assert_check: {len(failures)} assertion-only failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
