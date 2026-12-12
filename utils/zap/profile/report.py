#!/usr/bin/env python3
"""ZapProfile: ranked hotspots from zapprof.exe sample profiles (folded stacks with cycle weights).

Usage: report.py PROFILE.prof [--image clang.exe,clang++.exe] [--top N] [--per-tu] [--title TEXT]

Prints Markdown: the phase split (each sample goes to the phase of its deepest frame that a PHASES rule
matches), LLVM passes (the deepest new-PM PassModel/AnalysisPassModel::run or legacy runOn* frame), functions by
inclusive and self cycles with their source location, self cycles by source directory, the allocator's share,
and with --per-tu the phase split per process (one process = one TU for clang) joined with the command lines of
PROFILE.prof.tsv.
"""

import argparse
import collections
import os
import re
import statistics

# How a sample gets its phase:
#  1. Inside an LLVM pass (the deepest new-PM PassModel/AnalysisPassModel::run or legacy runOnMachineFunction/
#     runOnFunction/runOnModule frame), the pass's group: PASS_GROUPS on the file of the frame below the pass
#     frame (the pass's own code), else on the pass name.
#  2. Else the first PHASES rule (in this order) that matches any frame of the stack, on its source file (path
#     relative to the source root) or its function name. The order encodes nesting: lexing under parsing is
#     lexing, constant evaluation under Sema is constant evaluation, a PCH read anywhere is the PCH read.
# Allocator and kernel time are cross-cutting and reported separately (they stay in their callers' phase).
PHASES = [
    ("Windows loader: start-up, LoadLibrary, delay loads", None,
     r"^(LdrInitializeThunk|LdrpInitialize\w*|_LdrpInitialize|LdrpLoadDll\w*|LdrLoadDll|LdrResolveDelayLoadedAPI|"
     r"LdrGetProcedureAddressForCaller|LoadLibraryExW|LoadLibraryExA|LoadLibraryW|LoadLibraryA|"
                               r"LdrpMapDll\w*|LdrpSnapModule|LdrpProcessWork)$"),
    ("start-up: static initializers", None, r"^(_initterm|_initterm_e)$|dynamic initializer for|_GLOBAL__sub_I"),
    ("start-up: options, targets, pass registry", r"^llvm/lib/Support/CommandLine\.cpp|^llvm/lib/MC/TargetRegistry",
     r"^llvm::Initialize|^LLVMInitialize|^llvm::cl::ParseCommandLineOptions"),
    ("exit/teardown", None, r"^(exit|common_exit|_cexit|RtlExitUserProcess|LdrShutdownProcess|"
                            r"clang::CompilerInstance::~CompilerInstance|clang::ASTContext::~ASTContext|"
                            r"llvm::Module::~Module|llvm::LLVMContext::~LLVMContext)$"),
    ("PCH write", r"^clang/lib/Serialization/(ASTWriter|GeneratePCH)", None),
    ("PCH read", r"^clang/lib/Serialization/", None),
    ("bitcode write", r"^llvm/lib/Bitcode/Writer/", None),
    ("bitcode read", r"^llvm/lib/Bitcode/Reader/", None),
    ("IR link (IRMover)", r"^llvm/lib/Linker/", None),
    ("front end: preprocess/lex", r"^clang/lib/Lex/", None),
    ("front end: constant evaluation", r"^clang/lib/AST/(ExprConstant\.cpp|ByteCode/)", None),
    ("front end: template instantiation", r"^clang/lib/Sema/(SemaTemplateInstantiate|SemaTemplateDeduction|"
                                          r"SemaConcept)", None),
    ("front end: Sema", r"^clang/lib/Sema/", None),
    ("LLVM pipeline setup/driving", r"^clang/lib/CodeGen/BackendUtil\.cpp|^llvm/lib/Passes/|"
                                    r"^llvm/lib/IR/(PassManager|LegacyPassManager)\.cpp", None),
    ("front end: IRGen", r"^clang/lib/CodeGen/", None),
    ("front end: parse", r"^clang/lib/Parse/", None),
    ("front end: AST (layout, mangling, other)", r"^clang/lib/AST/", None),
    ("codegen: emit (AsmPrinter, MC, object)", r"^llvm/lib/(MC|CodeGen/AsmPrinter)/|^llvm/lib/Target/\w+/MCTargetDesc/|"
                                               r"^llvm/lib/Target/\w+/\w*AsmPrinter", None),
    ("codegen (outside passes)", r"^llvm/lib/(CodeGen|Target)/", None),
    ("lld: LTO glue", r"^lld/\w+/LTO\.cpp|^llvm/lib/LTO/", None),
    ("lld: GC + ICF", r"^lld/\w+/(ICF|MarkLive)\.cpp", None),
    ("lld: PDB / CodeView", r"^lld/COFF/(PDB|DebugTypes)\.cpp|^llvm/lib/DebugInfo/(PDB|MSF|CodeView)/", None),
    ("lld: layout + write", r"^lld/\w+/(Writer|Chunks|OutputSections?|SyntheticSections|Relocations|InputSection|"
                            r"Thunks|Arch/|DLL|CallGraphSort|MapFile)", None),
    ("lld: inputs + symbol resolution", r"^lld/\w+/(InputFiles|SymbolTable|Symbols|ScriptParser)|"
                                        r"^llvm/lib/Object/", None),
    ("lld: driver + other", r"^lld/", None),
    ("driver", r"^clang/lib/Driver/|^clang/tools/driver/|^clang/lib/Frontend/", None),
]
PASS_GROUPS = [
    ("bitcode write", r"^llvm/lib/Bitcode/"),
    ("codegen: ISel (SelectionDAG)", r"^llvm/lib/CodeGen/SelectionDAG/|^llvm/lib/Target/\w+/\w*ISel"),
    ("codegen: emit (AsmPrinter, MC, object)", r"^llvm/lib/(MC|CodeGen/AsmPrinter)/|^llvm/lib/Target/\w+/MCTargetDesc/|"
                                               r"^llvm/lib/Target/\w+/\w*AsmPrinter"),
    ("codegen: register allocation", r"^llvm/lib/CodeGen/(RegAlloc|LiveInterval|LiveRange|SplitKit|InlineSpiller|"
                                     r"VirtRegMap|RegisterCoalescer|LiveDebugVariables|LiveRegMatrix|"
                                     r"CalcSpillWeights|SpillPlacement|InterferenceCache|LiveIntervalUnion|"
                                     r"RegisterClassInfo|LiveVariables|PHIElimination|TwoAddressInstruction)"),
    ("codegen: machine outliner + IPRA", r"^llvm/lib/CodeGen/(MachineOutliner|RegUsageInfo)"),
    ("codegen: other MIR passes", r"^llvm/lib/(CodeGen|Target)/"),
    ("IR: inliner", r"^llvm/lib/(Transforms/IPO/Inliner|Analysis/InlineCost|Transforms/Utils/InlineFunction)"),
    ("IR: vectorizers", r"^llvm/lib/Transforms/Vectorize/"),
    ("IR: InstCombine", r"^llvm/lib/Transforms/InstCombine/"),
    ("IR: analyses", r"^llvm/lib/Analysis/"),
    ("IR: other passes", r"^llvm/lib/(Transforms|IR|LTO)/"),
]
PHASE_RX = [(label, re.compile(f) if f else None, re.compile(n) if n else None) for label, f, n in PHASES]
PASS_GROUP_RX = [(label, re.compile(f)) for label, f in PASS_GROUPS]
# New PM: the pass's own run() is the frame right below PassConcept/PassModel::run (dbghelp often names the
# virtual call's frame after the concept). Legacy PM (codegen): runOnMachineFunction/runOnFunction/runOnModule.
CONCEPT_RX = re.compile(r"^llvm::detail::(Analysis)?Pass(Concept|Model)<")
LEGACY_RX = re.compile(r"^(.*)::runOn(MachineFunction|Function|Module|Loop|SCC)$")
NOT_PASS_RX = re.compile(r"PassManager|^llvm::MachineFunctionPass::|^llvm::(Function|Module)Pass::")
ALLOC_RX = re.compile(r"^(rpmalloc\w*|_rpmalloc\w*|rpfree|rprealloc|rpcalloc|rpaligned_alloc|_rpmalloc_\w+|"
                      r"malloc|free|realloc|calloc|_malloc_base|_free_base|_realloc_base|operator new.*|"
                      r"operator delete.*|RtlAllocateHeap|RtlFreeHeap|RtlReAllocateHeap|"
                      r"(Nt|Zw)(Allocate|Free)VirtualMemory|VirtualAlloc\w*|VirtualFree\w*|"
                      r"_memory_\w+|span_\w+|heap_\w+|free_list_pop|llvm::allocate_buffer|"
                      r"llvm::deallocate_buffer|llvm::safe_malloc|llvm::safe_realloc)$")
