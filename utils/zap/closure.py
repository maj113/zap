#!/usr/bin/env python3
"""Zap closure check: dangling references left behind by deletions.

Reports, grouped by the slice that owns the referencing file:
  include   #include of a file that no longer exists (or of a generated file
            whose generator is gone)
  td        TableGen `include` of a missing .td file
  cmake     CMake reference to a deleted path, module, library, target or
            LLVM component
  registry  a target, pass, pass initializer or lld driver that a .def file,
            registry or CMake target list still names but the tree no longer
            defines

"Deleted" is judged against a base commit (default: the fork's first commit,
the repository's root), so system headers and other external names never count: a
reference is dangling only when the base tree could resolve it and the
working tree cannot. Base-derived facts are cached in the git common dir.

The tree is the git index adjusted by `git status` (so uncommitted deletions
and additions count). Test, unittest and benchmark directories are skipped
unless --all is given.

Usage: closure.py [--root DIR] [--rev REV] [--base REV] [--owner NAME] [--all]
  --rev checks a commit (read from git) instead of the working tree.
Exit status: 0 clean, 1 dangling references found.
"""

import argparse
import bisect
import json
import os
import posixpath
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

# Slice ownership: first matching rule wins.
OWNERS = [
    (r"llvm/(lib|include/llvm)/MC/.*(Wasm|XCOFF|GOFF|DXContainer|SPIRV)", "ZapTargets"),
    (r"llvm/(lib|include/llvm)/(Target|TargetParser|Object|ObjectYAML)/", "ZapTargets"),
    (r"llvm/include/llvm/BinaryFormat/(?!Dwarf|MsgPack|Magic)", "ZapTargets"),
    (r"llvm/lib/BinaryFormat/(?!Dwarf|MsgPack|Magic|CMakeLists)", "ZapTargets"),
    (r"clang/lib/(Basic/Targets|Driver/ToolChains|CodeGen/Targets)/", "ZapTargets"),
    (r"llvm/(lib|include/llvm)/DTLTO/", "ZapMiddle"),
    (r"llvm/include/llvm/(InitializePasses|LinkAllPasses|LinkAllIR|Pass\w*)\.h$", "ZapMiddle"),
    (r"clang/lib/(Basic/Targets|Driver/ToolChains|CodeGen/Targets)\.", "ZapTargets"),
    (r"llvm/(lib|include/llvm)/(IR|AsmParser|IRReader|IRPrinter|Bitcode|Bitstream|Analysis"
     r"|Transforms|Passes|LTO|Linker|ProfileData|SandboxIR|CGData)/", "ZapMiddle"),
    (r"llvm/(lib|include/llvm)/(CodeGen|CodeGenTypes|MC|MCA|DebugInfo|DWARFCFIChecker)/",
     "ZapCodegen"),
    (r"clang/", "ZapClang"),
    (r"(lld|compiler-rt)/", "ZapLld"),
    (r"", "ZapCore"),
]
OWNER_RES = [(re.compile(p), o) for p, o in OWNERS]
SLICES = ["ZapCore", "ZapTargets", "ZapMiddle", "ZapCodegen", "ZapClang", "ZapLld"]

