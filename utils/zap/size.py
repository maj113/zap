#!/usr/bin/env python3
"""Files and lines per directory for git revisions, as a Markdown table.

Usage: size.py REV [REV...] [--root DIR] [--depth N]
Directories are cut at depth 2 under llvm/, clang/, lld/ and compiler-rt/, at
depth 1 elsewhere (--depth changes the first). Lines count newline bytes of
every blob, so binary files count too.
"""

import argparse
import os
import subprocess

PROJECTS = ("llvm", "clang", "lld", "compiler-rt")


def group(path, depth):
    parts = path.split("/")
    if len(parts) == 1:
        return "(top level)"
    d = depth if parts[0] in PROJECTS else 1
    return "/".join(parts[:min(d, len(parts) - 1)])


def measure(root, rev, depth):
    out = subprocess.run(["git", "-C", root, "ls-tree", "-r", "-z", rev], capture_output=True,
                         check=True).stdout.decode()
    entries = []
    for e in out.split("\0"):
        if e:
            meta, path = e.split("\t", 1)
            mode, kind, sha = meta.split()
            if kind == "blob":
                entries.append((sha, path))
    req = "".join(sha + "\n" for sha, _ in entries).encode()
    data = subprocess.run(["git", "-C", root, "cat-file", "--batch"], input=req, capture_output=True,
                          check=True).stdout
    stats, pos = {}, 0
    for _, path in entries:
        nl = data.index(b"\n", pos)
        size = int(data[pos:nl].split()[2])
        lines = data.count(b"\n", nl + 1, nl + 1 + size)
        pos = nl + 1 + size + 1
        g = group(path, depth)
        f, l = stats.get(g, (0, 0))
        stats[g] = (f + 1, l + lines)
    return stats


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("revs", nargs="+")
    ap.add_argument("--root", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
    ap.add_argument("--depth", type=int, default=2)
    opt = ap.parse_args()
    cols = [measure(opt.root, r, opt.depth) for r in opt.revs]
    keys = sorted(set().union(*cols), key=lambda k: -cols[0].get(k, (0, 0))[1])
    head = "| Directory | " + " | ".join("%s files | %s lines" % (r, r) for r in opt.revs) + " |"
    print(head)
    print("|---|" + "---:|---:|" * len(opt.revs))
    total = [[0, 0] for _ in cols]
    for k in keys:
        row = []
        for i, c in enumerate(cols):
            f, l = c.get(k, (0, 0))
            total[i][0] += f
            total[i][1] += l
            row.append("%s | %s" % (format(f, ","), format(l, ",")))
        print("| %s | %s |" % (k, " | ".join(row)))
    print("| **total** | %s |" % " | ".join("**%s** | **%s**" % (format(f, ","), format(l, ","))
                                           for f, l in total))


if __name__ == "__main__":
    main()