KERNEL_RX = re.compile(r"^(Nt|Zw)\w+$")


def template_args(s):
    args, depth, cur = [], 0, []
    for ch in s:
        if ch == "<":
            depth += 1
        elif ch == ">":
            depth -= 1
        if ch == "," and depth == 0:
            args.append("".join(cur).strip())
            cur = []
        else:
            cur.append(ch)
    args.append("".join(cur).strip())
    return args


def short(name):
    """llvm::InstCombinePass -> InstCombinePass; `anonymous namespace'::RAGreedy -> RAGreedy."""
    name = re.sub(r"<.*>", "", name)
    return name.split("::")[-1]


def short_fn(name):
    """A call-chain entry: the function without template arguments or parameter lists."""
    out, depth = [], 0
    for ch in name:
        if ch in "<(":
            depth += 1
        elif ch in ">)":
            depth -= 1
        elif depth == 0:
            out.append(ch)
    return "".join(out)[-90:]


def strip_fn(name):
    # One entry per function, whatever its template arguments: keeps the lists readable.
    return name if len(name) < 200 else name[:200] + "..."


def load(path, images):
    frames = {}  # id -> (module, function, file, line)
    stacks = []
    header = []
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            if line.startswith("F\t"):
                _, i, module, fn, file, ln = line.rstrip("\n").split("\t")
                fn = fn.replace("`anonymous namespace'", "(anonymous namespace)")
                frames[int(i)] = (module, fn, file, int(ln))
            elif line.startswith("S\t"):
                _, cyc, n, image, pid, ids = line.rstrip("\n").split("\t")
                if images and image not in images:
                    continue
                stacks.append((int(cyc), int(n), image, int(pid), [int(x) for x in ids.split(",")] if ids else []))
            elif line.startswith("#"):
                header.append(line.rstrip("\n"))
    return header, frames, stacks