SKIP_DIR = re.compile(r"(^|/)(test|tests|unittests|benchmarks|fuzzing)/")
SRC_EXT = (".h", ".hpp", ".hh", ".c", ".cc", ".cpp", ".cxx", ".inc", ".def", ".S", ".ipp")
CMAKE_FILE = re.compile(r"(^|/)CMakeLists\.txt$|\.cmake$")
INCLUDE_ROOTS = [
    "llvm/include", "clang/include", "lld/include", "compiler-rt/include",
    "compiler-rt/lib", "libc", "third-party/siphash/include",
]
# <...> includes of compiler-rt's public headers (sanitizer/, profile/) come from
# the compiler's resource directory, not from this tree.
ANGLE_ROOTS = [r for r in INCLUDE_ROOTS if r != "compiler-rt/include"]
TD_ROOTS = ["llvm/include", "clang/include", "llvm/lib/Target"]
CMAKE_VARS = {
    "LLVM_MAIN_SRC_DIR": "llvm", "LLVM_SOURCE_DIR": "llvm", "CMAKE_SOURCE_DIR": "llvm",
    "LLVM_MAIN_INCLUDE_DIR": "llvm/include", "LLVM_CMAKE_DIR": "llvm/cmake/modules",
    "LLVM_THIRD_PARTY_DIR": "third-party", "CLANG_SOURCE_DIR": "clang",
    "LLD_SOURCE_DIR": "lld", "COMPILER_RT_SOURCE_DIR": "compiler-rt",
}
# Commands that some deleted project polyfilled but that CMake itself provides.
CMAKE_BUILTIN_COMMANDS = {"check_compiler_flag", "check_linker_flag", "check_source_compiles"}
SPECIAL_COMPONENTS = {
    "all", "all-targets", "native", "nativecodegen", "engine", "backend",
    "alltargetsasmparsers", "alltargetscodegens", "alltargetsdescs",
    "alltargetsdisassemblers", "alltargetsinfos", "alltargetsmcas",
    "alltargetstargetmcas",
}
# Commands whose first argument defines a build target.
TARGET_DEFINERS = {
    "add_llvm_library", "llvm_add_library", "add_clang_library", "add_lld_library",
    "add_library", "add_executable", "add_llvm_executable", "add_llvm_tool",
    "add_clang_tool", "add_clang_executable", "add_lld_executable", "add_lld_tool", "add_llvm_utility",
    "add_custom_target", "add_public_tablegen_target", "add_tablegen",
    "add_llvm_pass_plugin", "add_llvm_example", "add_llvm_example_library",
    "add_llvm_fuzzer", "add_unittest", "add_benchmark",
}
LINK_COMMANDS = {"target_link_libraries", "clang_target_link_libraries", "add_dependencies"}
SECTION_KEYWORDS = {
    "SHARED", "STATIC", "OBJECT", "MODULE", "PRIVATE", "PUBLIC", "INTERFACE", "DEPENDS",
    "SOURCE", "TARGET", "OUTPUT", "COMMAND", "COMMENT", "ITEMS", "IN", "LISTS",
}
KEYWORD = re.compile(r"^[A-Z][A-Z0-9]*_[A-Z0-9_]+$")

# Patterns start with a literal so the regex engine can skip ahead quickly; the
# include pattern's line-start condition is checked by the caller.
INCLUDE_RE = re.compile(rb'#[ \t]*include[ \t]*([<"])([^>"\n]+)[>"]')
TD_INCLUDE_RE = re.compile(rb'^[ \t]*include[ \t]+"([^"\n]+)"', re.M)
CLASS_RES = [re.compile(kw + rb"\s+(?:LLVM_\w+(?:\([^)]*\))?\s+|alignas\([^)]*\)\s+)*(\w+)\b(?!\s*;)")
             for kw in (rb"class", rb"struct")]
ALIAS_RES = [re.compile(rb"using\s+(\w+)\s*="), re.compile(rb"typedef\b[^;{]*?\b(\w+)\s*;")]
INIT_DEF_RE = re.compile(
    rb"INITIALIZE_(?:PASS|PASS_BEGIN|PASS_WITH_OPTIONS|PASS_WITH_OPTIONS_BEGIN|AG_PASS"
    rb"|AG_PASS_BEGIN)\s*\(\s*(\w+)\s*,"
)
INIT_FN_DEF_RE = re.compile(rb"void\s+(?:llvm::)?(initialize\w+)\s*\(\s*PassRegistry\s*&\s*\w*\s*\)\s*\{")
INIT_DECL_RE = re.compile(rb"void\s+(initialize\w+)\s*\(\s*PassRegistry\s*&\s*\w*\s*\)\s*;")
INIT_CALL_RE = re.compile(rb"(initialize\w+)\s*\(\s*\*?\s*(?:PassRegistry::getPassRegistry\(\)|\w+)\s*\)\s*;")
INIT_DEP_RE = re.compile(rb"INITIALIZE_(?:PASS|AG)_DEPENDENCY\s*\(\s*(\w+)\s*\)")
TARGET_INIT_RE = re.compile(
    rb"(LLVMInitialize\w+?(?:TargetInfo|TargetMCA|TargetMC|Target|AsmParser|AsmPrinter"
    rb"|Disassembler))\b(\s*\(\s*(?:void)?\s*\)\s*\{)?"
)
PASS_ENTRY_RE = re.compile(
    rb"^[ \t]*(\w*(?:PASS|ANALYSIS)\w*)\s*\(\s*\"[^\"]*\"\s*,\s*(\"[^\"]*\"|[\w:]+)", re.M
)
LLD_DRIVER_RE = re.compile(rb"^\s*LLD_HAS_DRIVER\((\w+)\)", re.M)
LLD_DRIVER_DIRS = {"coff": "lld/COFF", "elf": "lld/ELF", "mingw": "lld/MinGW",
                   "macho": "lld/MachO", "wasm": "lld/wasm"}
