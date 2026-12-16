# Zap

Zap is a performance-first hard fork of LLVM: a C and C++ toolchain for x86-64 and AArch64 on PE/COFF,
ELF and Mach-O (Windows and Linux first, Darwin kept). LLVM is the donor, not the authority: no LLVM
API, ABI, IR or bitcode compatibility is kept. This file is the retention whitelist: every directory
and library that stays has a line saying why. Anything not listed here is to be deleted.

Source: the llvm-pe fork at toolchain-2026.12.09.1 (8473b96175), including its own patches.
Phase 1 (static elimination) is complete. Zap builds (zap/build, see `android/ZapBuild.md`), and
the reference builds made with it are byte-identical to the same builds with toolchain-2026.12.09.1. The build
needed no deleted file back: the fixes were missing includes, leftover uses of deleted targets and
features, two CMake export remnants, an i386 cut that dropped one line too many in lld ELF, and link-time
dead stripping for full LTO, rebuilt without the summary index.

Zap's host compiler is clang only, on Windows (clang-cl with MSVC's STL) and on Linux (clang++ with
libstdc++ or libc++): the base layer is written on clang's type-trait builtins (`__is_integral`,
`__is_same`, `__remove_cvref`, ...), which GCC does not provide. No GCC or MSVC cl build is kept.

## Checks

- `python utils/zap/closure.py [--owner SLICE] [--rev REV] [--all]`: the include and reference
  closure. It reports every `#include`, TableGen `include`, CMake path, module, command, target,
  library and LLVM component reference, and every pass initializer, pass-registry class, target
  initializer or lld driver registration that the fork's first commit (the repository's root) could
  resolve and the checked tree cannot. Output is grouped by owning slice; exit status 1 if anything
  dangles. zap/main reports 0 over 5,087 files.
