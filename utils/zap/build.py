#!/usr/bin/env python3
"""Builds Zap on Windows from a worktree into a build directory, inside a build slot.

Usage: build.py BUILD_DIR [--source WORKTREE] [--host BIN] [--slot NAME] [--no-slot] [--jobs N (default 5)]
                [--lto thin|full] [--profile FILE.profdata | --instrument] [--multicall] [--clean]
                [--configure-only]

The configuration is the llvm-pe Windows release workflow's (windows-toolchain-release.yml) without ThinLTO:
clang-cl from the workflow's bootstrap release (toolchain-2026.11.30.2), Release, static MSVC runtime, rpmalloc,
/GS-, -O3, Haswell without AVX2 and FMA, no FP contraction, no unwind tables, X86 and AArch64, and the fork's
code generation options (-enable-ipra, -x86-ipra-nocsr=false, -x86-function-alignment=1, -x86-internal-cc and
lld-link's /OPT:LLDBRANCHRELAX). It builds clang, lld, llvm-ar and llvm-profdata in BUILD_DIR/build and
installs a toolchain into BUILD_DIR/toolchain: bin/ with every driver name the reference app and the release use (clang,
clang++, lld-link, ld.lld, llvm-ar: hard links to clang.exe, lld.exe and llvm-ar.exe, plus
llvm-profdata.exe; with --multicall, one zap.exe built as LLVM's multicall llvm-driver, and every name a hard link
to it), clang's resource headers (the release's components core, x86, arm-common, aarch64, windows,
utility) under lib/clang/<version>/include, and the licences. utils/zap/identity.py builds the reference app with it. Then it
runs audit_imports.py (the import tables name only ntdll, kernel32 and kernelbase) and check_loads.py (every tool's
process loads only those three, under cdb) over the installed bin directory; either failing fails the build.

Release mode, for speed comparisons with the pin (which the workflow builds with the host's ThinLTO and -O3 LTO
backends, no PGO): --lto thin is the pin's configuration (LLVM_ENABLE_LTO=Thin, lld-link /opt:lldlto=3), --lto
full links each binary as one module. --profile FILE builds with an instrumentation profile
(LLVM_PROFDATA_FILE, -fprofile-instr-use); --instrument builds an IR-instrumented toolchain
(LLVM_BUILD_INSTRUMENTED=IR) that writes raw profiles to BUILD_DIR/profiles. A PGO release is: build.py A
--instrument; build the reference app with A/toolchain (the training run, with LLD_IN_TEST=1 in the environment: lld
otherwise leaves through its fast exit, which skips the profile runtime's exit hook and leaves an empty
.profraw; with it lld returns from main, same output); merge A/profiles/*.profraw into FILE with the
host's llvm-profdata (the profile format is the host compiler's); build.py B --lto thin --profile FILE. The host
needs the profile runtime (lib/clang/<v>/lib/windows/clang_rt.profile-x86_64.lib) for --instrument and an
llvm-profdata for the merge. The pinned bootstrap has neither and this script's toolchain has only llvm-profdata,
so a PGO run takes a host with compiler-rt's profile runtime added (--host). The everyday builds stay without
LTO. A BUILD_DIR keeps its mode: asking for another one starts it over.

A rebuild of an existing BUILD_DIR is incremental (--clean starts over). The slot is the shared build slot of
C:/Users/Maj/AppData/Local/Temp/android/slot.sh (its SLOT_COUNT slots; a waiting slot_take_all blocks new takes),
worth its SLOT_JOBS parallel jobs; --no-slot skips it, for callers that already hold one (slot_take_all: --jobs 16). Exit
status: 0 when the toolchain is installed.
"""

import argparse
import glob
import json
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
SLOT_SH = "C:/Users/Maj/AppData/Local/Temp/android/slot.sh"


def _slot_settings():
    """slot.sh's LOCKS, SLOT_COUNT and SLOT_JOBS (its NAME=value lines), so both protocols count the same slots."""
    settings = {}
    with open(SLOT_SH) as f:
        for line in f:
            name, eq, value = line.strip().partition("=")
            if eq and name in ("LOCKS", "SLOT_COUNT", "SLOT_JOBS") and name not in settings:
                settings[name] = value
    return settings["LOCKS"], int(settings["SLOT_COUNT"]), int(settings["SLOT_JOBS"])