CMAKE_TOKEN_RE = re.compile(
    r'"(?:\\.|[^"\\])*"|\[(=*)\[.*?\]\1\]|#\[(=*)\[.*?\]\2\]|#[^\n]*|[()]|(?:\\.|[^\s()"#\\])+', re.S)
GENERATED_NAME_RE = re.compile(r"[\w${}.+-]*[\w}]\.(?:inc|h|def)$")


def owner_of(path):
    for rx, o in OWNER_RES:
        if rx.match(path):
            return o
    return "ZapCore"


def git(root, *args):
    r = subprocess.run(["git", "-C", root, *args], capture_output=True)
    if r.returncode:
        sys.exit("git %s failed: %s" % (" ".join(args), r.stderr.decode(errors="replace")))
    return r.stdout


def tree_files(root):
    files = set(git(root, "ls-files", "-z").decode().split("\0"))
    files.discard("")
    st = git(root, "status", "--porcelain", "-z", "--no-renames", "-uall").decode().split("\0")
    for e in st:
        if len(e) < 4:
            continue
        x, y, p = e[0], e[1], e[3:]
        if "D" in (x, y):
            files.discard(p)
        elif x in "?A" or y == "A":
            files.add(p)
    return files


def dirs_of(files):
    ds = set()
    for f in files:
        i = f.rfind("/")
        while i > 0:
            d = f[:i]
            if d in ds:
                break
            ds.add(d)
            i = d.rfind("/")
    return ds


def line_of(starts, off):
    return bisect.bisect_right(starts, off)


def line_starts(data, nl):
    out, i = [], data.find(nl)
    while i >= 0:
        out.append(i)
        i = data.find(nl, i + 1)
    return out


# ---------------------------------------------------------------- CMake parse
def cmake_commands(text):
    """Yields (command, [(arg, offset)], offset) for each command invocation."""
    toks = []
    for m in CMAKE_TOKEN_RE.finditer(text):
        t = m.group(0)
        if t[0] == "#":
            continue
        if t[0] == "[":
            t = '"' + t + '"'
        toks.append((t, m.start()))
    i, n = 0, len(toks)
    while i < n:
        t, off = toks[i]
        if i + 1 < n and toks[i + 1][0] == "(" and re.match(r"^[A-Za-z_]\w*$", t):
            depth, j, args = 1, i + 2, []
            while j < n and depth:
                a, aoff = toks[j]
                if a == "(":
                    depth += 1
                elif a == ")":
                    depth -= 1
                else:
                    if a[0] == '"':
                        a = a[1:-1]
                    args.append((a, aoff))
                j += 1
            yield t.lower(), args, off
            i = j
        else:
            i += 1


def sections(args, keys):
    """Collects the arguments that follow any of `keys` until the next keyword."""
    cur, out = None, []
    for a, off in args:
        if a in keys:
            cur = True
            continue
        if a in SECTION_KEYWORDS or KEYWORD.match(a):
            cur = None
            continue
        if cur:
            out.append((a, off))
    return out