- `python utils/zap/size.py REV...`: files and lines per directory, as a Markdown table.
- `utils/zap/build/build.cmd --out BUILD_DIR [--jobs N]` (Linux: `build.sh`): builds Zap with the
  build tool `utils/zap/build/build.cpp` and the rules in `utils/zap/build/rules` (no configure step)
  into `BUILD_DIR/toolchain`, with `bin/zap-build`, the tool compiled by the new clang (Windows: also
  `bin/zap-build-linux`, its Linux build, which runs a Linux `-Test`'s cases in WSL), and on Windows
  the import and load checks. Zap builds itself: the bootstrap is the Zap release that
  `toolchain.json` pins (`repository`, `tag`, and each host's `asset` and `sha256`), which the
  launchers fetch into `%LOCALAPPDATA%\Zap-toolchain\TAG` (Linux:
  `${ZAP_TOOLCHAIN_CACHE:-${XDG_CACHE_HOME:-~/.cache}/zap-toolchain}/TAG`) when it is missing, and whose
  `bin/zap-build` starts the build; `ZAP_LLVM_BIN` names another toolchain. Take a build slot first and
  pass its jobs (`--jobs 5`).
  `--option lto_full` is the release mode (full LTO, -O3 back ends, the code generation on
  `ZAP_LTO_THREADS` threads, default 4; on Linux also no stack protector and stripped images).
- Bootstrapping from a stock LLVM (no Zap release at hand): an LLVM release's clang, lld and llvm-ar
  build the default mode, then that toolchain builds Zap as the release does.
  Windows: `set ZAP_LLVM_BIN=C:\LLVM\bin` and `build.cmd --out C:\zap-stage1 --option stock`
  (`stock`: no fork code generation options; a stock lld-link and llvm-lib take MSVC's options),
  then `set ZAP_LLVM_BIN=C:\zap-stage1\toolchain\bin` and `build.cmd --out C:\zap-build` with any
  mode (`pgo.py` too). Linux: the same with `ZAP_LLVM_BIN=/usr/lib/llvm-N/bin build.sh --out
  ~/zap-stage1` (no option), then `ZAP_LLVM_BIN=~/zap-stage1/toolchain/bin`.
- `.github/workflows/zap-release.yml`: a `zap-*` tag (only Main tags) builds both toolchains in the
  release mode with PGO (`utils/zap/build/pgo.py`, trained on this checkout) and publishes
  `zap-x86_64-windows.zip` and `zap-x86_64-linux.tar.xz`; `bin/zap-build --format` must read the
  checkout's rules format. The launchers fetch the bootstrap; the workflow caches it under the pin's
  hash.
- `bin/zap-build` is a product of its own: any project builds with it. Its launcher (a script of the
  project) fetches a pinned Zap release into the project's toolchain cache and runs `zap-build
  --checkout CHECKOUT --pin PIN [OPTION]... [TARGET]...`; the project's `rules/build.txt` holds the
  rules (`build.cpp`'s head comment lists the statements) and names the project (`project NAME`, with
  `format N` first), from which the tool derives the build directory (`../NAME-build/Release`; Linux
  `$NAME_LINUX_BUILD`, else `~/name-build`), the toolchain cache (`%LOCALAPPDATA%\NAME-toolchain`;
  Linux `$NAME_TOOLCHAIN_CACHE`, else `~/.cache/name-toolchain`), the LLVM override `NAME_LLVM_BIN`,
  the locks, the test entry symbols (`name_test_start`, `name_test_main`, `name_program_entry`,
  `name_test_bundle_entry`, `NAME_TEST_ENTRY`) and the build identity marker. `ZAP_POOL=0` turns the
  compile workers off.
- `python utils/zap/smoke/smoke.py --toolchain DIR`: builds and runs small C and C++ programs for
  x86-64 and AArch64 as COFF, ELF and Mach-O and compares them with `golden.txt`.
- `python utils/zap/release_check.py --tree DIR --profile FILE`: the release mode between releases
  (the gate builds only the default mode). It builds `pgo.py --profile` with
  `--option lto_full` incrementally in the persistent DIR, then runs the import audit, the load
  check and the smoke suite on the result. Run it every few waves.

## Size

| Tree | Files | Lines |
|---|---:|---:|
| Fork point 8473b96175 | 190,253 | 51,453,930 |
| After the project removal 136f6a942c | 140,107 | 43,100,915 |
| zap/main after Phase 1 | 5,193 | 3,758,050 |
| zap/main at pass 2 wave 29 (401a74d1ca) | 4,173 | 2,912,017 |
| zap/main at pass 2 wave 41 (1080c38e4d) | 4,339 | 2,841,635 |
| zap/main at pass 2 wave 73 (0008ab94c1) | 4,331 | 2,837,058 |
| zap/main at pass 2 wave 98 (d6a2d54735) | 4,294 | 2,802,594 |

At wave 98: llvm 2,460 files / 1,724,083 lines, clang 1,015 / 924,805, lld 184 / 76,996, compiler-rt 261 /
18,917, everything else 374 / 57,793 (with the LLVM libc headers of Zap's correctly rounded math and
utils/zap). At wave 73: llvm 2,493 / 1,756,173, clang 1,016 / 926,478, lld 184 / 77,372, everything else
377 / 58,118. At wave 41: llvm 2,518 / 1,768,384, clang 1,020 / 935,855, lld 182 / 76,718, everything else
358 / 41,761. Shipped sizes at wave 41 (later waves in the table below):
clang 51,823,104, lld 35,794,944, llvm-ar 7,215,104, llvm-profdata 609,792 bytes (wave 29: 54,479,872 /
36,947,968 / 7,868,416 / 709,632; Phase 1: 72,975,360 / 44,806,656 / 12,718,592 / 1,171,456).

Shipped sizes per wave since then (bytes; every wave passed build, closure, smoke, identity 3 of 3 and, from wave
43, the assertions check):

| Wave | zap/main | clang | lld-link | llvm-ar | llvm-profdata | Main change |
|---|---|---:|---:|---:|---:|---|
| 45 | bb9f3c2c2e | 50,943,488 | 34,933,760 | 6,532,096 | 606,720 | generated tables narrowed (−750 KB) |
| 48 | 1a05d867d5 | 50,763,776 | 34,915,328 | 6,532,096 | 606,720 | matrix types, ld64.lld for Mach-O |
| 51 | 77feabb78a | 50,724,864 | 34,898,944 | 6,515,712 | 594,944 | the VFS layer removed |
| 53 | 9f83cce11c | 50,732,032 | 34,904,064 | 6,512,128 | 594,944 | parallel-LTO races fixed |
| 56 | 9316e71ed3 | 50,730,496 | 34,900,480 | 6,512,640 | 594,944 | out-of-order LTO scheduling |
| 58 | 1771c6dd0b | 50,662,400 | 34,842,112 | 6,476,288 | 594,944 | GlobalISel opcodes removed |
| 60 | a35da0abb4 | 50,659,840 | 34,861,568 | 6,476,288 | 594,944 | lld-link merges manifests itself |
| 62 | 77b1385665 | 50,618,368 | 34,812,416 | 6,471,168 | 594,432 | SelectionDAG schedulers but source order removed |
| 63 | 64e63b2928 | 50,551,808 | 34,765,824 | 6,471,168 | 594,432 | chained PCH refused; unused DWARF queries removed |
| 64 | b4994ffb09 | 50,537,984 | 34,754,048 | 6,459,904 | 594,432 | release-mode TLS fix; driver STL-less |
| 67 | a547801521 | 50,499,584 | 34,733,568 | 6,460,416 | 593,920 | TableGen record layer, FoldingSet hashes |
| 69 | 7dddae65dc | 50,496,000 | 34,731,520 | 6,460,416 | 593,920 | smaller AST nodes (PCH format 60) |
| 84 | 9641ba77f6 | 50,304,512 | 34,561,024 | 6,418,944 | 593,920 | ppc_fp128 removed; option values as views |
| 87 | 4a6a7072e9 | 50,279,936 | 34,537,472 | 6,416,896 | 593,920 | ObjC ARC IR and deopt/guard intrinsics removed |
| 95 | 0716a14fe9 | 50,278,912 | 34,537,472 | 6,417,408 | 593,920 | PCH using-shadow records fixed (PCH format 62) |
| 98 | d6a2d54735 | 50,278,912 | 34,537,472 | 6,417,408 | 593,920 | static trims of host-OS and compiler branches |

Per project (fork point → zap/main after Phase 1):

| Project | Files before | Lines before | Files after | Lines after |
|---|---:|---:|---:|---:|
| llvm | 84,266 | 30,904,098 | 3,215 | 2,202,452 |
| clang | 36,384 | 7,962,724 | 1,465 | 1,443,411 |
| lld | 4,215 | 362,163 | 196 | 83,212 |
| compiler-rt | 5,063 | 686,027 | 287 | 26,127 |
| top level, cmake, runtimes, third-party, utils | 1,039 | 341,398 | 30 | 2,848 |
| libc, mlir, libcxx, libcxxabi, libunwind, lldb, clang-tools-extra, flang, flang-rt, polly, bolt, openmp, offload, libclc, orc-rt, libsycl, llvm-libgcc, cross-project-tests, .github, .ci | 59,286 | 11,197,520 | 0 | 0 |

Retained source directories (fork point → zap/main; tests, docs and the like are 0 afterwards):

| Directory | Files before | Lines before | Files after | Lines after |
|---|---:|---:|---:|---:|
| llvm/lib/Target | 2,815 | 2,003,432 | 364 | 526,692 |
| llvm/include/llvm | 2,363 | 666,953 | 1,372 | 452,025 |
| llvm/lib/Transforms | 400 | 467,762 | 246 | 330,431 |
| clang/lib/Sema | 98 | 344,026 | 83 | 336,357 |
| llvm/lib/CodeGen | 373 | 399,060 | 281 | 317,183 |
| clang/include/clang | 993 | 433,702 | 561 | 315,907 |
| clang/lib/AST | 160 | 203,900 | 158 | 203,742 |
| clang/lib/CodeGen | 151 | 215,585 | 114 | 189,135 |
| llvm/lib/Support | 243 | 141,045 | 206 | 131,653 |
| clang/lib/Headers | 304 | 198,494 | 255 | 125,690 |
| llvm/lib/Analysis | 137 | 112,674 | 86 | 96,062 |
| llvm/lib/IR | 94 | 84,874 | 88 | 81,393 |
| llvm/utils/TableGen | 147 | 82,675 | 109 | 62,057 |
| clang/lib/Parse | 20 | 50,599 | 20 | 50,491 |
| llvm/lib/MC | 100 | 54,033 | 69 | 43,765 |
| clang/lib/Serialization | 22 | 43,688 | 22 | 43,629 |
| clang/lib/Driver | 142 | 70,283 | 35 | 34,440 |
| lld/ELF (with Arch) | 72 | 52,910 | 55 | 34,833 |
| clang/lib/Lex | 29 | 32,511 | 29 | 32,511 |
| llvm/lib/DebugInfo | 246 | 66,579 | 101 | 25,366 |
| clang/lib/Frontend | 43 | 40,812 | 30 | 24,467 |
| lld/MachO (with Arch) | 63 | 24,867 | 63 | 24,774 |
| clang/lib/Analysis | 85 | 45,529 | 31 | 22,531 |
| llvm/lib/Frontend | 29 | 23,174 | 26 | 21,084 |
| clang/utils/TableGen | 28 | 24,936 | 22 | 21,054 |
| clang/lib/Basic | 103 | 35,908 | 54 | 20,605 |
| lld/COFF | 40 | 22,463 | 38 | 20,331 |
| llvm/lib/Object | 40 | 27,611 | 28 | 17,609 |
| llvm/lib/Bitcode | 21 | 21,553 | 20 | 17,199 |
| compiler-rt/lib/builtins | 554 | 43,937 | 245 | 16,943 |
| llvm/include/llvm-c | 32 | 13,296 | 30 | 12,971 |
| llvm/lib/TableGen | 17 | 11,929 | 17 | 11,929 |
| clang/include/clang-c | 13 | 9,074 | 9 | 8,185 |
| clang/lib/APINotes | 7 | 6,886 | 7 | 6,886 |
| llvm/lib/TargetParser | 22 | 12,085 | 10 | 5,964 |
| llvm/lib/Demangle | 7 | 5,939 | 7 | 5,939 |
| llvm/lib/TextAPI | 20 | 5,072 | 20 | 5,072 |
| compiler-rt/lib/profile | 31 | 9,038 | 22 | 4,980 |
| llvm/lib/ProfileData | 27 | 18,005 | 7 | 4,713 |
| llvm/tools (llvm-ar, llvm-profdata, llvm-driver) | 730 | 187,726 | 7 | 3,103 |
| llvm/lib/Remarks | 14 | 2,552 | 14 | 2,552 |
| clang/lib/CodeGenUtils | 13 | 2,526 | 13 | 2,526 |
| llvm/lib/Linker | 4 | 2,389 | 4 | 2,389 |
| clang/lib/Edit | 4 | 2,084 | 4 | 2,084 |
| llvm/lib/BinaryFormat | 15 | 4,184 | 8 | 2,021 |
| llvm/lib/Passes | 12 | 10,459 | 9 | 1,955 |
| clang/tools/driver | 6 | 2,050 | 5 | 1,683 |
| llvm/lib/Option | 6 | 1,669 | 6 | 1,669 |
| lld/include, lld/Common, lld/tools, lld/cmake | 40 | 3,310 | 34 | 2,778 |
| llvm/lib/LTO | 7 | 6,145 | 3 | 1,018 |
| llvm/cmake (all) | 55 | 12,684 | 39 | 9,839 |
| other retained llvm/lib libraries (WindowsDriver, WindowsManifest, Bitstream, IRReader, CodeGenTypes, IRPrinter; ToolDrivers deleted in pass 2) | 21 | 3,509 | 18 | 2,997 |

Every removed library of llvm/lib: ExecutionEngine (203 files / 66,494 lines), ABI, DWARFLinker, ObjectYAML,
AsmParser, ObjCopy, CAS, MCA, SandboxIR, FileCheck, XRay, FuzzMutate, CGData, DWP, InterfaceStub,
HTTP, DTLTO, Debuginfod, LineEditor, Testing, Plugins, Telemetry, Extensions, Fuzzer.

## Retained tree

### Top level and build (ZapCore)

| Path | Why |
|---|---|
| `LICENSE.TXT`, `llvm/LICENSE.TXT`, `llvm/CREDITS.TXT`, `clang/LICENSE.TXT`, `lld/LICENSE.TXT`, `compiler-rt/LICENSE.TXT`, `compiler-rt/CREDITS.TXT`, `third-party/siphash/LICENSE.txt` | Licences and notices of the retained code. |
| `README.md`, `ZAP.md` | What Zap is; this whitelist. |
| `.clang-format`, `.clang-tidy`, `.gitattributes`, `.gitignore`, `.clang-format-ignore` | Formatting and checkout settings for the retained sources. |
| `third-party/siphash` | SipHash for `llvm/Support/SipHash` (pointer-authentication discriminators, stable hashes). |
| `utils/zap` | `closure.py`, `size.py`, the checks `audit_imports.py`, `check_loads.py`, `assert_check.py` and `check_forwarded_opts.py`, the smoke suite, the differential test and `release_check.py` (the release mode, audited and smoke-tested). |
| `utils/zap/build` | The build: the build tool (`build.cpp`, a release's `bin/zap-build`, and the freestanding headers of `include/zap` it includes), its launchers, the bootstrap pin, the rules (libraries, tools, TableGen tables, precompiled headers, the toolchain) and `config/`, the headers CMake's configure wrote for a Windows and a Linux host. No configure step. |
| `llvm/tools/llvm-ar` | The archiver, one syntax for every format: symbol tables for bitcode archives (full LTO), COFF archives by the inputs' kind or `--format=coff`, COFF import libraries from a `.def` (`--def`, `--machine`). The reference builds run it for every static and import library. The ranlib, lib and dlltool modes are gone. |
| `llvm/tools/llvm-profdata` | Merges `.profraw` into `.profdata` for PGO (Zap's own optimised build). Only `merge` of instrumentation profiles (`-o`/`--output`, `--sparse`, inputs, `@` response files) with a hand-written argv parser; `show`, `overlap` and `order` are deleted (profile checks use the pinned toolchain's llvm-profdata). |
| `llvm/tools/llvm-driver` | Optional multicall binary (`build.cmd --option multicall`) that links clang, lld and llvm-ar into one executable: the starting point for Phase 4's single toolchain binary. |
| `llvm/utils/TableGen` | `llvm-tblgen` and `llvm-min-tblgen`: generate the target, intrinsic and option tables at build time. Stays until Phase 2 decides on pre-generated tables. Emitters of deleted targets and features are gone. |
| `clang/utils/TableGen` | `clang-tblgen`: generates clang's attribute, diagnostic, builtin and option tables (ZapClang kept it for the same reason). |

### llvm/lib and llvm/include/llvm libraries owned by ZapCore

| Library | Why |
|---|---|
| `ADT` | Core containers and algorithms used everywhere. Unused headers deleted (DeltaAlgorithm, DynamicAPInt, ConcurrentHashtable, IntervalTree, TrieRawHashMap, RewriteRope/Buffer, ...). |
| `Support` | Platform layer and utilities (see the Support section). |
| `Demangle` | Symbol demangling in lld diagnostics and maps, DebugInfo, clang diagnostics. |
| `Option` | Command-line option tables of the clang and lld drivers. |
| `TableGen` | The TableGen library behind `llvm-tblgen` and `clang-tblgen`. |
| `BinaryFormat` (`Dwarf`, `Magic`, `COFF`, `ELF` with x86-64/i386/AArch64 relocations, `MachO`, `SFrame`, `Swift`) | Format constants for emission and file-type detection (ZapTargets cut the target-specific parts). Swift stays for Mach-O reflection sections (Phase 2); DXContainer is deleted. |
| `Frontend/Driver` | `CodeGenOptions` helpers shared by clang's backend setup. |
| `Frontend/Debug` | Debug-info option enums shared by the clang driver and frontend. |
| `TextAPI` | Darwin `.tbd` stubs read by lld MachO. |
| `WindowsDriver` | MSVC and Windows SDK discovery for the clang driver and lld-link. |
| `WindowsManifest` | Manifest merging in lld-link (`/manifest:embed`). |
| `WindowsResource` (headers) | `.res` to COFF conversion in lld-link. |
| `ABI` | The ABI lowering library used by clang CodeGen (X86 and AArch64 only). |

### Support

Support keeps the platform layer (`Path`, `Process`, `Program`, `Memory`, `Signals`, `Threading`,
`Unix/` and `Windows/`), the numeric core (`APInt`, `APFloat`, `APFixedPoint`,
`APSInt`, `KnownBits`, `KnownFPClass`, `DivisionByConstantInfo`, `ScaledNumber`, `BlockFrequency`,
`BranchProbability`, `InstructionCost`), memory and containers (`Allocator`, `MemAlloc`,
`StringMap`, `SmallVector`, `SmallPtrSet`, `DenseMap`, `FoldingSet`, `IntEqClasses`,
`IntervalMap`, `StringSaver`), text and streams (`raw_ostream`, `FormattedStream`,
`FormatVariadic`, `NativeFormatting`, `Twine`, `StringRef`, `StringExtras`, `ConvertUTF`,
`Unicode*`, `Regex` and the regex engine, `GlobPattern`, `SpecialCaseList`, `SourceMgr`,
`WithColor`, `ScopedPrinter`, `LineIterator`), files and buffers (`MemoryBuffer`,
`FileOutputBuffer`, `ToolOutputFile`, `VirtualOutput*`, `TarWriter` for `--reproduce`), hashing
and checksums (`xxhash`, `BLAKE3` for lld build IDs and CodeView type
hashes, `SHA1`, `SHA256`, `MD5`, `CRC`, `DJB`, `SipHash`), binary readers and writers
(`DataExtractor`, `BinaryStream*`, `LEB128`), parallelism (`Parallel`, `ThreadPool`,
`RWMutex`), crash and error handling (`Error`, `ErrorHandling`,
`CrashRecoveryContext`, `PrettyStackTrace`, `Signals`, `Watchdog`, `BuryPointer`), target and
format helpers that the two targets and three formats use (`AArch64AttributeParser`,
`AArch64BuildAttributes`, `ELFAttributes`, `ELFAttrParserExtended`,
`Win64EH`), the driver glue (`CommandLine`, `InitLLVM`, `Driver`,
`PGOOptions`, `OptionStrCmp`, `VersionTuple`, `Chrono`, `Locale`, `Base64`, `JSON` for SARIF and
Darwin SDK settings, `YAMLParser`/`YAMLTraits` for TextAPI, APINotes and clang multilib), the tool
infrastructure that the retained passes still call (`Debug`, `ManagedStatic`), and allocator
options (`rpmalloc`). Pass 2 deleted `Timer`, `TimeProfiler`, `Signposts`, `Statistic`,
`DebugCounter`, `GraphWriter`/`DOTGraphTraits`, `DXILABI`, `DynamicLibrary`, `FileCollector`,
`Compression`, `Jobserver`, the `VirtualFileSystem` layer, `LockFileManager`/`AdvisoryLock`/
`ExponentialBackoff`, `ImmutableList`, `Uniformity` and the never-adopted `TextInterner`.
A Support header stays only while a retained file outside Support names it;
`android/zapcore_support.py` recomputes the dead set (it is empty on zap/main).

Removed from Support and ADT in Phase 1: libc (APFloat's `exp`), Mustache, PluginLoader,
SourceMgrDiagnosticVerifier, SystemUtils, raw_socket_stream, raw_sha1_ostream, raw_os_ostream,
HashingOutputBackend, ErrorExtras, MSVCErrorWorkarounds, CachePruning and the LTO file cache, the
attribute and metadata support of deleted targets (ARM attribute parser, ARM EHABI/WinEH, AMDGPU,
AMDHSA, CSKY, Hexagon, MIPS, MSP430, RISC-V, SPIR-V, z/OS), BCD, CHERI capabilities,
CodeGenCoverage, DebugLog, the Solaris and z/OS header hacks, LSP, ThreadSafeAllocator, the Z3
solver wrapper, and 19 unused ADT headers.

### Other slices

Each slice's report lists its retained files with reasons; the summaries:

| Path | Owner | Why | Report |
|---|---|---|---|
| `llvm/lib/{IR,Analysis,Transforms,Passes,Bitcode,Bitstream,IRReader,IRPrinter,LTO,Linker,ProfileData}` | ZapMiddle | The IR, the default optimisation pipelines, bitcode for full LTO, instrumentation PGO. ThinLTO, the summary index, sanitizers, sample and memory profiles, SandboxIR, CGData, ObjC ARC and the textual IR parser are gone. | `android/ZapMiddle.md` |
| `llvm/lib/{CodeGen,CodeGenTypes,MC,DebugInfo}` | ZapCodegen | SelectionDAG/FastISel, the schedulers, Greedy and Fast RA, the integrated assembler and object writers, DWARF and CodeView, the fork's IPRA/outliner/prolog features. GlobalISel, MIR, MCA, disassemblers, pipelining, GSYM, LogicalView, Symbolize and PDB DIA are gone. | `android/ZapCodegen.md` |
| `llvm/lib/{Target/X86,Target/AArch64,TargetParser,Object}` | ZapTargets | The two targets, triples and CPU tables, object reading for the linker and LTO (COFF, ELF, Mach-O). | `android/ZapTargets.md` |
| `clang` | ZapClang | The C and C++ frontend (with PCH/modules via Serialization) and the clang driver. Tools, StaticAnalyzer, Tooling, Format, Index, Interpreter, CIR, ASTMatchers and the other libraries are gone. | `android/ZapClang.md` |
| `lld/{COFF,ELF,MachO,Common}` | ZapLld | The linker for the three formats (x64 and ARM64 PE with PDB output, x86-64 and AArch64 ELF, 64-bit Mach-O); wasm, MinGW, i386/ARMNT/ARM64EC/ARM64X PE, 32-bit Mach-O and the other ELF targets are gone. | `android/ZapLld.md`, `android/ZapLld-p2.md` |
| `compiler-rt/lib/{builtins,profile}` | ZapLld | Builtins for x86-64 and AArch64 (and arm64ec, Apple variants) on Windows, Linux, Android and Darwin; the PGO instrumentation runtime, which includes LLVM's `InstrProfData.inc`. | `android/ZapLld.md`, `android/ZapLld-p2.md` |

## Removed (by category)

| What | Why |
|---|---|
| libcxx, libcxxabi, libunwind, lldb, mlir, flang, flang-rt, polly, bolt, clang-tools-extra, libclc, offload, openmp, cross-project-tests, orc-rt, libsycl, llvm-libgcc, utils, .ci | Not part of a C/C++ toolchain for Zap's targets (first commit). |
| libc | Its only user was `llvm::exp(APFloat)`, which had no callers; compiler-rt's libc-backed builtins went with it (ZapLld). |
| llvm/test, llvm/unittests, llvm/docs, llvm/examples, llvm/benchmarks, llvm/bindings, llvm/utils (but TableGen), llvm/projects; the same in clang, lld and compiler-rt | Tests, docs and tooling; Zap gets its own test infrastructure later. |
| llvm/tools (but llvm-ar, llvm-profdata, llvm-driver), clang/tools (but the driver), the lld flavor dispatcher | Developer, JIT and binutils tools. |
| ExecutionEngine (JIT, ORC, interpreter), CAS, Debuginfod, HTTP, XRay, FuzzMutate, Fuzzer, FileCheck, LineEditor, ObjCopy, DWARFLinker, DWP, InterfaceStub, Testing, Telemetry, ToolDrivers/llvm-dlltool, Plugins, Extensions | Served only deleted tools, projects, MinGW or plugin loading. |
| .github, CONTRIBUTING.md, CODE_OF_CONDUCT.md, SECURITY.md, .mailmap, .git-blame-ignore-revs, pyproject.toml, third-party/{benchmark,boost-math,unittest} | Upstream project infrastructure; test and libc dependencies. |
| CMake: lit/unittest/example/fuzzer/benchmark functions, Sphinx, OCaml, Doxygen, coverage, FFI, libedit, libpfm, curl, httplib, Z3, JIT event listeners, telemetry, libLLVM/LLVM-C dylibs, llvm-config, module maps, LLVM libc linking, OnDisk CAS, pass plugins and executable symbol export, MLGO/TensorFlow, non-compiler-rt runtimes | Build switches and probes for deleted code. |
| Targets other than X86 and AArch64; object formats other than COFF, ELF and Mach-O; OSes other than Windows, Linux, Android and Darwin (ZapTargets) | Out of scope. |
| Languages and features of clang, the optimiser, codegen and lld listed in the slice reports | Out of scope or unused by the retained pipelines. |
| X86 Load Value Injection hardening (`-mlvi-hardening`, `-mlvi-cfi` and their `-mno-` forms) and speculative execution side-effect suppression (`-mseses`, `-mno-seses`), with the RDF dataflow framework only they used | SGX-enclave niche mitigations. The options are gone: the driver rejects them as unknown arguments. Retpoline, the return thunks and speculative load hardening stay. |
| The bytecode constant interpreter (`clang/lib/AST/ByteCode`, about 41,000 lines, 2 MB of clang) and its TableGen opcode backend | A second constant evaluator beside the tree-walking one. On ordinary code it gave the same compile time; it rejected valid code that the tree-walker accepts (a lambda that captures a reference parameter by reference, in Zap's own sources). `-fexperimental-new-constant-interpreter` and `-fno-experimental-new-constant-interpreter` are accepted and ignored, so build scripts that pass them keep working. |
| cc1's `-print-stats` and the statistics behind it (AST, Sema, preprocessor, header search, file and source managers, AST files) | A developer tool; file and system-call counts come from tracing tools. The per-node counters cost a check on every declaration and statement. `-Xclang -print-stats` is now an unknown argument (an error); the driver never accepted `-print-stats`. |
| `#embed`'s `clang::offset` parameter and `-E -dE` (print `#embed` directives instead of the data) | Extensions outside C23 and C++26 that no build uses. `clang::offset(N)` is now an unknown parameter: `#embed` rejects it and `__has_embed` gives 0 for it. The driver ignores `-dE` with an "argument unused" warning, and `-E` prints the data. |
| Virtual file system overlays: clang's `-ivfsoverlay` and `--vfsoverlay`, the linker's `--vfsoverlay`, `RedirectingFileSystem` and `getVFSFromYAML`; header maps (`.hmap` files as include paths) (ZapImports) | Their users were Xcode-style builds, which Zap stopped supporting with modules and Objective-C. clang rejects both overlay options as unsupported, and the linker reports its option as unknown. An include path that is a header map (a file named `*.hmap` or carrying the header-map magic number) is an error ("header map '...' is not supported in Zap"), so a build that relies on one fails loudly instead of missing headers. |

## Phase 2 rules for Zap's own binaries (owner requirements)

These apply once Zap's code is its own; Phase 1 only records the blockers below.

1. **Imports.** The Windows binaries import only `ntdll.dll`, `kernel32.dll` and `kernelbase.dll`;
   the process loads no other DLL (no ucrtbase, vcruntime, msvcp, advapi32, ole32, shell32,
   version, dbghelp, psapi, ws2_32). Use the native API, as the build tool does, and check the
   import table at every link (`utils/zap/audit_imports.py`). Linux: raw syscalls,
   at most `libc.so.6` where something truly needs it.
2. **No CRT, no STL.** Zap's sources link no CRT (own entry point, no static constructors, no
   `atexit`, no C++ runtime) and include no standard library header (`<vector>`, `<string>`,
   `<map>`, `<memory>`, `<iostream>`, ...). Use freestanding primitives: arenas, fixed and
   open-addressed tables, direct syscalls.
3. **No exceptions and no RTTI inside Zap.** Programs that Zap compiles keep both (C++ exceptions,
   `dynamic_cast`, `typeid`, the Itanium and MSVC EH and RTTI ABIs).
4. **Shipped headers.** None, or the minimum: the target intrinsics headers that compiled programs
   need (`immintrin.h` and its parts, `arm_neon.h`, `arm_acle.h`, ...) and the freestanding headers
   (`stddef.h`, `stdint.h`, `stdarg.h`, `stdbool.h`, `float.h`, `limits.h`, ...). Nothing that only
   Zap's own build used.
5. **Startup.** Cold and warm process start are measured against upstream clang and lld on every
   change.
6. **Command lines.** Zap keeps no command-line compatibility with MSVC's tools (`cl`, `link`,
   `lib`) or ld64: no clang-cl, no lld-link `link.exe` parser or `/lib` mode, no llvm-lib, llvm-ranlib
   or llvm-dlltool, no ld64 parser. One GNU-style syntax per tool: clang's, one linker syntax for
   COFF, ELF and Mach-O (ZapLld), and llvm-ar's (COFF archives by the inputs' kind or
   `--format=coff`; import libraries with `--def=FILE --machine=x86-64|arm64`). The reference
   builds' rules use these spellings on the Zap side of the identity gate. The MSVC
   target ABI and the Microsoft language extensions stay for compiled programs (`*-windows-msvc`
   triples, the MSVC C++ ABI and EH, `-fms-extensions`, `-fms-compatibility`, `__declspec`, SEH);
   only the tools' command lines go.

