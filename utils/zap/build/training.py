#!/usr/bin/env python3
"""Zap's training corpus: a toolchain at work on Zap's own sources, the run that pgo.py profiles.

Usage: training.py --toolchain DIR --out DIR [--run RUN,...] [--jobs N] [--keep]

Each run starts from an empty OUT/RUN and needs nothing beyond this checkout and the host's own toolchain setup (on
Windows Visual Studio and the Windows SDK, on Linux the system's C++ library and headers):
  slice    Zap's build tool (the toolchain's bin/zap-build) builds a slice of this checkout with the toolchain's own
           drivers (--llvm DIR/bin; on Windows --option selfhost: clang's GNU driver and lld-link's GNU command line)
           with full LTO (--option lto_full; Zap has no ThinLTO) for the host: the TableGen programs, clang's Sema and
           CodeGen, LLVM's InstCombine and llvm-profdata. Front-end-heavy C++ on the host's standard library with
           precompiled headers, the C of LLVM's Support (BLAKE3, regex), -O3 bitcode compiles, llvm-ar's bitcode
           archives, and four full-LTO links with -O3 back ends (the three TableGen programs, llvm-profdata) by lld in
           the host's format, on one thread each (--option training).
  aarch64  AArch64 code generation without a sysroot, at -O3: compiler-rt's builtins (C) for Linux (ELF), Windows
           (COFF) and macOS (Mach-O), and for Windows also LLVM libc's correctly rounded math
           (llvm/lib/Support/MathFunctions.cpp, freestanding C++ that elsewhere needs the system's headers), each set
           archived by llvm-ar. The ELF set is bitcode, full-LTO-linked by ld.lld into a shared object; the Mach-O set
           is machine code linked by ld64.lld into a dynamic library; the COFF set stays objects (a DLL needs the
           Windows SDK's AArch64 libraries). Each clang compiles a batch of the builtins: an instrumented process
           merges about 200 MB of counters into the profile at exit.
  tool     the build tool utils/zap/build/build.cpp, freestanding C++ without a standard library, with full LTO at
           -O2 and at -Oz with the machine outliner (as size-tuned code builds): a static x86-64 Linux image
           (ld.lld) and an x86-64 Windows image (lld-link, linked where the driver finds the Windows SDK, i.e. on
           Windows; elsewhere compiled to an object without LTO).
The commands run JOBS at a time (default: the processors). OUT/RUN is deleted after the run unless --keep (for the
slice: its objects, compile_commands.json and the links' response files).
"""

import argparse
import concurrent.futures
import glob
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
SOURCE = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
WINDOWS = os.name == "nt"
EXE = ".exe" if WINDOWS else ""
RUNS = ("slice", "aarch64", "tool")

# The slice's targets: what they need (the TableGen programs and tables, LLVMSupport, LLVMCore and the rest of
# llvm-profdata's libraries) comes with them.
SLICE = ["clangSema", "clangCodeGen", "LLVMInstCombine", "llvm-profdata"]
# The AArch64 targets: (name, clang target).
AARCH64 = [("elf", "aarch64-linux-gnu"), ("coff", "aarch64-windows-msvc"), ("macho", "arm64-apple-macos13")]
# compiler-rt's builtins that need a C library or an operating system's headers (or are a platform's own), and
# those of the x87 80-bit format (xf, xc3), which AArch64 lacks.
BUILTINS_SKIPPED = {"apple_versioning", "atomic", "clear_cache", "crtbegin", "crtend", "emutls",
                    "enable_execute_stack", "eprintf", "int_util", "os_version_check"}
# Every link on one thread: an instrumented toolchain's counters are not atomic (rules/build.txt), so a profile is
# exact and repeatable only when no tool updates them from several threads (clang is single-threaded).
ONE_THREAD = ["--threads=1", "--lto-cg-threads=1"]


def say(text):
    print("training: " + text, flush=True)


def call(command, env, cwd=None):
    code = subprocess.run(command, env=env, cwd=cwd).returncode
    if code:
        sys.exit("training: failed (exit %d): %s" % (code, " ".join(command)))


def parallel(commands, jobs, env):
    """Runs the (command, directory) pairs, jobs at a time."""
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        for future in [pool.submit(call, command, env, cwd) for command, cwd in commands]:
            future.result()


def slice_build(bin_dir, out, jobs, env, keep):
    command = [os.path.join(bin_dir, "zap-build" + EXE), "--checkout", SOURCE, "--tool",
               os.path.join(HERE, "build.cpp"), "--pin", os.path.join(HERE, "toolchain.json"), "--rules",
               os.path.join(HERE, "rules"), "--out", out, "--llvm", bin_dir, "--jobs", str(jobs), "--option",
               "lto_full", "--option", "training"]
    if WINDOWS:
        command += ["--option", "selfhost"]
    if keep:
        command.append("-KeepIntermediates")
    call(command + SLICE, env)