# SLOT_JOBS: the parallel jobs one slot is worth; a slot_take_all holder passes --jobs 16.
LOCKS, SLOTS, SLOT_JOBS = _slot_settings()
BOOTSTRAP = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Zap-toolchain", "toolchain-2026.11.30.2", "bin")
TARGETS = ["clang", "lld", "llvm-ar", "llvm-profdata"]
HEADER_COMPONENTS = ["core", "x86", "arm-common", "aarch64", "windows", "utility"]
# Installed name -> built executable. Each driver picks its mode from its name.
TOOLS = {
    "clang.exe": "clang.exe", "clang++.exe": "clang.exe",
    "lld-link.exe": "lld.exe", "ld.lld.exe": "lld.exe",
    "llvm-ar.exe": "llvm-ar.exe",
    "llvm-profdata.exe": "llvm-profdata.exe",
}
LLVM_OPTIONS = ("-mllvm -enable-ipra -mllvm -x86-ipra-nocsr=false -mllvm -x86-function-alignment=1 "
                "-mllvm -x86-internal-cc")
LINK_OPTIONS = ("/mllvm:-enable-ipra /mllvm:-x86-ipra-nocsr=false /mllvm:-x86-function-alignment=1 "
                "/mllvm:-x86-internal-cc /mllvm:-align-loops=1 /OPT:LLDBRANCHRELAX")
TARGET_OPTIONS = "/clang:-march=haswell /clang:-mno-avx2 /clang:-mno-fma /clang:-ffp-contract=off"


def _windows_process_alive(pid):
    """Whether the Windows process pid still runs (an open handle can outlive the process: check its exit code)."""
    import ctypes
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenProcess.restype = ctypes.c_void_p
    handle = kernel32.OpenProcess(0x1000, False, pid)  # PROCESS_QUERY_LIMITED_INFORMATION
    if not handle:
        return ctypes.get_last_error() == 5  # ERROR_ACCESS_DENIED: it exists
    code = ctypes.c_ulong()
    ok = kernel32.GetExitCodeProcess(ctypes.c_void_p(handle), ctypes.byref(code))
    kernel32.CloseHandle(ctypes.c_void_p(handle))
    return not ok or code.value == 259  # STILL_ACTIVE


class Slot:
    """One build slot, the protocol of slot.sh: a build-N directory with an owner file. The owner line is
    "NAME win:PID HH:MM:SS" with the Windows pid of this process, so a waiting Slot removes the lock of a dead
    one; slot.sh's lines ("NAME PID HH:MM:SS", shell pids) are left alone."""

    def __init__(self, name):
        self.token = "%s win:%d %s" % (name, os.getpid(), time.strftime("%H:%M:%S"))
        self.path = None

    @staticmethod
    def _reclaim(path):
        """Removes the lock at path when a Slot of a process that no longer runs owns it."""
        try:
            with open(os.path.join(path, "owner")) as f:
                fields = f.read().split()
        except OSError:
            return
        if len(fields) == 3 and fields[1].startswith("win:") and fields[1][4:].isdigit() and \
                not _windows_process_alive(int(fields[1][4:])):
            print("build: removing the stale lock %s (%s)" % (path, " ".join(fields)), flush=True)
            shutil.rmtree(path, ignore_errors=True)

    def __enter__(self):
        announced = False
        while True:
            if not os.path.exists(os.path.join(LOCKS, "all")):
                for i in range(1, SLOTS + 1):
                    path = os.path.join(LOCKS, "build-%d" % i)
                    try:
                        os.mkdir(path)
                    except FileExistsError:
                        self._reclaim(path)
                        continue
                    with open(os.path.join(path, "owner"), "w", newline="\n") as f:
                        f.write(self.token + "\n")
                    self.path = path
                    print("build: slot %s" % path, flush=True)
                    return self
            if not announced:
                print("build: waiting for a build slot", flush=True)
                announced = True
            time.sleep(30)

    def __exit__(self, *exc):
        try:
            with open(os.path.join(self.path, "owner")) as f:
                mine = f.read().strip() == self.token
        except OSError:
            mine = False
        if mine:
            shutil.rmtree(self.path, ignore_errors=True)


def msvc_environment():
    """The x64 developer environment of the newest Visual Studio with the C++ tools (vcvars64.bat)."""
    # The installations' state files, as the reference app's tools/build.cpp reads them (no vswhere).
    vcvars, newest = None, ()
    for state in glob.glob(os.path.join(os.environ["ProgramData"], "Microsoft", "VisualStudio", "Packages",
                                        "_Instances", "*", "state.json")):
        with open(state, encoding="utf-8-sig") as f:
            info = json.load(f)
        path = os.path.join(info.get("installationPath", ""), "VC", "Auxiliary", "Build", "vcvars64.bat")
        version = tuple(int(x) for x in info.get("installationVersion", "0").split(".") if x.isdigit())
        if os.path.exists(path) and version > newest:
            vcvars, newest = path, version
    if not vcvars:
        sys.exit("build: no Visual Studio with the x64 C++ tools (vcvars64.bat)")
    out = subprocess.run('"%s" >nul && set' % vcvars, shell=True, capture_output=True, text=True, check=True).stdout
    env = {}
    for line in out.splitlines():
        name, sep, value = line.partition("=")
        if sep:
            env[name] = value
    return env


