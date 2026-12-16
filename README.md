<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset=".github/assets/zap-header-dark.svg">
    <img alt="Zap" src=".github/assets/zap-header-light.svg" width="440" height="128">
  </picture>
</p>

<h3 align="center">LLVM, without the parts you don't ship. A lean, fast C and C++ toolchain.</h3>

<p align="center">clang, lld and the build tool for x86-64 and AArch64, on Windows and Linux, in half the size.</p>

<p align="center">
  <a href="https://github.com/maj113/zap/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/maj113/zap?style=flat&label=release&labelColor=0d1117&color=ff7a1a"></a>&nbsp;
  <a href="https://github.com/maj113/zap/actions/workflows/zap-release.yml"><img alt="Release build" src="https://img.shields.io/github/actions/workflow/status/maj113/zap/zap-release.yml?style=flat&label=release%20build&labelColor=0d1117"></a>&nbsp;
  <a href="#install"><img alt="Hosts: Windows x64 · Linux x64" src="https://img.shields.io/badge/hosts-Windows%20x64%20%C2%B7%20Linux%20x64-1f2430?style=flat&labelColor=0d1117"></a>&nbsp;
  <a href="#targets"><img alt="Targets: x86-64 · AArch64" src="https://img.shields.io/badge/targets-x86--64%20%C2%B7%20AArch64-1f2430?style=flat&labelColor=0d1117"></a>&nbsp;
  <a href="#license"><img alt="License: Apache-2.0 WITH LLVM-exception" src="https://img.shields.io/badge/license-Apache--2.0%20WITH%20LLVM--exception-1f2430?style=flat&labelColor=0d1117"></a>
</p>

<p align="center">
  <a href="#install">Install</a> &nbsp;·&nbsp;
  <a href="#quick-start">Quick start</a> &nbsp;·&nbsp;
  <a href="#why-zap">Why Zap?</a> &nbsp;·&nbsp;
  <a href="#numbers">Numbers</a> &nbsp;·&nbsp;
  <a href="#whats-different">What's different</a> &nbsp;·&nbsp;
  <a href="#building-zap">Building Zap</a>
</p>

Zap is still LLVM: the same clang and lld, forked from LLVM 24, with the same diagnostics, the same command lines
and LLVM's code generation (plus a few measured improvements). What it drops is everything a C and C++ toolchain for
x86-64 and AArch64 never runs: 30-year-old architectures, GPU and scripting-language back ends, the JIT, the tool
zoo, the test suites and the build system that carry them. What is left is 2.8 million lines instead of 51 million,
so the common code (the optimizer, the code generator, the front end) is small enough to read, change and rebuild in
minutes, without keeping a dozen dead targets compiling. That makes Zap a place to experiment on the parts every C
and C++ user actually runs.

The other half of the work is speed. The tools start in a few milliseconds, carry no C runtime, import two
Windows DLLs, and run compiles in resident worker processes; the release is built with LTO and a profile of real
builds. LLVM is the donor, not the authority: Zap keeps no LLVM API, ABI, IR or bitcode compatibility, and takes
upstream fixes by porting them.

## Install

Every release has one archive per host and a SHA-256 file for each:

| Host | Archive | Needs |
|---|---|---|
| Windows 10/11 x64 | `zap-x86_64-windows.zip` | nothing beyond Windows: the tools import only `kernel32` and `ntdll` |
| Linux x86-64 | `zap-x86_64-linux.tar.xz` | `libc.so.6`, glibc 2.34 or newer (no libstdc++, libz or libtinfo) |

**Windows (PowerShell):**

```powershell
$v = (irm https://api.github.com/repos/maj113/zap/releases/latest).tag_name
curl.exe -LO "https://github.com/maj113/zap/releases/download/$v/zap-x86_64-windows.zip"
curl.exe -LO "https://github.com/maj113/zap/releases/download/$v/zap-x86_64-windows.zip.sha256"
if ((Get-FileHash zap-x86_64-windows.zip).Hash -ne (Get-Content -Raw zap-x86_64-windows.zip.sha256).Trim()) { throw 'bad download' }
Expand-Archive zap-x86_64-windows.zip $env:LOCALAPPDATA\zap
$bin = "$env:LOCALAPPDATA\zap\bin"
New-Item -ItemType HardLink -Path $bin\clang++.exe -Target $bin\clang.exe | Out-Null
New-Item -ItemType HardLink -Path $bin\ld.lld.exe -Target $bin\lld-link.exe | Out-Null
New-Item -ItemType HardLink -Path $bin\ld64.lld.exe -Target $bin\lld-link.exe | Out-Null
$env:Path = "$bin;$env:Path"
```