def builtins():
    """compiler-rt's builtins for AArch64: aarch64/'s, and the generic ones they do not replace (as its CMake)."""
    root = os.path.join(SOURCE, "compiler-rt", "lib", "builtins")
    specific = sorted(glob.glob(os.path.join(root, "aarch64", "*.c")))
    replaced = {os.path.basename(s) for s in specific}
    generic = [s for s in sorted(glob.glob(os.path.join(root, "*.c"))) if os.path.basename(s) not in replaced]
    names = [(s, os.path.basename(s)[:-2]) for s in generic + specific]
    return [s for s, name in names if not (name in BUILTINS_SKIPPED or "xf" in name or name.endswith("xc3"))]


def aarch64(bin_dir, out, jobs, env):
    clang = os.path.join(bin_dir, "clang" + EXE)
    config = os.path.join(HERE, "config", "windows" if WINDOWS else "linux")  # llvm/Config/llvm-config.h
    sources = builtins()
    compiles = []
    for name, target in AARCH64:
        common = [clang, "--target=" + target, "-O3", "-ffreestanding", "-nostdlibinc", "-c"]
        if name == "elf":
            common += ["-fPIC", "-flto"]
        if name == "coff":  # the longest compile first
            compiles.append((common + ["-std=c++17", "-fno-exceptions", "-fno-rtti",
                                       "-I" + os.path.join(SOURCE, "libc"),
                                       "-I" + os.path.join(SOURCE, "third-party", "core-math"),
                                       "-I" + os.path.join(SOURCE, "llvm", "include"), "-I" + config,
                                       os.path.join(SOURCE, "llvm", "lib", "Support", "MathFunctions.cpp")],
                             os.path.join(out, name)))
        os.makedirs(os.path.join(out, name))
        compiles += [(common + sources[i::jobs], os.path.join(out, name)) for i in range(jobs)]
    parallel(compiles, jobs, env)
    ar = os.path.join(bin_dir, "llvm-ar" + EXE)
    for name, _ in AARCH64:
        call([ar, "rcs", os.path.join(out, name, "training.a")] + sorted(glob.glob(os.path.join(out, name, "*.o*"))),
             env)
    elf, macho = os.path.join(out, "elf"), os.path.join(out, "macho")
    parallel([([os.path.join(bin_dir, "ld.lld" + EXE), "-shared", "--lto-O3", "-o",
                os.path.join(elf, "libtraining.so"), "--whole-archive", os.path.join(elf, "training.a")] + ONE_THREAD,
               elf),
              ([clang, "--target=arm64-apple-macos13", "-nostdlib", "-dynamiclib", "-Wl,-undefined,dynamic_lookup",
                "-o", os.path.join(macho, "libtraining.dylib"), "-Wl,-all_load", os.path.join(macho, "training.a")] +
               ["-Wl," + o for o in ONE_THREAD], macho)], jobs, env)


def tool(bin_dir, out, jobs, env):
    clang = os.path.join(bin_dir, "clang++" + EXE)
    commands = []
    for name, opt in (("O2", ["-O2"]), ("Oz", ["-Oz", "-moutline"])):
        common = [clang] + opt + ["-std=c++23", "-nostdinc", "-ffreestanding", "-fms-extensions", "-fno-exceptions",
                                  "-fno-rtti", "-fno-stack-protector", "-Wall", "-Wextra", "-I",
                                  os.path.join(HERE, "include"), os.path.join(HERE, "build.cpp")]
        link = ["-flto", "-fuse-ld=lld", "-nostdlib"] + ["-Wl," + o for o in ONE_THREAD]
        commands.append(common + ["--target=x86_64-linux-gnu", "-static", "-o",
                                  os.path.join(out, "zap-build-linux-" + name)] + link)
        windows = common + ["--target=x86_64-windows-msvc", "-mno-stack-arg-probe"]
        if WINDOWS:
            commands.append(windows + link + ["-Wl,--entry=start,--subsystem=console,ntdll.lib,kernel32.lib", "-o",
                                              os.path.join(out, "zap-build-%s.exe" % name)])
        else:
            commands.append(windows + ["-c", "-o", os.path.join(out, "zap-build-%s.obj" % name)])
    parallel([(command, out) for command in commands], jobs, env)


def train(toolchain, out, runs, jobs=None, env=None, keep=False):
    """The runs of RUNS that runs names, with toolchain (a BUILD/toolchain directory), in out/RUN."""
    bin_dir = os.path.join(os.path.abspath(toolchain), "bin")
    jobs = jobs or os.cpu_count()
    env = env or dict(os.environ)
    for run in runs:
        directory = os.path.join(os.path.abspath(out), run)
        shutil.rmtree(directory, ignore_errors=True)
        os.makedirs(directory)
        start = time.monotonic()
        if run == "slice":
            slice_build(bin_dir, directory, jobs, env, keep)
        elif run == "aarch64":
            aarch64(bin_dir, directory, jobs, env)
        else:
            tool(bin_dir, directory, jobs, env)
        say("%s (%.0f s)" % (run, time.monotonic() - start))
        if not keep:
            shutil.rmtree(directory, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--toolchain", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--run", help="a subset of the runs: " + ", ".join(RUNS))
    ap.add_argument("--jobs", type=int)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()
    runs = [r for r in RUNS if not args.run or r in args.run.split(",")]
    if not runs:
        ap.error("--run names none of " + ", ".join(RUNS))
    train(args.toolchain, args.out, runs, args.jobs, keep=args.keep)
    return 0


if __name__ == "__main__":
    sys.exit(main())
