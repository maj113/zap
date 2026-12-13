#!/usr/bin/env python3
"""ZapProfile: where Zap's own build spends its time (item 1).

Usage:
  ownbuild.py steps BUILD [--monitor MONITOR.tsv] [--source WORKTREE]     ninja steps, CPU and memory
  ownbuild.py trace TRACE_BUILD [--source WORKTREE]                       host -ftime-trace aggregation
  ownbuild.py fanout BUILD [--source WORKTREE] [--jobs N]                 preprocessed lines per TU and header

BUILD is a variant.py BUILD_DIR/build (release: the timed run, with the MONITOR.tsv zapprof.exe wrote);
TRACE_BUILD the trace variant's. Every command prints Markdown tables for android/ZapProfile-p2.md.
"""

import argparse
import collections
import json
import multiprocessing
import os
import re
import shlex
import subprocess
import sys
import tempfile

import procs

HERE = os.path.dirname(os.path.abspath(__file__))
SOURCE = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
SUBGROUP = {"Target", "Transforms", "DebugInfo", "Frontend", "ExecutionEngine", "ToolChains", "TableGen"}


def norm(path):
    return os.path.normpath(path).replace("\\", "/")


def rel(path, root):
    p, r = norm(path).lower(), norm(root).lower().rstrip("/") + "/"
    return norm(path)[len(r):] if p.startswith(r) else None


def group(source_rel):
    """llvm/lib/CodeGen, llvm/lib/Target/X86, clang/lib/Sema, lld/COFF, llvm/utils/TableGen, ..."""
    parts = source_rel.split("/")
    if source_rel.startswith("build tree"):
        return source_rel
    if parts[0] == "lld":
        return "/".join(parts[:2])
    g = parts[:3]
    if len(parts) > 4 and parts[2] in SUBGROUP:
        g = parts[:4]
    return "/".join(g)


def read_ninja_log(build):
    """Output -> (start ms, end ms) of each build step. Ninja logs a line per output of a step, all with the same times
    and command hash; only the first is kept, so a step that writes several files counts once. That matters for
    TableGen: CMake lists every custom command output twice (relative and ${cmake_ninja_workdir}), and the instr-info,
    subtarget, register-info and asm-matcher generators write several files each."""
    entries = {}
    with open(os.path.join(build, ".ninja_log")) as f:
        for line in f:
            if line.startswith("#"):
                continue
            start, end, _, output, cmdhash = line.rstrip("\n").split("\t")
            entries[norm(output)] = (int(start), int(end), cmdhash)
    steps, seen = {}, set()
    for output, step in entries.items():
        if step not in seen:
            seen.add(step)
            steps[output] = step[:2]
    return steps


def compile_commands(build):
    with open(os.path.join(build, "compile_commands.json")) as f:
        entries = json.load(f)
    # Outputs relative to the build directory, as the ninja log names them.
    return {norm(os.path.relpath(os.path.join(e["directory"], e["output"]), build)): e for e in entries}


def table(headers, rows):
    out = ["| " + " | ".join(headers) + " |", "|" + "|".join("---" if i == 0 else "---:" for i in
                                                            range(len(headers))) + "|"]
    for r in rows:
        out.append("| " + " | ".join(str(x) for x in r) + " |")
    return "\n".join(out)


def pct(a, b):
    return "%.1f%%" % (100.0 * a / b) if b else "-"