def cmake_facts(path, text):
    """Definitions and references declared by one CMake file."""
    targets, components, generated, patterns, commands = set(), set(), set(), set(), set()
    refs = []  # (kind, name, offset)
    for cmd, args, off in cmake_commands(text):
        names = [a for a, _ in args]
        if cmd in TARGET_DEFINERS and names:
            targets.add(names[0])
        elif cmd == "add_llvm_component_library" and names:
            targets.add(names[0])
            components.add(names[0][4:] if names[0].startswith("LLVM") else names[0])
            components.update(a for a, _ in sections(args, {"COMPONENT_NAME"}))
        elif cmd == "add_llvm_target" and names:
            targets.add("LLVM" + names[0])
            components.add(names[0])
        elif cmd == "add_llvm_component_group" and names:
            components.add(names[0])
        elif cmd == "clang_tablegen":
            for a, _ in sections(args, {"TARGET"}):
                targets.add(a)
        elif cmd == "clang_diag_gen" and names:
            targets.add("ClangDiagnostic" + names[0])
        if cmd == "set" and names and names[0] == "LLVM_LINK_COMPONENTS":
            refs += [("component", a, o) for a, o in args[1:]]
        refs += [("component", a, o) for a, o in sections(args, {"LINK_COMPONENTS"})]
        refs += [("target", a, o) for a, o in sections(args, {"LINK_LIBS", "DEPENDS", "CLANG_LIBS"})]
        if cmd in LINK_COMMANDS:
            refs += [("target", a, o) for a, o in args[1:]
                     if a not in SECTION_KEYWORDS and not KEYWORD.match(a)]
        if cmd == "include" and names:
            refs.append(("module", names[0], off))
        if cmd in ("function", "macro") and names:
            commands.add(names[0].lower())
        else:
            refs.append(("command", cmd, off))
        for a, o in args:
            if GENERATED_NAME_RE.match(a.rsplit("/", 1)[-1]):
                b = a.rsplit("/", 1)[-1]
                if "$" in b:
                    patterns.add(re.sub(r"\\\$\\\{[^}]*\\\}", r"\\w+", re.escape(b)))
                else:
                    generated.add(b)
            refs.append(("path", a, o))
    return targets, components, generated, patterns, refs, commands


def collect_cmake(items):
    """items: iterable of (path, text). Returns aggregated facts."""
    facts = {"targets": set(), "components": set(), "generated": set(), "patterns": set(),
             "modules": set(), "commands": set()}
    per_file = {}
    for path, text in items:
        t, c, g, p, refs, cmds = cmake_facts(path, text)
        facts["commands"] |= cmds
        facts["targets"] |= t
        facts["components"] |= {x.lower() for x in c}
        facts["generated"] |= g
        facts["patterns"] |= p
        per_file[path] = refs
    return facts, per_file


def base_facts(root, base):
    sha = git(root, "rev-parse", base).decode().strip()
    cache_dir = git(root, "rev-parse", "--git-common-dir").decode().strip()
    if not os.path.isabs(cache_dir):
        cache_dir = os.path.join(root, cache_dir)
    # The cache depends on this script's CMake model: key it by the script's mtime too.
    stamp = int(os.path.getmtime(os.path.abspath(__file__)))
    cache = os.path.join(cache_dir, "zap-closure-%s-%d.json" % (sha[:16], stamp))
    files = [f for f in git(root, "ls-tree", "-r", "-z", "--name-only", sha).decode().split("\0") if f]
    if os.path.exists(cache):
        with open(cache, encoding="utf-8") as fh:
            d = json.load(fh)
        facts = {k: set(v) for k, v in d.items()}
    else:
        cm = [f for f in files if CMAKE_FILE.search(f)]
        texts = [(f, d.decode("utf-8", "replace")) for f, d in read_blobs(root, sha, cm).items()]
        facts, _ = collect_cmake(texts)
        with open(cache, "w", encoding="utf-8") as fh:
            json.dump({k: sorted(v) for k, v in facts.items()}, fh)
    facts["modules"] = {posixpath.basename(f)[:-6] for f in files if f.endswith(".cmake")}
    facts["generated"] |= generated_from_templates(files)
    return set(files), facts


def generated_from_templates(files):
    out = set()
    for f in files:
        b = posixpath.basename(f)
        for suf in (".cmake", ".in"):
            if b.endswith(suf) and GENERATED_NAME_RE.match(b[: -len(suf)]):
                out.add(b[: -len(suf)])
        if f.startswith(RULES_CONFIG) and GENERATED_NAME_RE.match(b):
            out.add(b)
    return out


RULES = "utils/zap/build/rules/"
RULES_CONFIG = "utils/zap/build/config/"


def generated_from_rules(texts):
    """The files the build rules write into the tree (${generated}/...): generate and configure outputs."""
    out = set()
    for text in texts:
        for word in re.findall(r"\$\{generated\}/\S+", text):
            b = word.rsplit("/", 1)[-1]
            if GENERATED_NAME_RE.match(b):
                out.add(b)
    return out