## Phase 3 process model (design from `android/ZapExec.md`; not built yet)

- **`zap.exe`**: a small Win32 console entry that imports only the three DLLs, with the personalities
  cc, ld, ar and profdata. It serves shells and third-party build systems, relays the backend's output
  and handles Ctrl+C.
- **`zapb.exe`**: a native-subsystem backend (`/subsystem:native`, imports ntdll only, started with
  `NtCreateUserProcess`) that runs one job and exits, or loops as a worker taking jobs through a shared
  section and two events. Links, the first stage and the fallback after a crash use the one-job form.
- **The build tool** (`zap-build`) keeps a pool of workers, one per job slot, in a kill-on-close job object.
  A fatal error kills the worker; respawning one costs about 1.2 ms.
- Measured (ZapExec, all slots held): a per-job native process costs 1.15 ms of CPU against 3.01 ms
  for `CreateProcessW` of a Win32 image; a job through a pooled worker costs 0.02 ms.

**Built so far:** one multicall binary (`build.cmd --option multicall`: `bin/zap.exe`, LLVM's llvm-driver,
with clang, clang++, lld-link, ld.lld, llvm-ar and llvm-profdata as copies; 68 MB against 120 MB
for the four tools, start-up within 1 ms of each tool's; identity 3/3), no initializer before main
in Zap's own code (`LLVM_NO_DESTROY`, constexpr constructors, first-use construction; what remains
in the link maps is the static C++ library's locale and stream setup, which goes with the no-CRT
step), and per-job state (below). Links leave 0.8–3.2 GB with the allocator after an LTO link and
grow about 60 MB per repeated link (fragmentation or a leak, not settled), so workers take compiles
and links stay one per process until that is resolved.