def configure(source, build, env, host, mode, jobs):
    mt = shutil.which("mt.exe", path=env.get("PATH"))
    if not mt:
        sys.exit("build: no mt.exe in the developer environment")
    link_options = LINK_OPTIONS
    if mode["lto"]:
        # The LTO backends at -O3, as the release; two links at a time, each with half the slot's threads.
        link_options += " /opt:lldlto=3 /opt:lldltojobs=%d" % max(1, jobs // 2)
    options = [
        "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded",
        "-DCMAKE_C_COMPILER=%s/clang-cl.exe" % host, "-DCMAKE_CXX_COMPILER=%s/clang-cl.exe" % host,
        "-DCMAKE_LINKER=%s/lld-link.exe" % host, "-DCMAKE_AR=%s/llvm-lib.exe" % host, "-DCMAKE_MT=%s" % mt,
        "-DLLVM_PARALLEL_LINK_JOBS=2", "-DLLVM_ENABLE_RPMALLOC=ON",
        "-DLLVM_ENABLE_PROJECTS=clang;lld", "-DLLVM_TARGETS_TO_BUILD=X86;AArch64",
        "-DLLVM_ENABLE_ASSERTIONS=OFF", "-DLLVM_INCLUDE_TESTS=OFF", "-DLLVM_INCLUDE_BENCHMARKS=OFF",
        "-DLLVM_INCLUDE_EXAMPLES=OFF", "-DLLVM_INCLUDE_DOCS=OFF", "-DCLANG_INCLUDE_TESTS=OFF",
        "-DCLANG_INCLUDE_DOCS=OFF", "-DCLANG_ENABLE_CIR=OFF", "-DCLANG_ENABLE_STATIC_ANALYZER=OFF",
        "-DCLANG_ENABLE_OBJC_REWRITER=OFF", "-DLLD_ENABLE_MACHO=OFF", "-DLLD_ENABLE_MINGW=OFF",
        "-DLLD_ENABLE_WASM=OFF", "-DLLVM_ENABLE_DIA_SDK=OFF", "-DLLVM_ENABLE_LIBXML2=OFF",
        "-DLLVM_ENABLE_ZLIB=OFF", "-DLLVM_ENABLE_ZSTD=OFF", "-DLLVM_PE_NO_UNWIND_TABLES=ON",
        "-DCMAKE_C_FLAGS_RELEASE=/O2 /Ob2 /clang:-O3 /DNDEBUG",
        "-DCMAKE_CXX_FLAGS_RELEASE=/O2 /Ob2 /clang:-O3 /DNDEBUG",
        "-DCMAKE_EXE_LINKER_FLAGS=%s" % link_options, "-DCMAKE_TRY_COMPILE_CONFIGURATION=Release",
    ]
    if mode["multicall"]:
        options.append("-DLLVM_TOOL_LLVM_DRIVER_BUILD=ON")
    if mode["lto"]:
        options.append("-DLLVM_ENABLE_LTO=%s" % mode["lto"].capitalize())
    if mode["profile"]:
        options.append("-DLLVM_PROFDATA_FILE=%s" % mode["profile"])
    if mode["instrument"]:
        options += ["-DLLVM_BUILD_INSTRUMENTED=IR",
                    "-DLLVM_PROFILE_DATA_DIR=%s" % os.path.join(os.path.dirname(build), "profiles")]
    env = dict(env, CFLAGS="/GS- %s %s" % (TARGET_OPTIONS, LLVM_OPTIONS),
               CXXFLAGS="/GS- %s %s" % (TARGET_OPTIONS, LLVM_OPTIONS))
    subprocess.run(["cmake", "-G", "Ninja", "-S", os.path.join(source, "llvm"), "-B", build] + options,
                   env=env, check=True)


def install(source, build, toolchain, env, multicall):
    if os.path.exists(toolchain):
        shutil.rmtree(toolchain)
    bin_dir = os.path.join(toolchain, "bin")
    os.makedirs(bin_dir)
    first = {}
    if multicall:
        # One zap.exe; every driver name is a hard link to it and picks its personality from its name.
        zap = os.path.join(bin_dir, "zap.exe")
        shutil.copy2(os.path.join(build, "bin", "llvm.exe"), zap)
        first = {built: zap for built in TOOLS.values()}
    for name, built in TOOLS.items():
        if built in first:
            os.link(first[built], os.path.join(bin_dir, name))
        else:
            first[built] = os.path.join(bin_dir, name)
            shutil.copy2(os.path.join(build, "bin", built), first[built])
    for component in HEADER_COMPONENTS:
        subprocess.run(["cmake", "--install", build, "--prefix", toolchain, "--component",
                        "%s-resource-headers" % component], env=env, check=True, stdout=subprocess.DEVNULL)
    shutil.copy2(os.path.join(source, "llvm", "LICENSE.TXT"), os.path.join(toolchain, "LICENSE.TXT"))
    for project in ("llvm", "clang", "lld"):
        os.makedirs(os.path.join(toolchain, "licenses", project))
        shutil.copy2(os.path.join(source, project, "LICENSE.TXT"), os.path.join(toolchain, "licenses", project))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("build_dir")
    parser.add_argument("--source", default=os.path.dirname(os.path.dirname(HERE)),
                        help="the Zap worktree (default: the one holding this script)")
    parser.add_argument("--host", default=BOOTSTRAP, help="the bin directory of the host clang-cl")
    parser.add_argument("--slot", default="ZapBuild", help="the name written into the slot's owner file")
    parser.add_argument("--no-slot", action="store_true")
    parser.add_argument("--jobs", type=int, default=SLOT_JOBS)
    parser.add_argument("--lto", choices=["thin", "full"], help="release mode: build with the host's LTO")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--profile", help="release mode: an instrumentation profile (.profdata) to optimise with")
    group.add_argument("--instrument", action="store_true",
                       help="build an instrumented toolchain that writes raw profiles to BUILD_DIR/profiles")
    parser.add_argument("--multicall", action="store_true",
                        help="build one zap.exe (LLVM_TOOL_LLVM_DRIVER_BUILD) and install the driver names as hard "
                             "links to it")
    parser.add_argument("--clean", action="store_true")
    parser.add_argument("--configure-only", action="store_true")
    args = parser.parse_args()

    source = os.path.abspath(args.source)
    build = os.path.join(os.path.abspath(args.build_dir), "build")
    toolchain = os.path.join(os.path.abspath(args.build_dir), "toolchain")
    if not os.path.exists(os.path.join(args.host, "clang-cl.exe")):
        sys.exit("build: no host clang-cl.exe in %s" % args.host)
    mode = {"lto": args.lto, "profile": os.path.abspath(args.profile) if args.profile else None,
            "instrument": args.instrument, "multicall": args.multicall}
    if mode["profile"] and not os.path.isfile(mode["profile"]):
        sys.exit("build: no profile %s" % mode["profile"])
    if mode["instrument"] and not glob.glob(os.path.join(args.host, "..", "lib", "clang", "*", "lib", "windows",
                                                         "clang_rt.profile*.lib")):
        sys.exit("build: the host in %s has no profile runtime (clang_rt.profile) for --instrument" % args.host)
    # A build directory keeps one mode: its objects (machine code, bitcode, instrumented) differ throughout.
    stamp = os.path.join(build, "zap-mode.json")
    if os.path.exists(build) and not args.clean:
        try:
            with open(stamp) as f:
                # A stamp from before --multicall existed describes a four-binary build.
                args.clean = dict({"multicall": False}, **json.load(f)) != mode
        except OSError:
            args.clean = any(mode.values())
    if args.clean and os.path.exists(build):
        shutil.rmtree(build)
    env = msvc_environment()
    start = time.monotonic()
    with _NoSlot() if args.no_slot else Slot(args.slot):
        taken = time.monotonic()
        if not os.path.exists(os.path.join(build, "build.ninja")):
            configure(source, build, env, args.host, mode, args.jobs)
            with open(stamp, "w", newline="\n") as f:
                json.dump(mode, f)
        configured = time.monotonic()
        if args.configure_only:
            return 0
        targets = ["llvm-driver"] if args.multicall else TARGETS
        if subprocess.run(["ninja", "-C", build, "-j", str(args.jobs)] + targets, env=env).returncode:
            print("build: ninja failed", file=sys.stderr)
            return 1
        built = time.monotonic()
    install(source, build, toolchain, env, args.multicall)
    installed = time.monotonic()
    # Phase 2 rule 1: the import tables name only ntdll, kernel32 and kernelbase, and the processes load nothing else.
    bin_dir = os.path.join(toolchain, "bin")
    for check in ("audit_imports.py", "check_loads.py"):
        if subprocess.run([sys.executable, os.path.join(HERE, check), bin_dir]).returncode:
            print("build: %s failed" % check, file=sys.stderr)
            return 1
    print("build: %s (slot wait %.0f s, configure %.0f s, ninja %.0f s, install %.0f s, checks %.0f s)" %
          (toolchain, taken - start, configured - taken, built - configured, installed - built,
           time.monotonic() - installed))
    return 0


class _NoSlot:
    def __enter__(self):
        return self

    def __exit__(self, *exc):
        pass


if __name__ == "__main__":
    sys.exit(main())
