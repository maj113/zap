#!/usr/bin/env python3
"""Checks that every option the clang driver forwards still exists where it goes.

Usage: check_forwarded_opts.py --tblgen LLVM_TBLGEN [--source DIR] [--verbose]

Zap deletes options: cc1 flags, lld options and the backend's -mllvm options (BackendOptions.cpp's table, the only
-mllvm parser left). The driver may still pass a deleted option, and the tool then fails with "unknown argument" only
when a user reaches that path. This check compares the two sides statically.
- The consumers' tables: cc1 and cc1as options (clang/include/clang/Options/Options.td, CC1Option and CC1AsOption
  visibility) and lld's per linker (lld/Common/Options.td: DefaultVis is ld.lld, COFFOption lld-link, MachOOption
  ld64.lld), both read with `llvm-tblgen --dump-json`, and the -mllvm names of llvm/lib/Support/BackendOptions.cpp.
- The strings the driver emits: each string literal starting with '-' that clang/lib/Driver puts on a command list
  (push_back, MakeArgString, Twine, a variable later pushed, a StringSwitch value), and each option a job renders as
  the user spelled it (AddLastArg, AddAllArgs, addOptInFlag). The tool a string goes to comes from the function that
  emits it: the jobs are roots (Clang::ConstructJob is cc1, ClangAs's cc1as; the gnutools, visualstudio and darwin
  linkers ld.lld, lld-link or link.exe, and ld64.lld), and a helper gets the tools of every function that calls it,
  by name. A helper of several tools passes when one of them accepts the string.
- The string after "-mllvm", a "-plugin-opt=" value starting with '-', and the strings clang/lib gives
  parseBackendOptions itself must be backend options. darwin::Linker and visualstudio::Linker build ld64's and
  link.exe's spellings, which respellForLD64LLD and respellForLLDLink rewrite for lld: a spelling they rewrite passes,
  and what they write is checked against lld. A string that starts a concatenation ("-fprofile-dir=" + ...) passes
  when an option of the tool starts with it or it starts with a joined option.
Exits 1 listing each string no option of its tool accepts, with its file and line. LLVM_TBLGEN is the build's
(BUILD_DIR/llvm-tblgen.exe from utils/zap/build).
"""

import argparse
import json
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
DRIVER = "clang/lib/Driver"

# Each job's tool. A function whose name is here is a root; others inherit tools from their callers.
ROOTS = {
    "Clang::ConstructJob": {"cc1"},
    "ClangAs::ConstructJob": {"cc1as"},
    "tools::gnutools::Linker::ConstructJob": {"elf"},
    "visualstudio::Linker::ConstructJob": {"msvc"},
    "darwin::Linker::ConstructJob": {"ld64"},
    "darwin::Linker::AddLinkArgs": {"ld64"},
    "respellForLD64LLD": {"macho"},
    "respellForLLDLink": {"coff"},
    # The crash reproducer reruns a failed lld with --reproduce.
    "Driver::generateCompilationDiagnostics": {"elf", "coff", "macho"},
}
# Roots whose calls do not run the root's tool (the crash reproducer rebuilds the compilation).
LEAVES = {"Driver::generateCompilationDiagnostics"}
# Jobs of tools Zap does not ship or check (the system assembler, libtool, lipo, dsymutil, objcopy): their
# strings are not lld's or cc1's.
EXTERNAL = {"darwin::Assembler::ConstructJob", "darwin::StaticLibTool::ConstructJob", "darwin::Lipo::ConstructJob",
            "darwin::Dsymutil::ConstructJob", "darwin::VerifyDebug::ConstructJob", "tools::gcc::Common::ConstructJob",
            "tools::gnutools::StaticLibTool::ConstructJob", "tools::gnutools::Assembler::ConstructJob",
            "tools::ARM64XObjcopy::ConstructJob"}
# Names that never pass tools on: every job defines them, or they are too common to be calls of ours.
NOT_EDGES = {"ConstructJob", "if", "for", "while", "switch", "return", "sizeof", "push_back", "MakeArgString",
             "Twine", "StringRef", "append", "getValue", "str", "data", "c_str", "size", "empty", "insert"}