### Per-job state (ZapJobState, zap/jobstate)

A worker runs job after job in one process. What a job sees of its process is one plain struct,
`sys::JobContext` in `llvm/Support/Job.h`; a one-shot process has none and takes the old paths
unchanged. The worker fills it per job and brackets the job with `sys::beginJob`/`sys::endJob`:

- **Environment** (`Env`, NAME=value strings): `sys::Process::GetEnv` is the only reader of the
  environment in the retained sources (49 direct `getenv` sites converted; what is left is the
  GetEnv implementations, `AlwaysTrue.h`, ASTUnit's, and two process-level reads in Unix/Path.inc).
- **Working directory** (`Cwd`, an absolute base): `fs::current_path` returns it,
  `fs::set_current_path` changes it (never the process's; the real VFS and clang's
  `-working-directory` follow), and Support resolves every relative path against it before the OS
  sees it (`widenPath` on Windows, `nativePath` in Unix/Path.inc). The worker's own directory is
  never a job's.
- **Streams** (`Out`/`Err` and their descriptors): `llvm::outs()`/`errs()` (so `dbgs()`,
  lld's `ErrorHandler`, `-o -`) write to them.
- **Children** started with `sys::ExecuteAndWait` inside a job (lld-link's mt.exe) get the job's
  environment, directory and streams.
- **FreeMemory** (the process outlives the job): cc1 drops `-disable-free` (`FrontendOptions` and
  `CodeGenOptions::DisableFree`, already in the invocation), lld deletes its context
  (`COFFLinkerContext`, `elf::Ctx`, Mach-O's context and its global link state) and returns
  instead of `exitLld()`.
- `beginJob` resets what a job may set process-wide: the backend options table and
  `parallel::strategy`; the default parallel executor is rebuilt when a job asks for another
  thread count.

Stays process-wide by design: registries (targets, passes), host facts (page size, CPU, OS
version, the volume-prefix cache, the Linux distro), crash handlers, and the fatal path (a fatal
error, `report_fatal_error` or lld's `fatal`/`exitLld`, ends the worker; the pool respawns it).
One job at a time per process: concurrent jobs need `currentJob()` thread-local and carried into
the parallel executor's tasks, lld COFF's file-loading futures and the LTO/codegen threads.

It was tested by running reference compiles and full-LTO, ELF x86-64 and ELF AArch64 links job after
job in one process and comparing every file each job wrote, and its stdout and stderr, byte for byte
with a fresh process.

**Worker prerequisites** (the pass 2 queue they came from; items 2–6 are done by the per-job state
above, except what it lists as process-wide):
1. Done in wave 12: the `cl::opt` registry (583 globals at the start of pass 2) and the 591
   TableGen'd library options are gone. Every option is a constant, or a field of the explicit
   table (`BackendOptions.h`), which is plain data a worker resets per job
   (`resetBackendOptions()`, which clang's in-process cc1 and lld's drivers already call).
2. `-disable-free` (14 sites in clang's driver, cc1 and frontend): clang leaks each job's AST, IR and
   code generation memory on purpose; a worker must free it or run each job in an arena it drops
   (ZapClang, ZapMiddle, ZapCodegen).
3. The `getenv` sites (71 at the start of pass 2, 45 after wave 4: clang's driver 16, Support 5,
   clang's frontend 5, WindowsDriver 4, lld's drivers 12, Object 2, TargetParser 1) and the 9
   `current_path` uses (VirtualFileSystem, clang's driver and output paths, lld's PDB and Mach-O):
   read once per job from the job's environment and working directory, not the process's (each slice
   for its sites; Support's `Process`/`Path` for the mechanism).
4. The `errs()`/`outs()` uses (935, now 741) and `dbgs()` (2,389, going with the slices'
   `LLVM_DEBUG` removal): point them at the job's output instead of the process's standard handles
   (Support's streams, ZapCore; the uses go with each slice's diagnostics cleanup).
5. The `ManagedStatic`s (31, now 24, most in Support's `CommandLine` and `Debug`, which go with
   the tool infrastructure; `Statistic`'s and `GraphWriter`'s are deleted) and other function-local
   statics that hold per-job state: plain data reset per job, or per-job objects (ZapCore for
   Support, each slice for its own).
6. lld's global thread count (`parallel::strategy`, `--threads`): per job (ZapLld, with Support's
   `Parallel`).
7. Done: the fast exit (lld's `exitLld`, `Process::Exit` without cleanup) skips the profile
   runtime's exit hook, so an instrumented lld (`__LLVM_INSTR_PROFILE_GENERATE`) writes its profile
   in `exitLld` before it exits.

## Phase 2 blockers (static inspection of zap/main after Phase 1; no builds)

Counts are over the retained production sources (llvm/lib, llvm/include, clang/lib without
Headers, clang/include, lld, llvm/tools, clang/tools: 4,022 files). Raw numbers:
`android/ZapCore-blockers-raw.txt`; script: `android/zapcore_blockers.py`.

### Windows imports outside ntdll/kernel32/kernelbase (resolved, ZapImports)

Zap's Windows executables import only ntdll.dll and kernel32.dll, and every tool's process loads
only its image, ntdll, kernel32 and kernelbase (was 15 to 35 DLLs). The build (`utils/zap/build`) checks
both at every build: `audit_imports.py` (import and delay-load directories) and `check_loads.py`
(cdb ModLoad lines for clang COFF/ELF/AArch64-ELF compiles, lld-link, ld.lld, ld64.lld when
installed, llvm-ar, llvm-lib, llvm-profdata). Report: `android/ZapImports-p2.md`.

| DLL | Was | Now |
|---|---|---|
| advapi32 (+ sechost, rpcrt4, bcryptprimitives; cryptbase, cryptsp, rsaenh) | `CryptGenRandom` (temporary names, build ids), registry (`Host.cpp`, `MSVCPaths.cpp`, WER LocalDumps), `OpenProcessToken` (large pages in `Memory.inc`, rpmalloc) | A SplitMix64 counter seeded from the performance counter; the registry through `NtOpenKey`/`NtEnumerateKey`/`NtQueryValueKey` (`sys::windows::openRegistryKey`...); large-page requests ignored as on Unix (no caller asks). |
| ole32, combase, clbcatq, oleaut32, the VS Setup DLL | Visual Studio Setup Configuration COM API, `_bstr_t` | `%ProgramData%\Microsoft\VisualStudio\Packages\_Instances\*\state.json` (newest `installationVersion`). |
| shell32 and its tail | `SHGetKnownFolderPath`, `IFileOperation` | `USERPROFILE`/`LOCALAPPDATA`; `fs::remove_directories` deleted (no caller). |
| version | cl.exe's `GetFileVersionInfoW` | The PE version resource read from the file. |
| dbghelp, dbgcore | Loaded at start for crash traces and minidumps | Raw frames (address, module+offset) via `RtlVirtualUnwind` and a return-address scan; no minidump, no llvm-symbolizer. |
| kernel.appcore | The UCRT's app-model policy queries in `_beginthreadex` and `exit()` | `CreateThread` for `llvm::thread` (Parallel too); `_cexit()` + `ExitProcess` in `Process::Exit`, which the tool mains end with. |
| psapi, ws2_32 | Link only | Not linked (kernel32's K32 functions; WSA constants). |

### CRT and C++ runtime

- LLVM's Support is a portability layer over the CRT: on Windows every open file is a CRT file
  descriptor (`_open_osfhandle` over the `CreateFileW` handle, `_get_osfhandle` back, in
  `Windows/Path.inc` and `Path.cpp`), `raw_fd_ostream` writes through it, the environment comes from
  `_wgetenv`, errors go through the CRT's `errno` into `std::error_code`; `getenv` (55 call sites),
  `exit`/`abort` (126), `printf`/`fprintf` (142, mostly debug output), `malloc`/`realloc`/`free`
  (`Support/MemAlloc`, `SmallVector` growth, `BumpPtrAllocator` slabs, `StringMap` buckets, 180
  sites), `atexit` (10), `qsort`, `strtol`/`strtod` and `snprintf` (number formatting and parsing).
- C++ runtime: global `operator new/delete` everywhere (every `std::unique_ptr`, `std::vector`,
  `std::string`), `std::thread`/`std::mutex`/`std::condition_variable` in `ThreadPool`, `Parallel`,
  `RWMutex`, `ManagedStatic` and lld's parallel loops, thread-safe static initialisation guards,
  and the CRT's static-constructor list (below).
- Exceptions and RTTI: LLVM, clang and lld already build with `LLVM_ENABLE_EH=OFF` and
  `LLVM_ENABLE_RTTI=OFF`; the `throw`/`try`/`dynamic_cast`/`typeid` matches in clang are its
  handling of the C++ source language and stay. No retained component sets
  `LLVM_REQUIRES_EH`/`LLVM_REQUIRES_RTTI`. What remains is the C++ runtime's EH personality and
  unwind tables (`ZAP_NO_UNWIND_TABLES` in the Windows config.h).
- compiler-rt's profile runtime (`--option instrument` only, never in a release binary) takes from
  the CRT: `atexit` and a static constructor (its registration), `malloc`/`calloc`/`free`/`strdup`,
  stdio (`fopen`, `_fdopen`, `fread`/`fwrite`/`fseek`/`ftell`/`fflush`/`fclose`, `fprintf`,
  `snprintf`), `_open_osfhandle`/`_get_osfhandle`/`_chsize`, `_mkdir`, `getenv`/`_putenv`, `getpid`,
  `errno`/`strerror`, `atoi` and the string functions; kernel32 for the rest. Decision (ZapRuntime,
  ZapPgoRT): no shim; an instrumented build links the C runtime (on Windows its shipped programs
  take the CRT's entry instead of Entry.cpp and drop /NODEFAULTLIB; `!instrument:` in the rules).

### Standard library

- 47,729 `std::` uses. Top names: `string` 6,283, `optional` 6,078, `move` 4,206, `nullopt` 3,883,
  `pair` 3,179, `vector` 3,028, `unique_ptr` 2,973, `make_pair` 1,585, `error_code` 1,097,
  `make_unique` 1,048, `function` 430, `tuple` 354, `shared_ptr` 213, `map` 209, `chrono` 126.
  By area: llvm/include 9,679, Transforms 4,391, CodeGen 3,534, clang/include 3,323, Target 2,614,
  clang AST 2,572, Support 2,516, Sema 2,217, clang CodeGen 1,954, lld ELF/COFF/MachO 854/829/588.
- Standard headers included by retained files: `<cassert>` 752, `<cstdint>` 599, `<optional>` 590,
  `<utility>` 474, `<vector>` 368, `<string>` 364, `<memory>` 310, `<algorithm>` 285, `<tuple>` 101,
  `<map>` 88, `<system_error>` 67, `<functional>` 59, `<set>` 50, `<atomic>` 30, `<mutex>` 26.
  1,984 of the 4,022 files include at least one (691 of them in llvm/include, so the rest of the
  tree gets them transitively through ADT and Support).
- The ADT layer (`SmallVector`, `DenseMap`, `StringMap`, `StringRef`, `ArrayRef`, `Twine`) is the
  natural replacement base, but it is itself built on `<type_traits>`, `<iterator>`, `<memory>`,
  `<utility>`, `<algorithm>` and `std::` algorithms; making ADT freestanding comes first.

### Static constructors and global registries

| Mechanism | Count | Where |
|---|---:|---|
| `STATISTIC` (each a global with a constructor and a registration) | 937 (0 after pass 2: deleted) | Transforms 412, CodeGen 290, Target 128, Analysis 63, MC 26 |
| `cl::opt`/`cl::list`/`cl::bits`/`cl::alias` globals (register into the global option map before `main`) | 583 (0 after pass 2: the registry is deleted) | CodeGen 322, Transforms 126, llvm/tools 41, IR 26, Analysis 22, Target 16 |
| `INITIALIZE_PASS*` (legacy PassRegistry, `call_once` + global `PassInfo`) | 270 | CodeGen 126, Target 76, Analysis 32, Transforms 31 |
| Target registry (`RegisterTarget*`, `TargetRegistry` hooks called from `LLVMInitialize*`) | 31 | Target 26 |
| `ManagedStatic` (lazy globals with `llvm_shutdown` destructors) | 31 | Support 24 |
| `DEBUG_COUNTER` | 16 | Transforms 11 |
| `MachinePassRegistry` nodes (`RegisterRegAlloc`, `RegisterScheduler`) | 9 (0 after pass 2: deleted) | CodeGen 8 |

`lib/CMakeLists.txt` still lists the libraries allowed to have global constructors (the
`-Wno-global-constructors` exemption); the list is the work queue. The `-mllvm` interface that
clang and lld expose is the explicit table `BackendOptions.h`.

### Shipped compiler headers

`clang/lib/Headers` ships only the x86 and AArch64 intrinsic headers and the freestanding C
headers (ZapClang pass 2: 185 files, 90,217 lines). The CUDA/HIP/OpenMP/OpenCL/HLSL wrappers,
`module.modulemap`, the 32-bit ARM, PowerPC, RISC-V, wasm and other targets' intrinsics are gone.

## Open Phase 2 items

Each slice's full list is in its report; the main items:

### ZapCore (build, Support, ADT, Frontend, tools)

The Phase 3 worker prerequisites above (1, 4, 5 and Support's part of 3 and 6) are ZapCore's first
queue after the options table.

Pass 2 so far: `CommandLine`'s option registry is deleted (wave 12). The options the reference builds or a
retained clang or lld driver flag sets live in one explicit table, `llvm/Support/BackendOptions.h`
(a process-wide struct with constant defaults, no registration), which clang's `-mllvm` and cc1as,
and lld's `-mllvm`, `/mllvm:` and `-plugin-opt=` parse by name (`parseBackendOptions`; an unknown
name is an error). Every other former `cl::opt` is a constant: the numeric thresholds are
`static constexpr` members of a per-library header (for example `ScalarOptions.h`), and the
switches are folded to their defaults with the code only another value ran (the TableGen'd
`*Options.td` structs, `LibraryOptionsContext` and `-verify-regalloc` are gone). `CommandLine`
keeps the tokenizers, response and configuration files and the version message. `-mllvm -help`,
`-version` and `-print-options` are
gone with the registry. Removed: the host code of AIX, z/OS (with `AutoConvert`),
Solaris, the BSDs, Haiku, Fuchsia, Hurd, Emscripten and Cygwin in Support and the CMake modules;
Xcode signposts; the LLVM remark streamers; `-color`; TableGen's phase timers and the backends no
build runs (compress-inst, ctags, automata, instr-docs, macro-fusion-pred, opt-rst).

- Support tool infrastructure still called by retained code: none of the option machinery. (`Timer` with
  `-ftime-report`/`-time-passes`, `TimeProfiler`, `Statistic` with clang's
  `-save-stats`/`-stats-file`, `DebugCounter`, `Remarks`, `ToolDrivers/llvm-lib` and
  `GraphWriter` with every GraphViz viewer are deleted.)
- `rpmalloc`: kept until a measured replacement exists; `LLVM_ENABLE_RPMALLOC` is the only
  allocator switch (the snmalloc and mimalloc plumbing is deleted).
- `ConvertEBCDIC` once Object's z/OS archives, ItaniumCXXABI's z/OS RTTI names and
  `-fexec-charset` go.
- `Frontend/{OpenMP,Directive,Atomic,Offloading}`, `Frontend/HLSL` and `Frontend/OpenACC` are
  deleted (TableGen's directive emitter with them).
- Build: done (ZapBuildTool): CMake and `build.py` are gone; `utils/zap/build` builds the libraries,
  tools and tables directly, byte-identical to the CMake build it replaced
  (`android/ZapBuildTool.md`). `build.cmd --option NAME` selects the modes: `lto_full` (the
  release's full LTO; Zap has no ThinLTO), `profile` (BUILD/zap.profdata), `multicall`
  (`llvm-driver` as `bin/zap.exe`), ZapProfile's `trace` and `debuginfo`, and `stock` (a stock
  LLVM's first stage). `--option instrument` is the training build of `profile`:
  every program links compiler-rt's profile runtime (`rules/profile.txt`, Windows and Linux) and
  writes a `.profraw` per image; `llvm-profdata merge` of a training run gives BUILD/zap.profdata
  (`android/ZapPgoRT.md`). `utils/zap/build/pgo.py` runs the chain (instrumented build, training on
  this checkout alone with `utils/zap/build/training.py`, merge, profile build), and the release
  workflow builds both toolchains with it and publishes their profiles. The training: Zap's build
  tool builds a full-LTO slice of Zap with the instrumented drivers, AArch64 code for ELF, COFF
  and Mach-O (compiler-rt's builtins, for COFF also LLVM libc's math), and the freestanding
  build tool with full LTO. compiler-rt's builtins have no
  rules: no Zap build links them; the training compiles them as C.
- TableGen: decide between build-time `llvm-tblgen`/`clang-tblgen` and checked-in generated tables.
- `llvm-driver`: done as an option: `build.cmd --option multicall` builds `bin/zap.exe` with clang,
  lld, llvm-ar and llvm-profdata as personalities (identity 3/3 with it); the default stays four
  binaries until Main switches.
- Line reduction (pass 2): Support/ADT/MC/TextAPI/Option dead functions, 19 unused `llvm-c`
  headers, `InMemoryFileSystem`, `OverlayFileSystem`, the YAML VFS writer, `JSONScopedPrinter`,
  `FileCollector`, compression with the zlib/zstd probes, `LLVM_ENABLE_EXPENSIVE_CHECKS`; ZapDead's
  third-pass rows of these directories went to ZapPrune.
- `TargetOpcodes.def`: remove `FAULTING_OP` with ZapCodegen (renumbers every opcode);
  `Support/CodeGen.h` ExceptionHandling values ARM, Wasm, AIX, ZOS and Emscripten.
- The Phase 2 rules and blockers above (imports, CRT, STL, static constructors, shipped headers).

### ZapTargets

- Triple enum values and predicates of deleted architectures and OSes; Object's AIX big-archive and
  z/OS archive kinds; Swift reflection sections; the `llvm-c` Object and TargetMachine wrappers;
  tools-only Object APIs; LFI support in X86, AArch64 and MC; the base `ToolChain` offload virtuals;
  MCStreamer virtuals now used only by AIX; the `__zos_cxx_personality_v2` personality.

### ZapMiddle

- STATISTIC/DebugCounter, print and dump methods, PrintPasses/OptBisect/PassTimingInfo, the
  AsmWriter/IRPrinter scope; pseudo-probe IR and FS discriminators; target intrinsic tables and the
  AMDGPU/NVVM/DirectX/SPIR-V/wasm handling in ConstantFolding, AutoUpgrade, InstCombine,
  ValueTracking and Verifier; RuntimeLibcalls sections of deleted targets; KCFI, GPU-offload PGO,
  AllocToken, the legacy wrapper passes, folding `cl::opt`s into constants. CodeExtractor and
  NVVM intrinsic utilities stay while OMPIRBuilder and those tables need them.

### ZapCodegen

- The new-PM machine pass classes and MachinePassManager; LLT virtual-register types and the
  GlobalISel-only TLI hooks and TableGen fields; the GC/statepoint/stack-map stack; XRay sleds;
  SwiftError, BasicBlockSections, hot-patching, JMC, EarlyIfPredicator; the remaining DWARF dumpers;
  the X86 `GR64PLTSafe` class; Wasm/XCOFF/GOFF remnants in DWARF and TargetMachine; PDB writer size.

### ZapClang

- Done in pass 2 (`android/ZapClang-p2.md`): only intrinsic and freestanding resource headers;
  attribute, builtin and diagnostic-group documentation text; the ASTImporter; interface stubs;
  HLSL; `-fdiagnostics-hotness-threshold`; the z/OS, AIX and WebAssembly exception personalities;
  the 32-bit ARM, MVE/CDE, AltiVec and wasm builtin code; clang-cl (the CL driver mode and names,
  every `/`-option, `CL`/`_CL_`, `/showIncludes`, `/Yc`/`/Yu` and the `#pragma hdrstop` PCH
  machinery). The MSVC SDK path options stay as GNU options
  (`-Xmicrosoft-windows-sys-root` and the four others).
- Done: the bytecode constant interpreter (`lib/AST/ByteCode`, owner's decision of 12-16). The
  tree-walking evaluator (`ExprConstant.cpp`) is the only one; the driver accepts
  `-fexperimental-new-constant-interpreter` and its `-fno-` form and ignores them.
- The MSVC target ABI (mangling, vtables, EH, RTTI) and the Microsoft extensions (`__declspec`,
  calling conventions, `-fms-extensions`, `-fms-compatibility`, `-fms-volatile`,
  `-fms-runtime-lib=`, SEH) stay: programs compiled by Zap use them.
- Done: Objective-C: AST nodes (Decl/Stmt/Expr/Type), selectors and SelectorTable, ObjC
  DeclarationName kinds, @-keywords and KEYOBJC keywords, method pool/selector serialization,
  ObjC-only attributes (`__kindof`, `called_once`), ObjC pointer-auth schemas, unreferenced ObjC
  diagnostics; the JSON AST dumper and bytecode disassembler. `__builtin_available` keeps
  AvailabilityCheckExpr. The ObjC GC/lifetime qualifiers and the `objc_gc`/`objc_ownership` type
  attributes stay: C code can spell them and they change type identity. Block encoding
  (`getObjCEncodingForBlock`) also stays.
- Done: chained precompiled headers. Building a PCH with `-include-pch` of another PCH is an error
  ("chained precompiled headers are not supported in Zap"). A TU still uses one PCH. Gone with it:
  the AST writer's chain (imports, module offset map, update records for decls of a PCH below,
  merged lookup tables), the deserialization listener interface (`ASTDeserializationListener`, its
  multiplexer and the `ASTConsumer` hook), and the reader's writer-only queries.
- Open: the OpenMP, OpenACC, CUDA/HIP, OpenCL, SYCL and HLSL languages (AST nodes,
  serialization records, Sema, Parse, CodeGen; about 62k lines in Sema alone), the driver offload
  pipeline, code completion and `clang-c/Index.h`, APINotes, ASTUnit/PrecompiledPreamble,
  ASTImporter, InterfaceStubs, ModuleFileExtension, the dependency-directives scanner, Options.td
  blocks of deleted targets and languages, attribute documentation text, the shipped language
  wrapper headers.

### ZapLld

- Done in pass 2 (`android/ZapLld-p2.md`): COFF i386, ARMNT and MIPS; Mach-O ILP32; default-only
  ELF TargetInfo hooks; library mode (exitEarly, disableOutput, cleanup callbacks); ObjC category
  merging; GNU plugin and collect2 options; other-OS/architecture branches in builtins and profile;
  one `InstrProfData.inc` (LLVM's).
- PDB writing stays: it runs only with `--debug`, costs about 207 KB of the 44.7 MB `lld.exe`
  (`PDB.cpp`, `DebugTypes.cpp`, DebugInfoPDB, DebugInfoMSF), and a Windows C/C++ toolchain needs
  it for debugging; the reference builds' links do not pass `--debug`.
- One linker command line (owner decision): `lld/Common/Options.td` is ld.lld's table, with
  `Visibility` masks for lld-link (`COFFOption`) and ld64.lld (`MachOOption`). Shared concepts
  have one spelling (`-o`, `-e/--entry`, `-shared`, `-L/-l`, `-u`, `--gc-sections`, `--icf=`,
  `-Map`, `-mllvm`, `--threads`, `--lto-*`, `--whole-archive`, `--fatal-warnings`, ...); each
  format adds a few long options of its own at the end of the table. Gone: link.exe's `/option`
  syntax, `LINK`/`_LINK_`, `/lib` mode, `/linkrepro`, the ignored link.exe flags, ld64's option
  table and its deprecated/obsolete/ignored groups. COFF defaults follow ld.lld: no import library
  without `--out-implib`, no `--gc-sections` or `--icf` unless given. `.drectve` sections keep
  link.exe syntax through a small table (`lld/COFF/Directives.td`), and Mach-O
  `LC_LINKER_OPTION`s keep `-l`/`-framework`. clang respells its lld-link and ld64.lld jobs
  (`MSVC.cpp`, `Darwin.cpp`); option tables went from 2,485 to 1,155 lines. The table is generated
  and compiled once, in lldCommon (`lld::LinkerOptTable`, `lld/Common/Args.h`).
- Prune wave (`android/ZapLld-p3.md`): ld.lld links ELF64 little-endian only (no x32, no
  aarch64_be); no compressed sections (Zap links no zlib or zstd); no `--vs-diagnostics`,
  `--error-handling-script`, `--shuffle-sections`, `--randomize-section-padding`,
  `--check-dynamic-relocations`, hfsort, `-z rodynamic`, `--lld-map`, `--incremental`; ld64.lld knows
  macOS, iOS, the iOS simulator and Mac Catalyst only; no `assert()`s. `make<T>()` places objects in
  one link arena (the process never frees it); the builtins assume 64-bit little-endian clang.
