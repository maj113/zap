#!/usr/bin/env python3
"""ZapProfile: summarizes zapprof.exe process tables (zapprof run OUT.tsv, or the .tsv beside a sample profile).

Usage: procs.py TABLE.tsv [--top N]

Prints Markdown: the job's wall and CPU time, then per image the process count, CPU, wall, peak commit and page
faults, then the processes with the most CPU and the largest peak commit.
"""

import argparse
import collections
import os
import re


def read(path):
    rows, total = [], {}
    with open(path, encoding="utf-8", errors="replace") as f:
        header = f.readline().rstrip("\n").split("\t")
        for line in f:
            if line.startswith("#total"):
                total = dict(kv.split("=") for kv in line.rstrip("\n").split("\t")[1:])
                continue
            r = dict(zip(header, line.rstrip("\n").split("\t", len(header) - 1)))
            for k in ("wall_ms", "user_ms", "kernel_ms", "start_ms"):
                r[k] = float(r[k])
            for k in ("cycles", "peak_ws_kb", "peak_commit_kb", "faults"):
                r[k] = int(r[k])
            r["cpu_ms"] = r["user_ms"] + r["kernel_ms"]
            rows.append(r)
    return rows, total


def table(headers, rows):
    out = ["| " + " | ".join(headers) + " |", "|" + "|".join("---" if i == 0 else "---:" for i in
                                                            range(len(headers))) + "|"]
    out += ["| " + " | ".join(str(x) for x in r) + " |" for r in rows]
    return "\n".join(out)


def subject(cmdline):
    """What the process worked on: the output of a link, the source of a compile."""
    m = re.search(r"(?:/out:|\s-o\s+)(\S+)", cmdline, re.I)
    src = re.findall(r"(\S+\.(?:cpp|cc|c|S|rc|hlsl))(?=\s|\"|$)", cmdline)
    if src:
        return os.path.basename(src[-1].strip('"'))
    return os.path.basename(m.group(1).strip('"')) if m else cmdline[:60]


def summary(path, top=10):
    rows, total = read(path)
    cpu = sum(r["cpu_ms"] for r in rows)
    out = ["Wall %.1f s; CPU %.1f s (user %.1f s, kernel %.1f s; kernel %.0f%%); %s processes; peak commit of one "
           "process %.0f MB, of the whole job %.0f MB.\n" % (
               float(total["wall_ms"]) / 1000, cpu / 1000, float(total["user_ms"]) / 1000,
               float(total["kernel_ms"]) / 1000, 100 * float(total["kernel_ms"]) /
               (float(total["user_ms"]) + float(total["kernel_ms"])), total["processes"],
               int(total["peak_process_commit_kb"]) / 1024, int(total["peak_job_commit_kb"]) / 1024)]
    by_image = collections.defaultdict(list)
    for r in rows:
        by_image[r["image"]].append(r)

    def med(v):
        v = sorted(v)
        return v[len(v) // 2]
    out.append(table(["Image", "Processes", "CPU s", "Share", "Kernel share", "Wall sum s", "Median wall ms",
                      "Median peak commit MB", "Max peak commit MB", "Median page faults"],
                     [(img, len(v), "%.1f" % (sum(r["cpu_ms"] for r in v) / 1000),
                       "%.1f%%" % (100 * sum(r["cpu_ms"] for r in v) / cpu),
                       "%.0f%%" % (100 * sum(r["kernel_ms"] for r in v) / max(1, sum(r["cpu_ms"] for r in v))),
                       "%.1f" % (sum(r["wall_ms"] for r in v) / 1000), "%.0f" % med(r["wall_ms"] for r in v),
                       "%.0f" % (med(r["peak_commit_kb"] for r in v) / 1024),
                       "%.0f" % (max(r["peak_commit_kb"] for r in v) / 1024),
                       med(r["faults"] for r in v))
                      for img, v in sorted(by_image.items(), key=lambda kv: -sum(r["cpu_ms"] for r in kv[1]))]))
    out.append("\nProcesses by CPU:\n")
    out.append(table(["Image", "Subject", "CPU s", "Wall s", "Peak commit MB", "Peak working set MB"],
                     [(r["image"], subject(r["cmdline"]), "%.2f" % (r["cpu_ms"] / 1000), "%.2f" % (r["wall_ms"] / 1000),
                       "%.0f" % (r["peak_commit_kb"] / 1024), "%.0f" % (r["peak_ws_kb"] / 1024))
                      for r in sorted(rows, key=lambda r: -r["cpu_ms"])[:top]]))
    return "\n".join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("table")
    ap.add_argument("--top", type=int, default=10)
    args = ap.parse_args()
    print(summary(args.table, args.top))


if __name__ == "__main__":
    main()