def read_tsv(path):
    rows = {}
    if not os.path.exists(path):
        return rows
    with open(path, encoding="utf-8", errors="replace") as f:
        head = f.readline().rstrip("\n").split("\t")
        for line in f:
            if line.startswith("#"):
                continue
            r = dict(zip(head, line.rstrip("\n").split("\t", len(head) - 1)))
            rows[int(r["pid"])] = r
    return rows


def tu_name(cmdline):
    m = re.findall(r"(\S+\.(?:cpp|cc|c|mm|S))(?=\s|\"|$)", cmdline)
    return os.path.basename(m[-1].strip('"')) if m else cmdline[-60:]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("profile")
    ap.add_argument("--image", default="")
    ap.add_argument("--top", type=int, default=40)
    ap.add_argument("--per-tu", action="store_true")
    ap.add_argument("--title", default="")
    ap.add_argument("--source-root", default="", help="strip this prefix from file names")
    ap.add_argument("--focus", help="instead of the report: callers (and callees) of the functions matching this "
                                    "regex, as call chains with their cycle shares")
    ap.add_argument("--depth", type=int, default=4, help="frames shown around a --focus match")
    args = ap.parse_args()
    images = set(x.lower() for x in args.image.split(",") if x)
    header, frames, stacks = load(args.profile, images)
    root = args.source_root.replace("\\", "/").lower()

    # Per frame id: function, location, lowest matching PHASES index, pass name, allocator/kernel flags.
    fn_of, rank_of, concept_of, legacy_of, loc_of, alloc_of = {}, {}, {}, {}, {}, {}
    nphases = len(PHASE_RX)
    for i, (module, fn, file, ln) in frames.items():
        fn_of[i] = module + "!" + fn if fn == "?" else fn
        f = file.replace("\\", "/")
        if root and f.lower().startswith(root):
            f = f[len(root):].lstrip("/")
        loc_of[i] = (f, ln)
        rank = nphases
        for k, (_, frx, nrx) in enumerate(PHASE_RX):
            if (frx and f and frx.search(f)) or (nrx and nrx.search(fn)):
                rank = k
                break
        rank_of[i] = rank
        m = CONCEPT_RX.match(fn)
        concept_of[i] = ("analysis " if m.group(1) else "") if m else None
        m = LEGACY_RX.match(fn)
        legacy_of[i] = short(m.group(1)) if m and not NOT_PASS_RX.search(fn) else None
        alloc_of[i] = bool(ALLOC_RX.match(fn))

    def pass_group(ids, k):
        for i in ids[k + 1:] + [ids[k]]:
            f = loc_of[i][0]
            if f.startswith("llvm/lib/"):
                for label, rx in PASS_GROUP_RX:
                    if rx.search(f):
                        return label
                return "IR: other passes"
        return "IR: other passes"

    total = sum(s[0] for s in stacks)
    samples = sum(s[1] for s in stacks)
    if args.focus:
        rx = re.compile(args.focus)
        hit = {i for i, f in fn_of.items() if rx.search(f)}
        up, down, matched = collections.Counter(), collections.Counter(), 0
        for cyc, n, image, pid, ids in stacks:
            ks = [k for k, i in enumerate(ids) if i in hit]
            if not ks:
                continue
            matched += cyc
            k = ks[0]  # the outermost match: its callers, then what runs below it
            up[" < ".join(short_fn(fn_of[i]) for i in reversed(ids[max(0, k - args.depth):k + 1]))] += cyc
            down[" > ".join(short_fn(fn_of[i]) for i in ids[k:k + args.depth + 1])] += cyc
        print("%s: %.1f%% of %.2f G cycles\n" % (args.focus, 100.0 * matched / total, total / 1e9))
        print("Callers (match < caller < ...):")
        for chain, c in up.most_common(args.top):
            print("  %5.2f%%  %s" % (100.0 * c / total, chain))
        print("\nCallees (match > callee > ...):")
        for chain, c in down.most_common(args.top):
            print("  %5.2f%%  %s" % (100.0 * c / total, chain))
        return
    phase = collections.Counter()
    passes = collections.Counter()
    incl = collections.Counter()
    self_ = collections.Counter()
    dirs = collections.Counter()
    unmatched = collections.Counter()
    alloc_incl = kernel_self = 0
    fn_loc = collections.defaultdict(collections.Counter)
    per_pid = collections.defaultdict(collections.Counter)
    for cyc, n, image, pid, ids in stacks:
        lab = None
        for k in range(len(ids) - 1, -1, -1):
            i = ids[k]
            name = legacy_of[i]
            if concept_of[i] is not None and k + 1 < len(ids) and fn_of[ids[k + 1]].endswith("::run"):
                name = concept_of[i] + short(fn_of[ids[k + 1]][:-5])
            if name:
                passes[name] += cyc
                lab = pass_group(ids, k)
                break
        if lab is None:
            rank = min((rank_of[i] for i in ids), default=nphases)
            lab = PHASE_RX[rank][0] if rank < nphases else "other (no rule)"
            if rank == nphases and ids:
                unmatched[fn_of[ids[-1]]] += cyc
        phase[lab] += cyc
        per_pid[pid][lab] += cyc
        per_pid[pid]["_total"] += cyc
        seen = set()
        for i in ids:
            fn = fn_of[i]
            if fn not in seen:
                seen.add(fn)
                incl[fn] += cyc
            f, ln = loc_of[i]
            if f and ln:
                fn_loc[fn][(f, ln)] += 1
        if ids:
            leaf = ids[-1]
            self_[fn_of[leaf]] += cyc
            f = loc_of[leaf][0]
            dirs[os.path.dirname(f) if f else frames[leaf][0]] += cyc
            if KERNEL_RX.match(frames[leaf][1]):
                kernel_self += cyc
        if any(alloc_of[i] for i in ids):
            alloc_incl += cyc

    def pct(x):
        return "%.1f%%" % (100.0 * x / total) if total else "-"

    def where(fn):
        locs = fn_loc.get(fn)
        if not locs:
            return ""
        files = collections.Counter()
        for (f, ln), c in locs.items():
            files[f] += c
        f = files.most_common(1)[0][0]
        return "%s:%d" % (f, min(ln for (ff, ln) in locs if ff == f))

    def tbl(headers, rows):
        print("| " + " | ".join(headers) + " |")
        print("|" + "|".join("---" if i == 0 else "---:" for i in range(len(headers))) + "|")
        for r in rows:
            print("| " + " | ".join(str(x).replace("|", "\\|") for x in r) + " |")

    print("## %s\n" % (args.title or os.path.basename(args.profile)))
    for h in header:
        print("`%s`  " % h.lstrip("# "))
    print("\nImages: %s; %d samples, %.2f G cycles.\n" % (", ".join(sorted(images)) or "all", samples, total / 1e9))
    print("### Phases (see PHASES in report.py)\n")
    tbl(["Phase", "Share"], [(k, pct(v)) for k, v in phase.most_common()])
    print("\nCross-cutting (already inside the phases above): allocator inclusive (malloc/free/new/delete/"
          "rpmalloc/heap/VirtualAlloc) %s; kernel calls (self in Nt*/Zw* stubs) %s.\n" % (pct(alloc_incl),
                                                                                          pct(kernel_self)))
    if unmatched:
        print("Samples outside every rule (%s), by leaf function: %s\n" % (
            pct(sum(unmatched.values())), "; ".join("%s %s" % (strip_fn(f)[:80], pct(v))
                                                    for f, v in unmatched.most_common(8))))
    if passes:
        print("### Passes (deepest pass frame; analyses run on demand inside a pass count as the analysis)\n")
        tbl(["Pass", "Share"], [(k, pct(v)) for k, v in passes.most_common(args.top)])
    print("\n### Functions by inclusive cycles\n")
    skip = 0
    rows = []
    for fn, v in incl.most_common():
        if v > 0.97 * total:  # thread roots and main: always on the stack
            skip += 1
            continue
        rows.append((strip_fn(fn), pct(v), pct(self_.get(fn, 0)), where(fn)))
        if len(rows) >= args.top:
            break
    tbl(["Function", "Inclusive", "Self", "Location"], rows)
    print("\n### Functions by self cycles\n")
    tbl(["Function", "Self", "Inclusive", "Location"],
        [(strip_fn(fn), pct(v), pct(incl[fn]), where(fn)) for fn, v in self_.most_common(args.top)])
    print("\n### Self cycles by source directory\n")
    tbl(["Directory", "Self"], [(d or "?", pct(v)) for d, v in dirs.most_common(30)])
    if args.per_tu:
        tsv = read_tsv(args.profile + ".tsv")
        labels = [k for k, _ in phase.most_common(12)]
        shares = collections.defaultdict(list)
        rows = []
        for pid, c in per_pid.items():
            t = c["_total"]
            if not t:
                continue
            for lab in labels:
                shares[lab].append(100.0 * c[lab] / t)
            name = tu_name(tsv[pid]["cmdline"]) if pid in tsv else str(pid)
            rows.append((t, name, c))
        print("\n### Per process (TU): distribution of phase shares over %d processes\n" % len(rows))
        tbl(["Phase", "Median", "p10", "p90", "Of all cycles"],
            [(lab, "%.1f%%" % statistics.median(shares[lab]),
              "%.1f%%" % statistics.quantiles(shares[lab], n=10)[0] if len(shares[lab]) > 1 else "-",
              "%.1f%%" % statistics.quantiles(shares[lab], n=10)[-1] if len(shares[lab]) > 1 else "-",
              pct(phase[lab])) for lab in labels])
        rows.sort(key=lambda r: -r[0])
        top = labels[:7]
        print("\n### Costliest processes (TUs) and their phase split\n")
        tbl(["TU", "G cycles"] + top,
            [(name, "%.2f" % (t / 1e9)) + tuple("%.0f%%" % (100.0 * c[l] / t) for l in top) for t, name, c in
             rows[:30]])


if __name__ == "__main__":
    main()
