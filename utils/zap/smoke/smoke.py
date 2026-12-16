#!/usr/bin/env python3
"""Zap smoke tests: a general compiler and linker check.

Builds small C and C++ programs (cases/) for x86-64 and AArch64 as COFF (Windows), ELF (Linux, Android) and
Mach-O (macOS): -O0 and -O2, -g, -flto, thread-local storage, varargs, atomics, vector intrinsics, a vector lane
that starts undefined, inline assembly, C++ static initialization, virtual dispatch and exceptions (MSVC and
Itanium), SEH, a C++ precompiled header read by its user, and static and shared linking with lld for each format.
Every case compiles and links; the Windows x64 programs run here and the Linux x86-64 ones run with --wsl (one wsl
call for all). On a Linux host the cases that need the MSVC and Windows SDK headers and libraries are skipped and
the Linux x86-64 programs run there. Each output file and each program's output is compared with golden.txt,
recorded from the current toolchain with --record. The outputs are deterministic: no identification, no time
stamps, no build paths, and the hashes ignore the compiler's repository and revision.
Programs without a C library here use cases/smoke.h's runtime (raw system calls; Windows AArch64 bare).

Usage: smoke.py --toolchain DIR [--record | --record-missing] [--wsl] [--jobs N] [--scratch DIR] [--only SUBSTRING]
  DIR is a toolchain with bin/ (utils/zap/build's BUILD_DIR/toolchain). Exit status 0 when everything matches.
"""

import argparse
import hashlib
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
CASES = os.path.join(HERE, "cases")
GOLDEN = os.path.join(HERE, "golden.txt")

# name: (clang target, kind). Kinds: "hosted" (Windows with the MSVC runtime), "bare" (Windows without a runtime:
# this host has no AArch64 MSVC libraries), "linux" (no C library, system calls), "darwin" (no C library, linked
# by the driver's default Mach-O linker, ld64.lld).
PLATFORMS = {
    "win-x64": ("x86_64-windows-msvc", "hosted"),
    "win-arm64": ("aarch64-windows-msvc", "bare"),
    "linux-x64": ("x86_64-linux-gnu", "linux"),
    "linux-arm64": ("aarch64-linux-gnu", "linux"),
    "android-arm64": ("aarch64-linux-android29", "linux"),
    "mac-x64": ("x86_64-apple-macos13", "darwin"),
    "mac-arm64": ("arm64-apple-macos13", "darwin"),
}
# The programs that run on this host: Windows x64 here, Linux x86-64 on a Linux x86-64 host (else with --wsl).
WINDOWS_HOST = os.name == "nt"
RUNS_HERE = {"win-x64"} if WINDOWS_HOST else \
    {"linux-x64"} if sys.platform == "linux" and os.uname().machine == "x86_64" else set()
RUNS_WSL = {"linux-x64"}

DETERMINISTIC = ["-fno-ident", "-fdebug-compilation-dir=.", "-gno-codeview-command-line"]


class Case:
    """A program: its sources (each with extra compile options), how it links, and whether it runs."""

    def __init__(self, name, sources, opt="-O2", link="exe", flags=(), platforms=None, run=True,
                 runtime=False, pch=None, sdk=False):
        self.name, self.sources, self.opt, self.link = name, sources, opt, link
        # A C++ header the sources read as a precompiled header (-include-pch), built first with their options.
        self.pch = pch
        self.flags, self.platforms, self.run = list(flags), platforms, run
        # Needs the target's runtime to link (TLS, SEH): only an object where there is none here.
        self.runtime = runtime
        # Includes the Windows SDK's headers (windows.h) on every platform.
        self.sdk = sdk

    def needs_sdk(self, plat):
        """Whether the case needs the MSVC and Windows SDK headers and libraries, which only a Windows host has."""
        return PLATFORMS[plat][1] == "hosted" or self.sdk


C_CASES = [
    Case("basic-O0", ["basic.c"], "-O0"),
    Case("basic-O2", ["basic.c"]),
    Case("varargs", ["varargs.c"]),
    Case("atomics", ["atomics.c"]),
    Case("simd", ["simd.c"]),
    Case("lanes", ["lanes.c"]),
    Case("asm", ["asm.c"]),
    # No C library sets up the thread pointer of a static Linux program: link only. As a PIE, the system's
    # dynamic loader sets it up before the entry, so tls-pie runs.
    Case("tls", ["tls.c"], runtime=True, run=False),
    Case("tls-pie", ["tls.c"], flags=["-fPIE"], link="pie", platforms=["linux-x64", "linux-arm64"]),
    Case("tls-pic", ["tls.c"], flags=["-fPIC"], platforms=["linux-x64", "linux-arm64", "android-arm64"],
         link="obj"),
    Case("debug-O0", ["basic.c"], "-O0", flags=["-g"]),
    Case("debug-O2", ["varargs.c"], flags=["-g"]),
    Case("lto", ["basic.c"], flags=["-flto"]),
    Case("classes", ["classes.cpp"]),
    Case("pch", ["pch.cpp"], pch="pch.h"),
    Case("eh", ["classes.cpp"], flags=["-DSMOKE_EXCEPTIONS"], link="obj-unless-hosted"),
    Case("seh", ["seh.c"], "-O1", platforms=["win-x64", "win-arm64"], runtime=True, sdk=True),
    Case("static", ["libmain.c", "lib.c"], link="static"),
    Case("shared", ["libmain.c", "lib.c"], link="shared"),
]