**Linux:**

```sh
v=$(curl -fsSL https://api.github.com/repos/maj113/zap/releases/latest | sed -n 's/.*"tag_name": "\(.*\)".*/\1/p')
curl -fLO "https://github.com/maj113/zap/releases/download/$v/zap-x86_64-linux.tar.xz"
curl -fLO "https://github.com/maj113/zap/releases/download/$v/zap-x86_64-linux.tar.xz.sha256"
echo "$(cat zap-x86_64-linux.tar.xz.sha256)  zap-x86_64-linux.tar.xz" | sha256sum -c -
mkdir -p ~/.local/zap && tar -xJf zap-x86_64-linux.tar.xz -C ~/.local/zap
export PATH="$HOME/.local/zap/bin:$PATH"
```

The archive holds `bin/` (`clang`, `clang++`, `lld-link`, `ld.lld`, `ld64.lld`, `llvm-ar`, `llvm-profdata` and
`zap-build`), clang's resource headers and the licences. Each image is in it once: `clang++` is `clang` and `ld.lld`
and `ld64.lld` are `lld-link` under another name. The Linux archive has them as symbolic links; the Windows zip cannot
hold links, so the three `New-Item` lines above make them as hard links. Zap brings no C library and no C++ standard
library: it compiles against the ones you have (the Windows SDK and MSVC's STL on Windows; glibc or musl and libstdc++
or libc++ on Linux), or against none, for freestanding code.

## Quick start

```sh
clang -O2 -c hello.c
clang++ -std=c++23 -O2 -flto -c app.cpp             # LTO object (full LTO, code generation on every core)
ld.lld app.o -o app ...                             # ELF; lld-link for COFF, ld64.lld for Mach-O
clang++ --target=aarch64-linux-gnu -O2 -c kernel.cpp
```

`lld-link` takes GNU-style options (`--entry=main`, `--subsystem=console`, `-o out.exe`), like the other two linkers.

**zap-build**, the build tool every release ships, builds a project from plain-text rules with no configure step. It
keeps clang resident in a pool of compile workers and feeds it jobs, so a 1,300-file build starts about a hundred
processes instead of 1,300, and it knows Zap's precompiled headers, LTO and PGO modes. Zap builds itself with it:

```sh
zap-build --out build --jobs 8        # builds the project whose rules are in ./rules
zap-build --format                    # the newest rules format this zap-build reads
```

## Why Zap?

- **Half the size, two imports.** `clang.exe` is 50 MB and `lld.exe` 35 MB, against 98.5 MB and 63.8 MB for the
  LLVM 24 build it forked from. On Windows every tool imports `kernel32` and `ntdll` and nothing else: no C
  runtime, no `advapi32`, no COM. On Linux they need `libc.so.6` alone, from glibc 2.34 on.
- **Fast where builds spend their time.** The release toolchain is built with ThinLTO and a profile of real
  compiles (PGO). A full build of a 1,300-file C++23 project takes **27% fewer cycles** and **41% less wall time**
  than with the LLVM it forked from, with byte-identical output.
- **Starts in a blink.** `clang --version` takes 4.2× fewer cycles, a trivial `lld-link` 3.5× fewer, with a third to
  a half of the memory.
- **Parallel LTO that stays deterministic.** Full-LTO code generation runs on every core and still writes the
  same bytes as a serial link; the big links of the benchmark below finish 24–34% sooner.
- **Precompiled headers that pay.** A PCH instantiates its templates once at build time, and a PCH user resolves the
  headers inside it without touching the disk.
- **Small codebase, fast to hack on.** About 2.8 million lines in 4,300 files, down from 51 million in 190,000 at
  the fork point. No CMake and no configure step: `zap-build` builds the whole toolchain from plain rules files,
  incrementally, with the same compile workers it ships. The code is being moved off the STL onto arenas, counted
  arrays and flat tables.
- **Checked against LLVM, not just tested.** Every change is gated on byte-identical output for a large C++23
  application on three targets, a smoke suite across COFF, ELF and Mach-O, and a differential test: 8,000 random
  programs at -O0/-O2/-Oz, with and without LTO, on x86-64 and AArch64, agree with the LLVM toolchain Zap forked from.