def cmd_steps(args):
    steps = read_ninja_log(args.build)
    cc = compile_commands(args.build)
    kinds = collections.Counter()
    kind_ms = collections.Counter()
    groups = collections.defaultdict(lambda: [0, 0])
    tus = []
    for out, (s, e) in steps.items():
        ms = e - s
        if out in cc:
            src = rel(cc[out]["file"], args.source) or ("build tree: CMake precompiled headers"
                                                        if "cmake_pch" in cc[out]["file"] else cc[out]["file"])
            kind = "compile"
            g = group(src)
            groups[g][0] += ms
            groups[g][1] += 1
            tus.append((ms, src))
        elif out.endswith(".inc") or out.endswith(".h") or out.endswith(".def"):
            kind = "tablegen"
        elif out.endswith(".exe"):
            kind = "link exe"
        elif out.endswith(".lib"):
            kind = "archive"
        else:
            kind = "other"
        kinds[kind] += 1
        kind_ms[kind] += ms
    first = min(s for s, _ in steps.values())
    last = max(e for _, e in steps.values())
    total_ms = sum(kind_ms.values())
    print("## Zap's own build: ninja steps\n")
    print("Span of the ninja log: %.1f s; sum of step wall times %.1f s (%.1f-way parallel on average).\n" %
          ((last - first) / 1000, total_ms / 1000, total_ms / max(1, last - first)))
    print(table(["Step kind", "Steps", "Wall sum s", "Share"],
                [(k, kinds[k], "%.1f" % (kind_ms[k] / 1000), pct(kind_ms[k], total_ms)) for k in
                 sorted(kinds, key=lambda k: -kind_ms[k])]))
    tus.sort(reverse=True)
    print("\n### Slowest translation units (wall, ninja)\n")
    print(table(["#", "TU", "s"], [(i + 1, src, "%.1f" % (ms / 1000)) for i, (ms, src) in enumerate(tus[:40])]))
    ms_sorted = sorted(ms for ms, _ in tus)
    n = len(ms_sorted)
    if n:
        top10 = sum(ms_sorted[-max(1, n // 10):])
        print("\nTUs: %d; median %.2f s, p90 %.2f s, max %.1f s; the slowest 10%% take %s of compile time.\n" % (
            n, ms_sorted[n // 2] / 1000, ms_sorted[int(n * 0.9)] / 1000, ms_sorted[-1] / 1000,
            pct(top10, sum(ms_sorted))))
    ctot = sum(v[0] for v in groups.values())
    print("### Compile time by directory\n")
    print(table(["Directory", "TUs", "Compile s", "Share", "s/TU"],
                [(g, v[1], "%.1f" % (v[0] / 1000), pct(v[0], ctot), "%.2f" % (v[0] / 1000 / v[1])) for g, v in
                 sorted(groups.items(), key=lambda kv: -kv[1][0])[:45]]))
    tops = collections.Counter()
    for g, v in groups.items():
        tops["/".join(g.split("/")[:2]) if not g.startswith("lld") else "lld"] += v[0]
    print("\n" + table(["Top-level", "Compile s", "Share"],
                       [(g, "%.1f" % (ms / 1000), pct(ms, ctot)) for g, ms in tops.most_common()]))
    if args.monitor:
        rows, _ = procs.read(args.monitor)
        print("\n### Processes (zapprof.exe run)\n")
        print(procs.summary(args.monitor))
        links = [r for r in rows if r["image"] == "lld-link.exe" and re.search(r"/out:\S+\.exe", r["cmdline"],
                                                                               re.I)]
        print("\n### Links of executables\n")
        print(table(["Binary", "Wall s", "CPU s", "Peak commit MB", "Peak working set MB"],
                    [(re.search(r"/out:(\S+\.exe)", r["cmdline"], re.I).group(1), "%.2f" % (r["wall_ms"] / 1000),
                      "%.2f" % ((r["user_ms"] + r["kernel_ms"]) / 1000), "%.0f" % (r["peak_commit_kb"] / 1024),
                      "%.0f" % (r["peak_ws_kb"] / 1024)) for r in sorted(links, key=lambda r: -r["wall_ms"])]))
        compiles = [r for r in rows if r["image"] == "clang-cl.exe"]
        if compiles:
            mem = sorted(r["peak_commit_kb"] for r in compiles)
            print("\nCompiler processes: %d, peak commit median %.0f MB, p90 %.0f MB, max %.0f MB (%s)." % (
                len(mem), mem[len(mem) // 2] / 1024, mem[int(len(mem) * 0.9)] / 1024, mem[-1] / 1024,
                max(compiles, key=lambda r: r["peak_commit_kb"])["cmdline"].split()[-1]))


# ---- -ftime-trace ----

TOTALS = ("Total ExecuteCompiler", "Total Frontend", "Total Source", "Total ParseClass", "Total ParseTemplate",
          "Total InstantiateClass", "Total InstantiateFunction", "Total PerformPendingInstantiations",
          "Total CodeGen Function", "Total DebugType", "Total Backend", "Total Optimizer", "Total OptModule",
          "Total OptFunction", "Total CodeGenPasses", "Total RunPass", "Total RunLoopPass")


def template_name(detail):
    """std::vector<int>::push_back -> std::vector<>::push_back (arguments dropped, nesting kept)."""
    out, depth = [], 0
    for ch in detail:
        if ch == "<":
            if depth == 0:
                out.append("<>")
            depth += 1
        elif ch == ">":
            depth = max(0, depth - 1)
        elif depth == 0:
            out.append(ch)
    return "".join(out)


PASS_CONTAINER = re.compile(r"PassManager|Adaptor|DevirtSCCRepeatedPass|ModuleInlinerWrapperPass")


def demangle(name):
    """?run@AsmMatcherEmitter@?A0x1@@QEAA... -> AsmMatcherEmitter::run (enough to read the table)."""
    m = re.match(r"\?\??(\$?[\w$]+)@((?:[\w?$]+@)*)@", name)
    if not m:
        return name
    scopes = [s for s in m.group(2).split("@") if s and not s.startswith("?A0x")]
    return "::".join(reversed(scopes)) + "::" + m.group(1) if scopes else m.group(1)


def parse_trace(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        data = json.load(f)
    totals, headers, inst, inst_tpl, parse_cls, opt_fn, passes = (collections.Counter() for _ in range(7))
    counts = collections.Counter()
    events = data.get("traceEvents", [])
    sources = []
    for e in events:
        name, dur = e.get("name", ""), e.get("dur", 0)
        if name.startswith("Total "):
            totals[name] += dur
            continue
        if name == "Source" and e.get("ph") in ("b", "e"):
            sources.append((e["ts"], 0 if e["ph"] == "e" else 1, e.get("args", {}).get("detail", "")))
            continue
        if e.get("ph") != "X":
            continue
        detail = e.get("args", {}).get("detail", "")
        if name in ("InstantiateFunction", "InstantiateClass"):
            inst[name[11:] + " " + detail] += dur
            inst_tpl[template_name(detail)] += dur
            counts["tpl:" + template_name(detail)] += 1
        elif name == "ParseClass":
            parse_cls[detail] += dur
        elif name in ("OptFunction", "CodeGen Function"):
            opt_fn[demangle(detail)] += dur
        elif name == "RunPass":
            passes["codegen: " + detail] += dur
        elif (name.endswith("Pass") or name.endswith("Analysis")) and not PASS_CONTAINER.search(name):
            passes[name] += dur
    # Header parsing: nested async begin/end pairs; inclusive time under "incl:", own time (minus nested
    # headers) under the header itself.
    sources.sort()
    stack = []
    for ts, begin, detail in sources:
        if begin:
            stack.append([norm(detail), ts, 0])
        elif stack:
            h, start, child = stack.pop()
            dur = ts - start
            headers[h] += dur - child
            headers["incl:" + h] += dur
            counts["Source:" + h] += 1
            if stack:
                stack[-1][2] += dur
    return path, totals, headers, inst, inst_tpl, parse_cls, opt_fn, passes, counts


def cmd_trace(args):
    files = []
    for root, _, names in os.walk(args.build):
        files += [os.path.join(root, n) for n in names if n.endswith(".json") and ".cpp." in n]
    agg = [collections.Counter() for _ in range(8)]
    per_tu = []
    with multiprocessing.Pool(args.jobs) as pool:
        for path, *parts in pool.imap_unordered(parse_trace, files, chunksize=8):
            for a, p in zip(agg, parts):
                a.update(p)
            per_tu.append((parts[0].get("Total ExecuteCompiler", 0), parts[0].get("Total Frontend", 0),
                           parts[0].get("Total Backend", 0), os.path.basename(path)))
    totals, headers, inst, inst_tpl, parse_cls, opt_fn, passes, counts = agg
    s = lambda us: "%.1f" % (us / 1e6)
    whole = totals.get("Total ExecuteCompiler", 0)
    print("## Zap's own build: host -ftime-trace (%d TUs, granularity 100 us)\n" % len(files))
    print(table(["Phase (sum over TUs)", "s", "Share of ExecuteCompiler"],
                [(k[6:], s(totals[k]), pct(totals[k], whole)) for k in TOTALS if k in totals]))
    own = sum(v for k, v in headers.items() if not k.startswith("incl:"))
    cats = collections.Counter()
    for k, v in headers.items():
        if not k.startswith("incl:"):
            cats[classify(k, args.source, args.build)] += v
    print("\nHeader parsing (Source events, own time without nested headers): %s s, %s of ExecuteCompiler.\n" %
          (s(own), pct(own, whole)))
    print(table(["Header origin", "Own parse s", "Share of header time"],
                [(c, s(v), pct(v, own)) for c, v in cats.most_common()]))
    print("\n### Headers by own parse time (summed over TUs)\n")
    rows = []
    for h, us in sorted(((k, v) for k, v in headers.items() if not k.startswith("incl:")), key=lambda kv: -kv[1])[:40]:
        name = rel(h, args.source) or (rel(h, args.build) and "build/" + rel(h, args.build)) or h
        rows.append((name, counts["Source:" + h], s(us), s(headers["incl:" + h]), pct(us, whole)))
    print(table(["Header", "Inclusions", "Own s", "Inclusive s", "Share"], rows))
    print("\n### Template instantiations by template (inclusive)\n")
    print(table(["Template", "Instantiations", "s", "Share"],
                [(t[:160].replace("|", "\\|"), counts["tpl:" + t], s(us), pct(us, whole)) for t, us in
                 inst_tpl.most_common(40)]))
    spaces = collections.Counter()
    for t, us in inst_tpl.items():
        spaces[t.split("::")[0] if "::" in t else "(global)"] += us
    print("\nBy namespace (inclusive times; nested instantiations count in each level, so the sum exceeds the "
          "InstantiateClass + InstantiateFunction totals):\n")
    print(table(["Namespace", "s", "Share of ExecuteCompiler"],
                [(n, s(us), pct(us, whole)) for n, us in spaces.most_common(8)]))
    print("\n### Costliest single instantiations (summed over TUs)\n")
    print(table(["Instantiation", "s"], [(t[:200].replace("|", "\\|"), s(us)) for t, us in inst.most_common(25)]))
    print("\n### Classes by parse time\n")
    print(table(["Class", "s"], [(t[:160].replace("|", "\\|"), s(us)) for t, us in parse_cls.most_common(20)]))
    print("\n### Back end: functions by optimization + codegen time\n")
    print(table(["Function", "s"], [(t[:160].replace("|", "\\|"), s(us)) for t, us in opt_fn.most_common(20)]))
    print("\n### Back end: passes (new PM by name, inclusive of nested analyses; legacy codegen RunPass)\n")
    print(table(["Pass", "s", "Share"], [(t, s(us), pct(us, whole)) for t, us in passes.most_common(25)]))
    per_tu.sort(reverse=True)
    print("\n### Slowest TUs (trace): frontend / backend\n")
    print(table(["TU", "Total s", "Frontend s", "Backend s"],
                [(n[:-5], s(a), s(b), s(c)) for a, b, c, n in per_tu[:30]]))


# ---- Header fan-out ----

MARKER = re.compile(r'^#(?:line)?\s*\d+\s+"((?:[^"\\]|\\.)*)"')


def classify(path, source, build):
    p = norm(path)
    low = p.lower()
    if "/microsoft visual studio/" in low or "/windows kits/" in low:
        return "<...> MSVC STL / CRT / SDK"
    if "/lib/clang/" in low and "/include/" in low:
        return "<...> clang resource headers"
    b = rel(p, build)
    if b is not None:
        return "TableGen / generated (build tree)"
    r = rel(p, source)
    if r is None:
        return "other"
    if r.startswith("llvm/include/llvm/ADT/"):
        return "llvm/ADT"
    if r.startswith("llvm/include/llvm/Support/"):
        return "llvm/Support"
    if r.endswith(".def") or r.endswith(".inc"):
        return "static .def/.inc"
    parts = r.split("/")
    if parts[1] == "include":
        return "/".join(parts[:4]) if len(parts) > 4 else "/".join(parts[:3])
    return "source-local headers"


def preprocess(job):
    entry, source, build = job
    args = shlex.split(entry["command"], posix=False)
    out = []
    skip = False
    for a in args:
        if skip:
            skip = False
            continue
        la = a.lower()
        if la in ("/c", "-c", "/z7", "/zi") or la.startswith("/fo") or la.startswith("/fd") or \
                "time-trace" in la or la.startswith("/showincludes"):
            continue
        out.append(a.strip('"'))
    fd, tmp = tempfile.mkstemp(suffix=".i", dir=os.environ.get("ZAP_PROFILE_TMP"))
    os.close(fd)
    at = out.index("--") if "--" in out else len(out)  # CMake ends the options with "--" before the source
    out[at:at] = ["/P", "/Fi" + tmp]
    lines = collections.Counter()
    try:
        r = subprocess.run(out, cwd=entry["directory"], capture_output=True)
        if r.returncode:
            return entry["file"], None
        current = entry["file"]
        with open(tmp, encoding="utf-8", errors="replace") as f:
            for line in f:
                if line.startswith("#"):
                    m = MARKER.match(line)
                    if m:
                        current = m.group(1).replace("\\\\", "\\")
                    continue
                if line.strip():
                    lines[current] += 1
    finally:
        os.remove(tmp)
    return entry["file"], lines


def cmd_fanout(args):
    sys.path.insert(0, os.path.dirname(HERE))
    import build as recipe  # utils/zap/build.py: the compile commands need the MSVC environment (INCLUDE)
    os.environ.update(recipe.msvc_environment())
    steps = read_ninja_log(args.build)
    cc = compile_commands(args.build)
    entries = [cc[o] for o in steps if o in cc]
    per_header = collections.defaultdict(lambda: [0, 0])  # TUs, lines
    per_cat = collections.Counter()
    per_tu = []
    failed = 0
    with multiprocessing.Pool(args.jobs) as pool:
        for src, lines in pool.imap_unordered(preprocess, [(e, args.source, args.build) for e in entries],
                                              chunksize=4):
            if lines is None:
                failed += 1
                continue
            total = sum(lines.values())
            own = sum(n for f, n in lines.items() if norm(f).lower() == norm(src).lower())
            per_tu.append((total, own, rel(src, args.source) or src))
            for f, n in lines.items():
                if norm(f).lower() == norm(src).lower():
                    per_cat["the TU's own .cpp"] += n
                    continue
                h = per_header[norm(f)]
                h[0] += 1
                h[1] += n
                per_cat[classify(f, args.source, args.build)] += n
    grand = sum(t for t, _, _ in per_tu)
    own = sum(o for _, o, _ in per_tu)
    per_tu.sort(reverse=True)
    n = len(per_tu)
    print("## Zap's own build: header fan-out (clang-cl /P, non-blank preprocessed lines)\n")
    print("%d TUs (%d failed to preprocess): %.1f M preprocessed lines, %.1f M of them in the TUs' own .cpp "
          "files (%s); median TU %d lines, p90 %d, max %d.\n" % (
              n, failed, grand / 1e6, own / 1e6, pct(own, grand), sorted(t for t, _, _ in per_tu)[n // 2],
              sorted(t for t, _, _ in per_tu)[int(n * 0.9)], per_tu[0][0]))
    print(table(["Origin of preprocessed lines", "M lines", "Share"],
                [(c, "%.2f" % (v / 1e6), pct(v, grand)) for c, v in per_cat.most_common(30)]))
    print("\n### Headers by inclusions x size (lines contributed over all TUs)\n")
    rows = []
    for h, (tus, lines) in sorted(per_header.items(), key=lambda kv: -kv[1][1])[:50]:
        name = rel(h, args.source) or (rel(h, args.build) and "build/" + rel(h, args.build)) or h
        rows.append((name, tus, lines // max(1, tus), "%.2f" % (lines / 1e6), pct(lines, grand)))
    print(table(["Header", "TUs", "Lines each", "M lines total", "Share"], rows))
    print("\n### Largest preprocessed TUs\n")
    print(table(["TU", "Lines", "Own lines"], [(s, t, o) for t, o, s in per_tu[:25]]))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", choices=("steps", "trace", "fanout"))
    parser.add_argument("build")
    parser.add_argument("--source", default=SOURCE)
    parser.add_argument("--monitor")
    parser.add_argument("--jobs", type=int, default=max(1, os.cpu_count() - 2))
    args = parser.parse_args()
    args.build = os.path.abspath(args.build)
    {"steps": cmd_steps, "trace": cmd_trace, "fanout": cmd_fanout}[args.command](args)


if __name__ == "__main__":
    main()