def sha(path, version):
    """The hash of path's contents, with the compiler's "REPOSITORY REVISION" (in debug info producers and the
    linker's .comment) zeroed."""
    with open(path, "rb") as f:
        data = f.read()
    if version:
        data = data.replace(version, b"0" * len(version))
    return hashlib.sha256(data).hexdigest()[:16]


class Runner:
    def __init__(self, toolchain, scratch, wsl):
        self.bin = os.path.join(os.path.abspath(toolchain), "bin")
        self.clang = os.path.join(self.bin, "clang.exe" if os.name == "nt" else "clang")
        self.ar = os.path.join(self.bin, "llvm-ar.exe" if os.name == "nt" else "llvm-ar")
        self.scratch = scratch
        self.wsl = wsl
        # The sources with LF line ends, whatever the checkout's: debug info holds their checksums.
        self.cases = os.path.join(scratch, "cases")
        shutil.rmtree(self.cases, ignore_errors=True)
        os.makedirs(self.cases)
        for name in os.listdir(CASES):
            with open(os.path.join(CASES, name), "rb") as f:
                data = f.read().replace(b"\r\n", b"\n")
            with open(os.path.join(self.cases, name), "wb") as f:
                f.write(data)
        # "clang version X (REPOSITORY REVISION)": debug info and lld's .comment name it; the hashes ignore
        # "REPOSITORY REVISION", so they don't depend on the clone's remote URL.
        version = subprocess.run([self.clang, "--version"], capture_output=True, text=True).stdout
        first = version.splitlines()[0] if version else ""
        self.version = first[first.rfind("(") + 1:-1].encode() if first.endswith(")") else b""

    def call(self, cmd, cwd, log):
        log.append(" ".join(cmd))
        p = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
        if p.stdout or p.stderr:
            log.append((p.stdout + p.stderr).rstrip())
        if p.returncode:
            raise RuntimeError("exit %d" % p.returncode)

    def compile(self, plat, case, src, obj, cwd, log, extra=(), lang=None):
        target, kind = PLATFORMS[plat]
        cxx = src.endswith(".cpp") or lang == "c++-header"
        cmd = [self.clang, "--target=" + target, case.opt] + (["-x", lang] if lang else []) + [
               "-c", os.path.join(self.cases, src), "-o", obj,
               "-I", self.cases, "-ffile-prefix-map=" + self.cases + "=cases",
               "-ffile-prefix-map=" + os.path.dirname(self.bin) + "=toolchain"] + DETERMINISTIC + case.flags + list(extra)
        if kind == "hosted":
            cmd += ["-DSMOKE_HOSTED", "-mno-incremental-linker-compatible"]
            if cxx:
                cmd += ["-fexceptions", "-fcxx-exceptions"]
        else:
            cmd += ["-ffreestanding", "-fno-stack-protector"]
            if kind == "bare":
                cmd += ["-DSMOKE_BARE", "-mno-incremental-linker-compatible"]
            elif target.startswith("aarch64"):
                cmd += ["-mno-outline-atomics"]  # no runtime with the helpers
            if cxx:
                cmd += ["-fno-rtti", "-fno-threadsafe-statics"]
                if "-DSMOKE_EXCEPTIONS" in case.flags:
                    cmd += ["-fexceptions", "-fcxx-exceptions"]
                else:
                    cmd += ["-fno-exceptions"]
        if cxx:
            cmd += ["-std=c++17"]
        self.call(cmd, cwd, log)

    def link(self, plat, objs, out, cwd, log, shared=False, libs=(), lto=False, pie=False):
        target, kind = PLATFORMS[plat]
        cmd = [self.clang, "--target=" + target, "-o", out] + objs + list(libs)
        if lto:
            cmd += ["-flto"]
        if kind == "darwin":
            # The driver's default linker, ld64.lld. The debug map names the objects: without the build directory
            # and their time stamps.
            cmd += ["-nostdlib", "-Wl,--brepro", "-Wl,--oso-prefix=" + cwd + os.sep]
            cmd += ["-dynamiclib", "-install_name", "@rpath/" + os.path.basename(out)] if shared else \
                ["-Wl,-e,_smoke_start", "-Wl,--rpath=@executable_path"]
            self.call(cmd, cwd, log)
            return
        cmd += ["-fuse-ld=lld"]
        if kind in ("hosted", "bare"):
            cmd += ["-Wl,--brepro"]
            if kind == "bare":
                cmd += ["-nostdlib", "-Wl,--entry=smoke_start" if not shared else "-Wl,--no-entry",
                        "-Wl,--subsystem=console"]
            if shared:
                cmd += ["-shared", "-Wl,--out-implib=" + os.path.splitext(out)[0] + ".lib"]
        else:
            cmd += ["-nostdlib", "-Wl,--build-id=none", "-Wl,--hash-style=gnu"]
            if shared:
                cmd += ["-shared"]
            elif libs or pie:
                cmd += ["-Wl,-e,smoke_start", "-Wl,-rpath,$ORIGIN", "-pie"]
            else:
                cmd += ["-static", "-Wl,-e,smoke_start"]
        self.call(cmd, cwd, log)

    def build(self, plat, case, log):
        """Builds case for plat, logging the commands; returns (directory, outputs to check, program to run
        or None)."""
        target, kind = PLATFORMS[plat]
        cwd = os.path.join(self.scratch, plat, case.name)
        shutil.rmtree(cwd, ignore_errors=True)
        os.makedirs(cwd)
        outputs = []
        coff = kind in ("hosted", "bare")
        exe = "smoke.exe" if coff else "smoke"
        lto = "-flto" in case.flags
        objs = []
        link = case.link
        if link == "obj-unless-hosted":
            link = "exe" if kind == "hosted" else "obj"
        if case.runtime and kind in ("bare", "darwin"):
            link = "obj"
        if link in ("static", "shared"):
            main_obj, lib_obj = "main.o", "lib.o"
            pic = [] if coff else ["-fPIC"]
            self.compile(plat, case, case.sources[0], main_obj, cwd, log,
                         ["-DSMOKE_SHARED"] if link == "shared" else [])
            self.compile(plat, case, case.sources[1], lib_obj, cwd, log,
                         (["-DSMOKE_SHARED"] if link == "shared" else []) + pic)
            outputs += [main_obj, lib_obj]
            if link == "static":
                lib = "smokelib.lib" if coff else "libsmoke.a"
                self.call([self.ar, "rcs", lib, lib_obj], cwd, log)
                outputs.append(lib)
                self.link(plat, [main_obj], exe, cwd, log, libs=[lib])
            else:
                lib = {"hosted": "smokelib.dll", "bare": "smokelib.dll", "linux": "libsmoke.so",
                       "darwin": "libsmoke.dylib"}[kind]
                self.link(plat, [lib_obj], lib, cwd, log, shared=True)
                outputs.append(lib)
                implib = "smokelib.lib" if coff else lib
                self.link(plat, [main_obj], exe, cwd, log, libs=[implib])
            outputs.append(exe)
        else:
            extra = []
            if case.pch:
                pch = os.path.splitext(case.pch)[0] + ".pch"
                self.compile(plat, case, case.pch, pch, cwd, log, lang="c++-header")
                extra = ["-include-pch", pch]
            for i, src in enumerate(case.sources):
                obj = "%s%d.o" % (os.path.splitext(src)[0], i)
                self.compile(plat, case, src, obj, cwd, log, extra)
                objs.append(obj)
                if not lto:
                    outputs.append(obj)
            if link in ("exe", "pie"):
                self.link(plat, objs, exe, cwd, log, lto=lto, pie=link == "pie")
                outputs.append(exe)
        runnable = case.run and link in ("exe", "pie", "static", "shared") and (
            plat in RUNS_HERE or (self.wsl and plat in RUNS_WSL))
        return cwd, outputs, (exe if runnable else None)

    def execute(self, cwd, exe):
        p = subprocess.run([os.path.join(cwd, exe)], cwd=cwd, capture_output=True, text=True, timeout=30)
        return p.returncode, p.stdout.replace("\r\n", "\n")

    def execute_wsl(self, programs):
        """Runs the Linux programs ({key: (directory, program)}) with one wsl call; returns {key: (exit
        status, output)}."""
        lines = ["#!/bin/sh"]
        for key, (cwd, exe) in sorted(programs.items()):
            rel = os.path.relpath(cwd, self.scratch).replace(os.sep, "/")
            lines.append("(cd '%s' && ./%s > run.out 2>/dev/null; echo $? > run.status)" % (rel, exe))
        script = os.path.join(self.scratch, "run_linux.sh")
        with open(script, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(lines) + "\n")
        subprocess.run(["wsl", "--cd", self.scratch, "sh", "run_linux.sh"], capture_output=True, timeout=600)
        results = {}
        for key, (cwd, exe) in programs.items():
            try:
                with open(os.path.join(cwd, "run.status"), encoding="utf-8") as f:
                    status = int(f.read().strip() or "-1")
                with open(os.path.join(cwd, "run.out"), encoding="utf-8", newline="") as f:
                    out = f.read()
            except OSError:
                status, out = -1, ""
            results[key] = (status, out)
        return results