# ---------------------------------------------------------------- checks
class Report:
    def __init__(self):
        self.items = {}

    def add(self, path, line, kind, msg):
        self.items.setdefault(owner_of(path), []).append((path, line, kind, msg))


def join(d, name):
    p = d + "/" + name if d else name
    if "./" in p or p.startswith("."):
        p = posixpath.normpath(p)
    return p


def resolve(name, base_dir, roots, fileset):
    for r in roots:
        if join(r, name) in fileset:
            return True
    project = base_dir.split("/", 1)[0]
    d = base_dir
    while True:
        if join(d, name) in fileset:
            return True
        if d == project or not d:
            return False
        d = posixpath.dirname(d)


def generated_matcher(facts):
    # A pattern that is only a variable plus extension (e.g. "${name}.h") matches
    # any header name and says nothing about which file was generated.
    pats = [p for p in facts["patterns"] if re.sub(r"\\w\+|\\\.|inc|h|def", "", p)]
    rx = re.compile("|".join("(?:%s)" % p for p in sorted(pats))) if pats else None
    names = facts["generated"]
    return lambda b: b in names or bool(rx and rx.fullmatch(b))


def read_blobs(root, rev, paths):
    """Contents of `paths` at `rev`, read through one `git cat-file --batch`."""
    req = "".join("%s:%s\n" % (rev, p) for p in paths).encode()
    out = subprocess.run(["git", "-C", root, "cat-file", "--batch"], input=req,
                         capture_output=True).stdout
    blobs, pos = {}, 0
    for p in paths:
        nl = out.index(b"\n", pos)
        size = int(out[pos:nl].split()[2])
        blobs[p] = out[nl + 1:nl + 1 + size]
        pos = nl + 1 + size + 1
    return blobs


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--root", default=os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")))
    ap.add_argument("--base", help="the base commit (default: the repository's root commit)")
    ap.add_argument("--owner", help="only report this slice")
    ap.add_argument("--all", action="store_true", help="also scan test/unittest/benchmark dirs")
    ap.add_argument("--rev", help="check this commit instead of the working tree")
    opt = ap.parse_args()
    root = opt.root
    base = opt.base or git(root, "rev-list", "--max-parents=0", "HEAD").decode().split()[0]

    if opt.rev:
        files = {f for f in git(root, "ls-tree", "-r", "-z", "--name-only", opt.rev).decode().split("\0") if f}
    else:
        files = tree_files(root)
    base_files, bfacts = base_facts(root, base)
    dirs = dirs_of(files)
    base_dirs = dirs_of(base_files)
    present = files | dirs
    base_present = base_files | base_dirs
    scan = sorted(f for f in files if opt.all or not SKIP_DIR.search(f))
    wanted = [f for f in scan if f.endswith(SRC_EXT + (".td",)) or CMAKE_FILE.search(f)]

    def load(p):
        try:
            with open(os.path.join(root, p), "rb") as fh:
                return p, fh.read()
        except OSError:
            return p, b""

    if opt.rev:
        contents = read_blobs(root, opt.rev, wanted)
    else:
        with ThreadPoolExecutor(16) as ex:
            contents = dict(ex.map(load, wanted))

    rep = Report()

    # CMake facts for the current tree.
    cm_items = [(f, contents[f].decode("utf-8", "replace")) for f in scan if CMAKE_FILE.search(f)]
    cfacts, per_file = collect_cmake(cm_items)
    cfacts["generated"] |= generated_from_templates(files)
    rules = [f for f in files if f.startswith(RULES) and f.endswith(".txt")]
    rule_texts = read_blobs(root, opt.rev, rules) if opt.rev else {f: open(os.path.join(root, f), "rb").read()
                                                                   for f in rules}
    cfacts["generated"] |= generated_from_rules(t.decode("utf-8", "replace") for t in rule_texts.values())
    cur_modules = {posixpath.basename(f)[:-6] for f in files if f.endswith(".cmake")}
    texts = dict(cm_items)

    # 1. includes in sources, 4. td includes
    base_gen, cur_gen = generated_matcher(bfacts), generated_matcher(cfacts)
    verdicts = {}

    def include_verdict(name, d, angle):
        key = (name, d, angle)
        roots = ANGLE_ROOTS if angle else INCLUDE_ROOTS
        v = verdicts.get(key, 0)
        if v != 0:
            return v
        if resolve(name, d, roots, files):
            v = None
        elif resolve(name, d, roots, base_files):
            v = "deleted"
        elif angle:
            v = None  # system headers are never generated by this tree
        elif name.endswith((".inc", ".def")) or name.startswith(("llvm/", "clang/", "lld/")):
            b = name.rsplit("/", 1)[-1]
            v = "generator removed" if base_gen(b) and not cur_gen(b) else None
        else:
            v = None  # an SDK header (e.g. cuda_runtime.h) found outside the tree
        verdicts[key] = v
        return v

    for f, data in contents.items():
        if f.endswith(".td"):
            d = posixpath.dirname(f)
            starts = None
            for m in TD_INCLUDE_RE.finditer(data):
                name = m.group(1).decode()
                if resolve(name, d, TD_ROOTS, files):
                    continue
                starts = starts or line_starts(data, b"\n")
                why = "deleted" if resolve(name, d, TD_ROOTS, base_files) else "not found"
                rep.add(f, line_of(starts, m.start()) + 1, "td", 'include "%s" (%s)' % (name, why))
            continue
        if not f.endswith(SRC_EXT):
            continue
        d = posixpath.dirname(f)
        starts = None
        for m in INCLUDE_RE.finditer(data):
            s = m.start()
            ls = data.rfind(b"\n", 0, s) + 1
            if ls != s and data[ls:s].strip(b" \t"):
                continue
            why = include_verdict(m.group(2).decode("utf-8", "replace").strip(), d, m.group(1) == b"<")
            if not why:
                continue
            starts = starts or line_starts(data, b"\n")
            q = m.group(1).decode()
            rep.add(f, line_of(starts, s) + 1, "include",
                    "%s%s%s (%s)" % (q, m.group(2).decode().strip(), '"' if q == '"' else ">", why))

    # 2. CMake references
    valid_components = (cfacts["components"] | SPECIAL_COMPONENTS
                        | {t[4:].lower() for t in cfacts["targets"] if t.startswith("LLVM")})
    for f, refs in per_file.items():
        text = texts[f]
        starts = None
        d = posixpath.dirname(f)
        seen = set()
        for kind, name, off in refs:
            msg = None
            if kind == "component":
                if "$" in name or not name or name.lower() in valid_components:
                    continue
                msg = "LLVM component %s is not defined" % name
            elif kind == "command":
                if (name in cfacts["commands"] or name not in bfacts["commands"]
                        or name in CMAKE_BUILTIN_COMMANDS):
                    continue
                msg = "CMake command %s() is no longer defined" % name
            elif kind == "target":
                if "$" in name or name in cfacts["targets"] or name not in bfacts["targets"]:
                    continue
                msg = "target/library %s was removed" % name
            elif kind == "module":
                if name in cur_modules or name not in bfacts["modules"]:
                    continue
                msg = "include(%s): module was removed" % name
            elif kind == "path":
                p = name
                if "=" in p:
                    continue
                if "$" in p:
                    p = re.sub(r"\$\{(CMAKE_CURRENT_SOURCE_DIR|CMAKE_CURRENT_LIST_DIR)\}", d, p)
                    p = re.sub(r"\$\{(\w+)\}", lambda m: CMAKE_VARS.get(m.group(1), "$"), p)
                    if "$" in p:
                        continue
                    p = posixpath.normpath(p)
                elif "<" in p or "*" in p or "=" in p or not p or p.startswith("-"):
                    continue
                else:
                    p = posixpath.normpath(posixpath.join(d, p))
                if p.startswith("..") or p in present or p not in base_present:
                    continue
                msg = "path %s was removed" % name
            key = (kind, name)
            if key in seen:
                continue
            seen.add(key)
            starts = starts if starts is not None else line_starts(text, "\n")
            rep.add(f, line_of(starts, off) + 1, "cmake", msg)

    # 3. registries
    llvm_cm = texts.get("llvm/CMakeLists.txt")
    if llvm_cm:
        starts = line_starts(llvm_cm, "\n")
        for cmd, args, off in cmake_commands(llvm_cm):
            if cmd == "set" and args and args[0][0] in ("LLVM_ALL_TARGETS", "LLVM_ALL_EXPERIMENTAL_TARGETS"):
                for t, o in args[1:]:
                    if t != "CACHE" and "llvm/lib/Target/" + t not in dirs:
                        rep.add("llvm/CMakeLists.txt", line_of(starts, o) + 1, "registry",
                                "%s lists target %s, which has no llvm/lib/Target/%s" % (args[0][0], t, t))
                    if t == "CACHE":
                        break

    classes = set()
    init_defs, init_decls, target_init_defs = set(), set(), set()
    init_uses, target_init_uses, pass_entries, lld_drivers = [], [], [], []
    for f, data in contents.items():
        if not f.endswith(SRC_EXT):
            continue
        if f.startswith(("llvm/", "clang/", "lld/")):
            for rx in CLASS_RES + ALIAS_RES:
                classes.update(m.group(1) for m in rx.finditer(data))
        if b"INITIALIZE_" in data:
            init_defs.update(b"initialize" + m.group(1) + b"Pass" for m in INIT_DEF_RE.finditer(data))
            init_uses += [(f, data, m.start(), b"initialize" + m.group(1) + b"Pass")
                          for m in INIT_DEP_RE.finditer(data)]
        if b"PassRegistry" in data:
            init_defs.update(m.group(1) for m in INIT_FN_DEF_RE.finditer(data))
            init_decls.update(m.group(1) for m in INIT_DECL_RE.finditer(data))
        if b"initialize" in data:
            init_uses += [(f, data, m.start(), m.group(1)) for m in INIT_CALL_RE.finditer(data)]
        if b"LLVMInitialize" in data:
            for m in TARGET_INIT_RE.finditer(data):
                if m.group(2):
                    target_init_defs.add(m.group(1))
                else:
                    target_init_uses.append((f, data, m.start(), m.group(1)))
        if f.endswith("PassRegistry.def"):
            pass_entries += [(f, data, m.start(), m.group(2)) for m in PASS_ENTRY_RE.finditer(data)
                             if not m.group(1).startswith(b"DUMMY")]
        if b"LLD_HAS_DRIVER(" in data:
            lld_drivers += [(f, data, m.start(), m.group(1).decode()) for m in LLD_DRIVER_RE.finditer(data)]

    def at(f, data, off):
        return data.count(b"\n", 0, off) + 1

    for f, data, off, name in init_uses:
        line = data[data.rfind(b"\n", 0, off) + 1:off]
        if name not in init_defs and name.endswith(b"Pass") and not line.lstrip().startswith(b"#"):
            why = "is declared but no pass defines it" if name in init_decls else "is neither declared nor defined"
            rep.add(f, at(f, data, off), "registry", "%s %s" % (name.decode(), why))
    for f, data, off, name in target_init_uses:
        if (name not in target_init_defs and b"Native" not in name
                and b"##" not in data[max(0, off - 3):off]):
            rep.add(f, at(f, data, off), "registry", "%s has no definition" % name.decode())
    for f, data, off, cls in pass_entries:
        c = cls.strip(b'"').split(b"<")[0].split(b"::")[-1]
        if c and c not in classes and c[:1].isupper() and not c.isupper():
            rep.add(f, at(f, data, off), "registry", "pass class %s is not defined" % c.decode())
    for f, data, off, drv in lld_drivers:
        dd = LLD_DRIVER_DIRS.get(drv)
        if dd and dd not in dirs:
            rep.add(f, at(f, data, off), "registry", "LLD_HAS_DRIVER(%s) but %s is gone" % (drv, dd))

    total = 0
    for o in SLICES:
        if opt.owner and o != opt.owner:
            continue
        items = sorted(set(rep.items.get(o, [])))
        if not items:
            continue
        total += len(items)
        print("== %s (%d)" % (o, len(items)))
        for path, line, kind, msg in items:
            print("  %-8s %s:%d: %s" % (kind, path, line, msg))
    print("closure: %d dangling reference(s) over %d scanned files" % (total, len(contents)),
          file=sys.stderr)
    return 1 if total else 0


if __name__ == "__main__":
    sys.exit(main())