## Numbers

Measured on a Windows 11 x64 workstation, Zap's release toolchain against the LLVM 24 toolchain Zap forked from,
both release builds. Cycles are summed over every process of the job; each figure is the median of alternating runs.

| Workload | LLVM | Zap | Change |
|---|---:|---:|---:|
| Full build, 1,300-file C++23 app (Windows target): cycles | 844 G | 619 G | **−26.6%** |
| same: wall time | 131 s | 92 s | **−41%** |
| same: processes started | 1,337 | 97 | |
| Full build, same app for AArch64 Android: cycles | 945 G | 774 G | **−18.0%** |
| Full-LTO link, 8 threads: wall time | 36.0 s | 23.6 s | **−34%** |
| `clang --version`: cycles | 95 M | 22 M | **4.2× fewer** |
| `clang -c empty.c`: cycles | 140 M | 52 M | **2.7× fewer** |
| Trivial `lld-link`: peak commit | 78 MB | 16 MB | **−80%** |
| `clang.exe` | 98.5 MB | 50.0 MB | **−49%** |
| `lld.exe` | 63.8 MB | 34.9 MB | **−45%** |

The outputs of the two toolchains are byte-identical for that app on all its targets, and every change to Zap is
checked against it before it lands.

## Targets

| | x86-64 | AArch64 |
|---|---|---|
| **PE/COFF** (Windows) | yes | yes |
| **ELF** (Linux, Android, BSD) | yes | yes |
| **Mach-O** (macOS, iOS) | yes | yes |

Zap runs on Windows x64 and Linux x86-64 and cross-compiles to every cell of the table. x86-64 keeps SSE through
AVX-512 and APX; AArch64 keeps NEON, SVE and SVE2.

## What's different

Zap is a C and C++ compiler. Everything that is not on that path is gone:

- **Languages:** C and C++ (through C++26 drafts as clang supports them). No Objective-C, OpenCL, CUDA, HIP, SYCL or
  HLSL; no matrix types.
- **Architectures:** x86-64 and AArch64 only. No 32-bit x86 or Arm, no GPUs, no RISC-V, WebAssembly or the others.
- **Tools:** `clang`, `lld`, `llvm-ar`, `llvm-profdata`, `zap-build`. No JIT, no `llvm-objdump`, `opt`, `llc` or the
  rest of LLVM's tool zoo, no clang-tidy or clangd.
- **Removed in the compiler:** GlobalISel, the alternative SelectionDAG schedulers, chained PCH, the virtual file
  system and header maps, garbage-collection statepoints, SME and AMX, z/OS.
- **Kept on purpose:** the machine verifier, retpolines and return thunks, speculative load hardening,
  `-Wthread-safety`, coroutines, blocks, lld linker scripts, debug info for all three formats (DWARF and CodeView).
- **Changed defaults:** `lld-link` uses GNU-style options; precompiled headers instantiate templates at build time;
  `ld.lld` writes only `.gnu.hash`; constant folding uses correctly rounded in-tree math, so results never depend on
  the host's C library.

[`ZAP.md`](ZAP.md) lists every directory Zap keeps and why.

## Building Zap

Zap builds itself: the build scripts fetch the Zap release that `utils/zap/build/toolchain.json` pins and start its
build tool; there is no CMake or configure step. Starting from a stock LLVM instead (`ZAP_LLVM_BIN`) takes two stages;
[`ZAP.md`](ZAP.md) describes them.

```sh
utils/zap/build/build.cmd --out ../zap-build --jobs 8     # Windows (Visual Studio's STL and the Windows SDK)
sh utils/zap/build/build.sh --out ../zap-build --jobs 8   # Linux (libstdc++ or libc++ headers)
```

The toolchain lands in `../zap-build/toolchain`. `--option lto_full` is the release mode (full LTO, -O3 back ends);
`utils/zap/build/pgo.py` adds the profile the releases are built with. `python utils/zap/smoke/smoke.py` checks a
toolchain.

## License

Zap is LLVM, and like LLVM it is under the Apache License v2.0 with LLVM Exceptions. See [`LICENSE.TXT`](LICENSE.TXT)
and the licences under `llvm/`, `clang/`, `lld/` and `compiler-rt/`.