def escape(s):
    return s.replace("\\", "\\\\").replace("\n", "\\n")


def read_golden():
    golden = {}
    if os.path.exists(GOLDEN):
        with open(GOLDEN, encoding="utf-8") as f:
            for line in f:
                line = line.rstrip("\r\n")
                if line and not line.startswith("#"):
                    key, _, value = line.partition("\t")
                    golden[key] = value
    return golden


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--toolchain", required=True)
    parser.add_argument("--record", action="store_true", help="rewrite golden.txt from this toolchain")
    parser.add_argument("--record-missing", action="store_true",
                        help="add the results golden.txt lacks (such as a host's program runs), keep the others")
    parser.add_argument("--wsl", action="store_true", help="also run the Linux x86-64 programs with wsl")
    parser.add_argument("--jobs", type=int, default=5)
    parser.add_argument("--scratch", default=os.path.join(os.environ.get("TEMP", "/tmp"), "zap-smoke"))
    parser.add_argument("--only", help="run only the cases whose platform/name contains this")
    args = parser.parse_args()

    runner = Runner(args.toolchain, os.path.abspath(args.scratch), args.wsl)
    work = [(plat, case) for case in C_CASES for plat in PLATFORMS
            if (case.platforms is None or plat in case.platforms)
            and (not args.only or args.only in plat + "/" + case.name)]
    # Without the Windows SDK (any host but Windows) its cases are skipped; --record keeps their golden results.
    skipped = set() if WINDOWS_HOST else {plat + "/" + case.name for plat, case in work if case.needs_sdk(plat)}
    work = [(plat, case) for plat, case in work if plat + "/" + case.name not in skipped]

    linux_programs = {}

    def one(item):
        plat, case = item
        key = plat + "/" + case.name
        results, log = {}, []
        try:
            cwd, outputs, exe = runner.build(plat, case, log)
            for out in outputs:
                path = os.path.join(cwd, out)
                results[key + ":" + out] = "%d %s" % (os.path.getsize(path), sha(path, runner.version))
            if exe and plat in RUNS_HERE:
                code, stdout = runner.execute(cwd, exe)
                results[key + ":run"] = "%d %s" % (code, escape(stdout))
            elif exe:
                linux_programs[key] = (cwd, exe)
            return key, results, None
        except Exception as e:  # noqa: BLE001 - reported as a failed case
            return key, results, "%s\n    %s" % (e, "\n    ".join(log))

    with ThreadPoolExecutor(args.jobs) as pool:
        done = list(pool.map(one, work))
    if linux_programs:
        ran = runner.execute_wsl(linux_programs)
        for key, results, error in done:
            if key in ran:
                code, stdout = ran[key]
                results[key + ":run"] = "%d %s" % (code, escape(stdout))

    golden = read_golden()
    failures, recorded = 0, {}
    for key, results, error in done:
        if error:
            failures += 1
            print("smoke: FAIL %s: %s" % (key, error))
            continue
        recorded.update(results)
        if args.record or args.record_missing:
            continue
        for name, value in results.items():
            want = golden.get(name)
            if want != value:
                failures += 1
                print("smoke: DIFF %s\n    golden %s\n    now    %s" % (name, want, value))
    if args.record or args.record_missing:
        if args.record_missing:
            recorded.update(golden)
        if args.wsl is False:  # keep the WSL results recorded by an earlier --wsl run
            recorded.update({k: v for k, v in golden.items() if k.endswith(":run") and k.startswith("linux-")
                             and k not in recorded})
        recorded.update({k: v for k, v in golden.items() if k.partition(":")[0] in skipped})
        with open(GOLDEN, "w", encoding="utf-8", newline="\n") as f:
            f.write("# Recorded by smoke.py --record: <platform>/<case>:<output>\\t<size> <sha256/16>, or\n"
                    "# <platform>/<case>:run\\t<exit status> <standard output>.\n")
            for name in sorted(recorded):
                f.write("%s\t%s\n" % (name, recorded[name]))
        print("smoke: recorded %d results in %s" % (len(recorded), GOLDEN))
    print("smoke: %d cases, %d failures%s" % (len(done), failures, ", %d skipped (no Windows SDK on this host)" %
                                             len(skipped) if skipped else ""))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