# Calls whose string arguments go onto a command line. A list method (LIST_CALLS) counts only on a command list: a
# variable the driver declares as an ArgStringList (CmdArgs, CC1Args), not a feature list.
EMIT_CALLS = {"push_back", "MakeArgString", "Twine", "append", "insert", "emplace_back", "AddAllArgsTranslated",
              "Rename", "AddSearchPath"}
LIST_CALLS = {"push_back", "append", "insert", "emplace_back"}
# Calls whose string arguments are compared or looked up, never emitted.
TEST_CALLS = {"starts_with", "ends_with", "consume_front", "consume_back", "contains", "equals", "find", "rfind",
              "Cases", "startswith", "drop_front", "getLastArgValue", "Diag", "count", "matches", "split",
              "StartsWith", "EndsWith"}

# link.exe, the MSVC linker the driver runs without -fuse-ld=lld: its options are -name or -name:value.
LINK_EXE = re.compile(r"[-/]([A-Za-z][\w.]*)(?::.*)?$")
# The strings a tool takes besides its options: the mode flags, "-" (standard input).
EXTRA = {"cc1": {"-cc1", "-"}, "cc1as": {"-cc1as", "-"}}

FLAG_KINDS = {"KIND_FLAG", "KIND_SEPARATE", "KIND_MULTIARG", "KIND_REMAINING_ARGS"}
JOINED_KINDS = {"KIND_JOINED", "KIND_COMMAJOINED", "KIND_JOINED_AND_SEPARATE", "KIND_REMAINING_ARGS_JOINED"}
BOTH_KINDS = {"KIND_JOINED_OR_SEPARATE"}
EQ_KINDS = {"KIND_SEPARATE_OR_EQ"}


class Table:
    """The spellings a tool accepts: (spelling, kind)."""

    def __init__(self):
        self.options = []

    def accepts(self, s, head):
        for sp, kind in self.options:
            if kind in FLAG_KINDS:
                if s == sp or (head and sp.startswith(s)):
                    return True
            elif kind in JOINED_KINDS or kind in BOTH_KINDS:
                if s.startswith(sp) or (head and sp.startswith(s)):
                    return True
            elif kind in EQ_KINDS:
                if s == sp or s.startswith(sp + "=") or (head and (sp + "=").startswith(s)):
                    return True
        return False


def dump_json(tblgen, source, td, includes):
    with tempfile.TemporaryDirectory() as tmp:
        out = os.path.join(tmp, "records.json")
        cmd = [tblgen, "--dump-json", os.path.join(source, td), "-o", out]
        for inc in includes:
            cmd += ["-I", os.path.join(source, inc)]
        subprocess.run(cmd, check=True)
        with open(out, encoding="utf-8") as f:
            return json.load(f)


def option_tables(records, visibilities):
    """{tool: Table} of the Option records whose Visibility names the tool's visibility def."""
    tables = {tool: Table() for tool in visibilities}
    for name in records["!instanceof"]["Option"]:
        r = records[name]
        kind = r["Kind"]["def"]
        if kind in ("KIND_GROUP", "KIND_INPUT", "KIND_UNKNOWN"):
            continue
        vis = {v["def"] for v in r.get("Visibility") or []} or {"DefaultVis"}
        for tool, want in visibilities.items():
            if want in vis:
                for prefix in r["Prefixes"]:
                    tables[tool].options.append((prefix + r["Name"], kind))
    return tables


def backend_names(source):
    with open(os.path.join(source, "llvm/lib/Support/BackendOptions.cpp"), encoding="utf-8") as f:
        return set(re.findall(r'ENTRY\("([^"]+)"', f.read()))


# --- the driver's side ---------------------------------------------------------------------------------------

