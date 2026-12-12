#!/usr/bin/env python3
"""Checks that Zap's Windows executables load only ntdll.dll, kernel32.dll and kernelbase.dll at run time.

Usage: check_loads.py BIN_DIR [--cdb CDB_EXE] [--keep DIR]

Runs each case below with the tools of BIN_DIR (a toolchain's bin directory, as utils/zap/build.py installs it), first
directly (it must succeed) and then under cdb (`cdb -g -G -o`), and counts the debugger's ModLoad lines: the image itself
and exactly ntdll, kernel32 and kernelbase. The import audit (audit_imports.py) covers the import table; this covers
what the process loads on its own (LoadLibrary, late-bound CRT functions, COM).

Cases: clang -c for x86_64-pc-windows-msvc (COFF), x86_64-linux-gnu (ELF) and aarch64-linux-gnu; lld-link and ld.lld
linking those objects; ld64.lld when BIN_DIR has it; llvm-ar rcs and qc --format=coff; llvm-profdata merge. The runs
see the environment without INCLUDE, LIB, EXTERNAL_INCLUDE and the vcvars variables, so the COFF compile and lld-link
take the Visual Studio and Windows SDK search. Exits 1 naming every case that failed or loaded another DLL.
"""

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

CDB = r"C:\Program Files (x86)\Windows Kits\10\Debuggers\x64\cdb.exe"
SYSTEM = {"ntdll.dll", "kernel32.dll", "kernelbase.dll"}
# The developer prompt's variables that would let the tools skip the Visual Studio and SDK search.
VCVARS = ("INCLUDE", "LIB", "LIBPATH", "EXTERNAL_INCLUDE", "VCToolsInstallDir", "VCINSTALLDIR", "VCToolsVersion",
          "WindowsSdkDir", "WindowsSDKVersion", "UniversalCRTSdkDir", "UCRTVersion", "VSINSTALLDIR")
SOURCE = "int main(void) { return 0; }\n"
PROFILE = "# IR level Instrumentation Flag\n:ir\nmain\n# Func Hash:\n0\n# Num Counters:\n1\n# Counter Values:\n1\n"


def cases(bin_dir):
    """(name, tool, arguments, output) in run order: the links use the compiles' objects."""
    yield "cc-coff", "clang.exe", ["--target=x86_64-pc-windows-msvc", "-c", "e.c", "-o", "e.obj"], "e.obj"
    yield "cc-elf", "clang.exe", ["--target=x86_64-linux-gnu", "-c", "e.c", "-o", "e.o"], "e.o"
    yield "cc-aarch64-elf", "clang.exe", ["--target=aarch64-linux-gnu", "-c", "e.c", "-o", "a64.o"], "a64.o"
    yield ("link-coff", "lld-link.exe", ["--nodefaultlib", "--entry=main", "--subsystem=console", "e.obj", "-o",
                                         "e.exe"], "e.exe")
    yield "link-elf", "ld.lld.exe", ["-e", "main", "e.o", "-o", "e.elf"], "e.elf"
    if os.path.exists(os.path.join(bin_dir, "ld64.lld.exe")):
        yield ("link-macho", "ld64.lld.exe", ["--arch", "arm64", "--platform-version", "macos", "13.0", "13.0",
                                              "-shared", "macho.o", "-o", "e.dylib"], "e.dylib")
    yield "ar", "llvm-ar.exe", ["rcs", "e.a", "e.o"], "e.a"
    yield "lib", "llvm-ar.exe", ["qc", "--format=coff", "e.lib", "e.obj"], "e.lib"
    yield "profdata", "llvm-profdata.exe", ["merge", "-o", "e.profdata", "e.proftext"], "e.profdata"


def loaded_modules(cdb, command, cwd, env):
    """The paths of cdb's ModLoad lines for one run of command."""
    run = subprocess.run([cdb, "-g", "-G", "-o"] + command, cwd=cwd, env=env, input="q\n", capture_output=True,
                         text=True, errors="replace")
    return [m.group(1).strip() for m in re.finditer(r"(?m)^ModLoad: \S+ \S+\s+(.*)$", run.stdout)]


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("bin_dir")
    parser.add_argument("--cdb", default=CDB)
    parser.add_argument("--keep", help="run in this directory and keep it (default: a temporary one)")
    args = parser.parse_args(argv)
    bin_dir = os.path.abspath(args.bin_dir)
    if not os.path.exists(args.cdb):
        print("check_loads: no cdb at %s (Debugging Tools for Windows)" % args.cdb, file=sys.stderr)
        return 1
    env = {k: v for k, v in os.environ.items() if k.upper() not in {v.upper() for v in VCVARS}}
    env["_NT_SYMBOL_PATH"] = ""
    work = os.path.abspath(args.keep) if args.keep else tempfile.mkdtemp(prefix="zap-loads-")
    os.makedirs(work, exist_ok=True)
    failed = []
    try:
        with open(os.path.join(work, "e.c"), "w", newline="\n") as f:
            f.write(SOURCE)
        with open(os.path.join(work, "e.proftext"), "w", newline="\n") as f:
            f.write(PROFILE)
        if os.path.exists(os.path.join(bin_dir, "ld64.lld.exe")):
            subprocess.run([os.path.join(bin_dir, "clang.exe"), "--target=arm64-apple-macos13", "-c", "e.c", "-o",
                            "macho.o"], cwd=work, env=env, check=True)
        for name, tool, arguments, output in cases(bin_dir):
            command = [os.path.join(bin_dir, tool)] + arguments
            path = os.path.join(work, output)
            if os.path.exists(path):
                os.remove(path)
            run = subprocess.run(command, cwd=work, env=env, capture_output=True, text=True, errors="replace")
            if run.returncode or not os.path.exists(path):
                print("%-15s FAILED: exit %d, %s\n%s" % (name, run.returncode, output if os.path.exists(path) else
                                                         "no " + output, (run.stdout + run.stderr).strip()))
                failed.append(name)
                continue
            # The first ModLoad is the image (cdb may name it "image<base>"), then what the process maps.
            modules = loaded_modules(args.cdb, command, work, env)
            names = [os.path.basename(m).lower() for m in modules]
            extra = [m for m in modules[1:] if os.path.basename(m).lower() not in SYSTEM]
            ok = len(modules) == 1 + len(SYSTEM) and set(names[1:]) == SYSTEM
            print("%-15s %d modules%s" % (name, len(modules), "" if ok else "  <- expected %s + %s; extra: %s" % (
                tool, ", ".join(sorted(SYSTEM)), ", ".join(os.path.basename(m) for m in extra) or "none")))
            if not ok:
                failed.append(name)
    finally:
        if not args.keep:
            shutil.rmtree(work, ignore_errors=True)
    if failed:
        print("check_loads: FAILED: %s" % ", ".join(failed))
        return 1
    print("check_loads: every case loads only its image, %s" % ", ".join(sorted(SYSTEM)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