def strip_comments(text):
    """The text with comments blanked (newlines kept); string and character literals untouched."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if c == "/" and text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif c == "/" and text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", text[i:j]))
            i = j
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == "\\" else 1
            out.append(text[i:j + 1])
            i = j + 1
        else:
            out.append(c)
            i += 1
    return "".join(out)


def skip_literal(text, i):
    q = text[i]
    j = i + 1
    while j < len(text) and text[j] != q:
        j += 2 if text[j] == "\\" else 1
    return j + 1


class Function:
    def __init__(self, name, path, start, body):
        self.name, self.path, self.start = name, path, start
        self.lists = set()
        self.body = body
        self.short = name.split("::")[-1]
        self.tools = set()


HEADER_NAME = re.compile(r"([A-Za-z_~][\w:~]*)\s*\($")


def functions(path, text):
    """The function definitions of a file (namespace and class bodies are scanned into)."""
    found = []
    i, n, header_start = 0, len(text), 0
    while i < n:
        c = text[i]
        if c in "\"'":
            i = skip_literal(text, i)
            continue
        if c in ";}":
            header_start = i + 1
        elif c == "{":
            header = text[header_start:i]
            words = header.split()
            container = words and (words[0] in ("namespace", "class", "struct", "union", "enum") or
                                   header.strip().startswith('extern "C"') or
                                   (len(words) > 1 and words[0] == "template" and
                                    any(w in ("class", "struct") for w in words[1:2])))
            if container or "(" not in header:
                header_start = i + 1
                i += 1
                continue
            # A function: its name precedes the parameter list's '('.
            depth, j = 1, i + 1
            while j < n and depth:
                if text[j] in "\"'":
                    j = skip_literal(text, j)
                    continue
                depth += {"{": 1, "}": -1}.get(text[j], 0)
                j += 1
            paren = header.find("(")
            m = HEADER_NAME.search(header[:paren + 1].rstrip())
            name = m.group(1) if m else "?"
            line = text.count("\n", 0, i) + 1
            found.append(Function(name, path, line, text[i:j]))
            header_start = j
            i = j
            continue
        i += 1
    return found


CALL = re.compile(r"([A-Za-z_]\w*)\s*\(")


def enclosing_calls(stmt, pos, lists):
    """The callee names of the calls whose parentheses enclose stmt[pos], innermost first; a list method on a list
    that is not one of lists (the command lists) is "list:<name>"."""
    names, depth = [], 0
    i = pos - 1
    while i >= 0:
        c = stmt[i]
        if c in "\"'":
            # Walk back over a literal.
            j = i - 1
            while j >= 0 and not (stmt[j] == c and (j == 0 or stmt[j - 1] != "\\")):
                j -= 1
            i = j - 1
            continue
        if c in ")]}":
            depth += 1
        elif c in "([{":
            if depth:
                depth -= 1
            elif c == "(":
                m = re.search(r"(?:(\w+)\s*(?:\.|->)\s*)?([A-Za-z_]\w*)\s*$", stmt[:i])
                if not m:
                    names.append("")
                elif m.group(2) in LIST_CALLS and m.group(1) not in lists:
                    names.append("list:" + m.group(2))
                else:
                    names.append(m.group(2))
            elif c == "{":
                names.append("{")
        i -= 1
    return names


# A link.exe option spelled with a slash (/reproduce:), which no lld takes.
MSVC_SLASH = re.compile(r"/[A-Za-z][\w-]*:")
LITERAL = re.compile(r'"((?:[^"\\\n]|\\.)*)"')


def statements(body):
    """(offset, text) of each statement or condition of a function body."""
    out, start, i, n = [], 0, 0, len(body)
    while i < n:
        c = body[i]
        if c in "\"'":
            i = skip_literal(body, i)
            continue
        if c in ";{}":
            # A braced initializer list stays one statement.
            if c == "{" and re.search(r"(\(|,|=|return)\s*$", body[start:i]):
                depth, j = 1, i + 1
                while j < n and depth:
                    if body[j] in "\"'":
                        j = skip_literal(body, j)
                        continue
                    depth += {"{": 1, "}": -1}.get(body[j], 0)
                    j += 1
                i = j
                continue
            out.append((start, body[start:i]))
            start = i + 1
        i += 1
    out.append((start, body[start:]))
    return out


class Emit:
    def __init__(self, fn, line, text, head, kind, prev, index=0):
        self.fn, self.line, self.text, self.head, self.kind = fn, line, text, head, kind
        self.prev = prev  # the string emitted before it
        self.index = index  # its statement's index in the function


def emits(fn, lists):
    """The strings fn puts on a command line: Emit(kind) with kind "arg", "mllvm" (after -mllvm), or "plugin"
    (after -plugin-opt=)."""
    out, pushed_vars = [], {}
    stmts = statements(fn.body)
    body = fn.body
    for off, stmt in stmts:
        m = re.match(r"\s*(?:static\s+)?(?:const\s+)?(?:char\s*\*\s*(?:const\s+)?|StringRef\s+|std::string\s+|"
                     r"auto\s*\*?\s*)(\w+)\s*=", stmt)
        if m and '"' in stmt:
            pushed_vars.setdefault(m.group(1), []).append((off, stmt))
    emitted_vars = set()
    for _off, stmt in stmts:
        for var in pushed_vars:
            if re.search(r"\b(?:%s)\s*\(\s*[^;]*\b%s\b" % ("|".join(EMIT_CALLS - LIST_CALLS), re.escape(var)),
                         stmt) or re.search(r"\b(?:%s)\s*(?:\.|->)\s*(?:%s)\s*\(\s*[^;]*\b%s\b" % (
                             "|".join(lists), "|".join(LIST_CALLS), re.escape(var)), stmt):
                emitted_vars.add(var)
    after_mllvm = else_mllvm = False
    prev = None
    for index, (off, stmt) in enumerate(stmts):
        # A diagnostic's strings name options; they are not passed on.
        if re.search(r"\bDiag\s*\(", stmt):
            continue
        # The value of "-mllvm" in an if's branch: its else branch has one too.
        if else_mllvm and re.match(r"\s*else\b", stmt):
            after_mllvm = True
        else_mllvm = False
        literals = list(LITERAL.finditer(stmt))
        var_stmt = None
        m = re.match(r"\s*(?:static\s+)?(?:const\s+)?(?:char\s*\*\s*(?:const\s+)?|StringRef\s+|std::string\s+|"
                     r"auto\s*\*?\s*)(\w+)\s*=", stmt)
        if m and m.group(1) in emitted_vars:
            var_stmt = m.group(1)
        for lit in literals:
            s = lit.group(1)
            line = fn.start + body.count("\n", 0, off + lit.start())
            before = stmt[:lit.start()].rstrip()
            after = stmt[lit.end():].lstrip()
            calls = enclosing_calls(stmt, lit.start(), lists)
            inner = calls[0] if calls else ""
            if before.endswith(("==", "!=", "<<")) or after.startswith(("==", "!=", "<<")):
                continue
            # A string pushed onto another list (target features) is not a command-line argument.
            if any(c.startswith("list:") for c in calls):
                continue
            # A StringSwitch's .Case(key, value): the key is compared, the value may be emitted.
            if inner == "Case":
                if before.endswith("("):
                    continue
            elif inner in TEST_CALLS:
                continue
            emitted = any(c in EMIT_CALLS for c in calls) or var_stmt is not None or inner == "Case"
            if not emitted:
                continue
            if s == "-mllvm" and not after.startswith("+"):
                after_mllvm = True
                continue
            if not s.startswith("-") and not MSVC_SLASH.match(s):
                if after_mllvm and not s:
                    continue
                if not re.search(r"PluginOptPrefix\)?\s*\+\s*$", before):
                    after_mllvm = False
                    continue
            head = bool(re.match(r"\)?\s*\+", after))
            # A variable's string is the start of a concatenation where the variable is.
            if var_stmt and re.search(r"\b%s\)?\s*\+" % re.escape(var_stmt), body):
                head = True
            if re.search(r"PluginOptPrefix\)?\s*\+\s*$", before):
                kind = "plugin"
            elif after_mllvm:
                kind = "mllvm"
                else_mllvm = True
            else:
                kind = "arg"
            prev = Emit(fn, line, s, head, kind, prev, index)
            out.append(prev)
            after_mllvm = False
    return out


RENDER = re.compile(r"\b(AddLastArg|AddAllArgs|addOptInFlag|addOptOutFlag|addAllArgs|addLastArg)\s*\(\s*(\w+)\s*,")


def rendered(fn, lists):
    """(line, record name) of each option fn renders onto a command list as the user spelled it (AddLastArg,
    AddAllArgs, addOptInFlag's positive and addOptOutFlag's negative form)."""
    out = []
    for m in RENDER.finditer(fn.body):
        if m.group(2) not in lists:
            continue
        depth, j = 1, m.end()
        while j < len(fn.body) and depth:
            depth += {"(": 1, ")": -1}.get(fn.body[j], 0)
            j += 1
        names = re.findall(r"options::OPT_(\w+)", fn.body[m.end():j])
        if m.group(1) == "addOptInFlag":
            names = names[:1]
        elif m.group(1) == "addOptOutFlag":
            names = names[1:2]
        line = fn.start + fn.body.count("\n", 0, m.start())
        out.extend((line, name) for name in names)
    return out


def respell_inputs(fn):
    """The spellings a respelling function rewrites or drops: the strings it compares (respellForLD64LLD's
    options, respellForLLDLink's link.exe option names)."""
    found = set()
    for lit in LITERAL.finditer(fn.body):
        before = fn.body[:lit.start()].rstrip()
        after = fn.body[lit.end():].lstrip()
        if before.endswith(("==", "starts_with(", "consume_front(")) or (
                before.endswith("Case(") and after.startswith(",")):
            found.add(lit.group(1))
    return found


SEPARATE_KINDS = {"KIND_SEPARATE", "KIND_JOINED_OR_SEPARATE", "KIND_MULTIARG", "KIND_SEPARATE_OR_EQ",
                  "KIND_JOINED_AND_SEPARATE"}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--tblgen", required=True, help="the build's llvm-tblgen")
    parser.add_argument("--source", default=os.path.dirname(os.path.dirname(HERE)))
    parser.add_argument("--verbose", action="store_true", help="also list each function's tools")
    args = parser.parse_args()
    src = args.source

    clang = dump_json(args.tblgen, src, "clang/include/clang/Options/Options.td", ["llvm/include", "clang/include"])
    tables = option_tables(clang, {"cc1": "CC1Option", "cc1as": "CC1AsOption"})
    lld = dump_json(args.tblgen, src, "lld/Common/Options.td", ["llvm/include", "lld/Common"])
    tables.update(option_tables(lld, {"elf": "DefaultVis", "coff": "COFFOption", "macho": "MachOOption"}))
    backend = backend_names(src)

    fns = []
    for root, _dirs, files in os.walk(os.path.join(src, DRIVER)):
        for name in sorted(files):
            if name.endswith((".cpp", ".h")):
                path = os.path.join(root, name)
                with open(path, encoding="utf-8") as f:
                    text = strip_comments(f.read())
                lists = set(re.findall(r"ArgStringList\s*&?\s*(\w+)", text)) | {"CmdArgs", "CC1Args"}
                for fn in functions(os.path.relpath(path, src).replace(os.sep, "/"), text):
                    fn.lists = lists
                    fns.append(fn)

    by_short = {}
    for fn in fns:
        by_short.setdefault(fn.short, []).append(fn)
        fn.tools = set(ROOTS.get(fn.name, ()))
    # Propagate each caller's tools to the functions it calls, by name.
    callees = {}
    for fn in fns:
        if fn.name in EXTERNAL or fn.name in LEAVES:
            continue
        names = {m.group(1) for m in CALL.finditer(fn.body)} - NOT_EDGES - {fn.short}
        cls = fn.name.rpartition("::")[0]
        callees[fn] = []
        for name in names:
            gs = [g for g in by_short.get(name, ()) if g.name not in ROOTS and g.name not in EXTERNAL]
            # A method's call of a sibling method: the class's own when it has one.
            own = [g for g in gs if cls and g.name.rpartition("::")[0] == cls]
            callees[fn].extend(own or gs)
    changed = True
    while changed:
        changed = False
        for fn, gs in callees.items():
            for g in gs:
                if not fn.tools <= g.tools:
                    g.tools |= fn.tools
                    changed = True

    # Each driver option's record: its spelling and the tools whose visibility it has (an alias renders as its
    # target).
    records = {}
    for name in clang["!instanceof"]["Option"]:
        r = clang[name]
        target = r.get("Alias") and r["Alias"].get("def")
        t = clang.get(target, r) if target else r
        vis = {v["def"] for v in t.get("Visibility") or []} or {"DefaultVis"}
        records[name] = (t["Prefixes"][0] + t["Name"] if t["Prefixes"] else t["Name"], vis, t["Kind"]["def"])

    rewritten = respell_inputs(next(fn for fn in fns if fn.name == "respellForLD64LLD"))
    link_names = respell_inputs(next(fn for fn in fns if fn.name == "respellForLLDLink"))

    def accepted(e, tool):
        if e.kind == "mllvm" or (e.kind == "plugin" and e.text.startswith("-")):
            name = e.text.lstrip("-").split("=")[0]
            return name in backend or (e.head and any(b.startswith(name) for b in backend))
        if e.kind == "plugin":
            return tables["elf"].accepts("-plugin-opt=" + e.text, e.head)
        if tool == "ld64":
            return e.text in rewritten or tables["macho"].accepts(e.text, e.head)
        if tool == "msvc":
            # A link.exe option, which respellForLLDLink rewrites for lld-link or lld-link takes as it is.
            m = LINK_EXE.match(e.text)
            return m is not None and (m.group(1).lower() in link_names or tables["coff"].accepts(e.text, e.head))
        return e.text in EXTRA.get(tool, ()) or tables[tool].accepts(e.text, e.head)

    def is_value(e, tool):
        """Whether e is the value of the option emitted before it (-target-feature -fmv)."""
        p = e.prev
        if p is None or p.head or p.kind != "arg" or tool not in tables or e.index - p.index > 1:
            return False
        return any(sp == p.text and kind in SEPARATE_KINDS for sp, kind in tables[tool].options)

    problems = []
    for fn in fns:
        if not fn.tools:
            continue
        if args.verbose:
            print("%s:%d %s -> %s" % (fn.path, fn.start, fn.name, ",".join(sorted(fn.tools))))
        for line, name in rendered(fn, fn.lists):
            if name not in records:
                continue
            spelling, vis, kind = records[name]
            ok = False
            for tool in fn.tools:
                if tool == "cc1":
                    ok = ok or "CC1Option" in vis
                elif tool == "cc1as":
                    ok = ok or "CC1AsOption" in vis
                else:
                    head = kind not in FLAG_KINDS
                    ok = ok or accepted(Emit(fn, line, spelling, head, "arg", None), tool)
            if not ok:
                problems.append((Emit(fn, line, spelling, False, "arg", None), "/".join(sorted(fn.tools))))
        for e in emits(fn, fn.lists):
            # A helper of several tools picks the tool's options at run time: one tool must accept the string.
            if not any(accepted(e, tool) or is_value(e, tool) for tool in fn.tools):
                problems.append((e, "-mllvm" if e.kind == "mllvm" else "/".join(sorted(fn.tools))))

    # The backend options clang sets itself: an array of strings given to parseBackendOptions.
    for root, _dirs, files in os.walk(os.path.join(src, "clang/lib")):
        for name in sorted(files):
            if not name.endswith(".cpp"):
                continue
            path = os.path.join(root, name)
            with open(path, encoding="utf-8") as f:
                text = strip_comments(f.read())
            rel = os.path.relpath(path, src).replace(os.sep, "/")
            for m in re.finditer(r"const char \*(\w+)\[\]\s*=\s*\{([^}]*)\}", text):
                if not re.search(r"parseBackendOptions\(\s*%s\s*\)" % m.group(1), text):
                    continue
                for lit in LITERAL.finditer(m.group(2)):
                    if lit.group(1).startswith("-") and lit.group(1).lstrip("-").split("=")[0] not in backend:
                        fn = Function(m.group(1), rel, text.count("\n", 0, m.start()) + 1, "")
                        problems.append((Emit(fn, fn.start, lit.group(1), False, "mllvm", None), "-mllvm"))

    seen = set()
    for e, tool in problems:
        key = (e.fn.path, e.line, e.text, tool)
        if key in seen:
            continue
        seen.add(key)
        print("%s:%d: %s%s goes to %s, which has no such option (in %s)" % (
            e.fn.path, e.line, e.text, "..." if e.head else "", tool, e.fn.name))
    if seen:
        print("check_forwarded_opts: %d strings no option accepts" % len(seen))
        return 1
    print("check_forwarded_opts: every forwarded option exists")
    return 0


if __name__ == "__main__":
    sys.exit(main())
