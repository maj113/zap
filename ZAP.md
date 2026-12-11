# Zap

Zap is a performance-first hard fork of LLVM: a C and C++ toolchain for x86-64 and AArch64 on PE/COFF,
ELF and Mach-O (Windows and Linux first, Darwin kept). LLVM is the donor, not the authority: no LLVM
API, ABI, IR or bitcode compatibility is kept. This file is the retention whitelist: every directory
and library that stays has one line saying why. Anything not listed here is to be deleted.

Source: the llvm-pe fork at toolchain-2026.12.09.1 (8473b96175), including its the reference app patches.

## Checks

- `python utils/zap/closure.py [--owner SLICE] [--rev REV]`: the include and reference closure. It
  reports every `#include`, TableGen `include`, CMake path, module, command, target, library and
  LLVM component reference, and every pass, target or lld-driver registration that the fork point
  (8473b96175) could resolve and the checked tree cannot. Output is grouped by owning slice. A
  Phase 1 tree must report nothing.
- `python utils/zap/size.py REV...`: files and lines per directory, as a Markdown table.

## Retained tree

### Top level

| Path | Why |
|---|---|
| `LICENSE.TXT`, `llvm/LICENSE.TXT`, `llvm/CREDITS.TXT`, `clang/LICENSE.TXT`, `lld/LICENSE.TXT`, `compiler-rt/LICENSE.TXT`, `compiler-rt/CREDITS.TXT`, `third-party/siphash/LICENSE.txt` | Licences and notices of the retained code. |
| `README.md`, `ZAP.md` | What Zap is; this whitelist. |
| `.clang-format`, `.clang-tidy`, `.gitattributes`, `.gitignore`, `.clang-format-ignore` | Formatting and checkout settings for the retained sources. |
| `cmake/Modules` | Shared CMake helpers (version, policies, toolchain dirs, compiler-rt lookup) used by llvm, clang, lld, compiler-rt and runtimes. |
| `runtimes` | The bootstrapping build that compiles compiler-rt per target triple (`LLVM_RUNTIME_TARGETS`, `LLVM_BUILTIN_TARGETS`), so one build produces the x86-64 and AArch64 builtins and profile runtimes. |
| `third-party/siphash` | SipHash for `llvm/Support/SipHash` (pointer-authentication discriminators, stable hashes). |
| `utils/zap` | `closure.py` and `size.py`. |

### llvm (build system and tools)

| Path | Why |
|---|---|
| `llvm/CMakeLists.txt`, `llvm/cmake` | The build: projects clang and lld, runtime compiler-rt, targets X86 and AArch64. |
| `llvm/include/llvm/Config` | Generated configuration headers (`config.h`, `llvm-config.h`, `Targets.def`, ...). |
| `llvm/runtimes` | Hands compiler-rt to the `runtimes` bootstrapping build. |
| `llvm/tools/llvm-ar` | The archiver (`ar`, `ranlib`, `lib` modes): writes symbol tables for bitcode archives (full LTO). the reference app's build runs `llvm-ar` (ELF) and `llvm-lib` (COFF, including `/DEF` import libraries). |
| `llvm/tools/llvm-profdata` | Merges `.profraw` into `.profdata` for PGO (Zap's own optimised build). Instrumentation profiles only. |
| `llvm/tools/llvm-driver` | Optional multicall binary (`LLVM_TOOL_LLVM_DRIVER_BUILD`) that links clang, lld and llvm-ar into one executable: the starting point for Phase 4's single toolchain binary. |
| `llvm/utils/TableGen` | `llvm-tblgen` and `llvm-min-tblgen`: generate the target, intrinsic and option tables at build time. Stays until Phase 2 decides on pre-generated tables. |

### llvm/lib and llvm/include/llvm (ZapCore's libraries)

| Library | Why |
|---|---|
| `ADT` | Core containers and algorithms used everywhere. |
| `Support` | Platform layer and utilities used everywhere (see Support below). |
| `Demangle` | Symbol demangling in lld diagnostics and maps, DebugInfo, clang's `-Wl` diagnostics. |
| `Option` | Command-line option tables of the clang and lld drivers. |
| `TableGen` | The TableGen library behind `llvm-tblgen` and `clang-tblgen`. |
| `BinaryFormat` (format-neutral parts: `Dwarf`, `MsgPack`, `Magic`) | DWARF constants for debug-info emission, file-type detection. |
| `Frontend/Driver` | `CodeGenOptions` helpers shared by clang's backend setup. |
| `Frontend/Atomic` | Atomic lowering helpers used by clang CodeGen. |
| `Frontend/Debug` | Debug-info option enums shared by the clang driver and frontend. |
| `Frontend/Directive`, `Frontend/OpenMP` | Open item: clang still uses the OpenMP directive tables (OMP.td) in Basic/AST/Sema; they go when ZapClang removes OpenMP. |
| `Frontend/OpenACC`, `Frontend/HLSL`, `Frontend/Offloading` | Open item: go when clang's OpenACC, HLSL and CUDA/HIP offloading users are removed. |
| `TextAPI` | Darwin `.tbd` stubs read by lld MachO. |
| `ToolDrivers/llvm-lib` | `lld-link /lib` and `llvm-lib`: the COFF librarian. |
| `WindowsDriver` | MSVC and Windows SDK discovery for the clang driver and lld-link. |
| `WindowsManifest` | Manifest merging in lld-link (`/manifest:embed`). |
| `WindowsResource` (headers) | `.res` to COFF conversion in lld-link. |
| `ABI` | The ABI lowering library used by clang CodeGen (X86 and AArch64 only). |
| `Remarks`, `Plugins`, `Extensions` | Open items: go once the remark-file, pass-plugin and static-extension users in IR, LTO, CodeGen, clang and lld are cut. |

### Support

Support keeps the platform layer and the utilities that the retained compiler, linker and archiver
call. Removed so far: the libc-backed `exp` in APFloat (and with it all of libc), Mustache,
PluginLoader, SourceMgrDiagnosticVerifier, SystemUtils, raw_socket_stream, raw_sha1_ostream,
HashingOutputBackend, ErrorExtras, MSVCErrorWorkarounds, the Solaris header hack. The per-file
retained list is in the Support section of the Phase 1 report; it is recomputed after every slice
merge (a header stays only while a retained file outside Support names it).

### Other slices

The slices own and justify their directories; their lines are merged here as they hand over.

| Path | Owner | Why |
|---|---|---|
| `llvm/lib/{IR,AsmParser,IRReader,IRPrinter,Bitcode,Bitstream,Analysis,Transforms,Passes,LTO,Linker,ProfileData,SandboxIR,CGData}` | ZapMiddle | The IR and its optimiser; bitcode for LTO; PGO profile reading. |
| `llvm/lib/{CodeGen,CodeGenTypes,MC,DebugInfo}` | ZapCodegen | Instruction selection, register allocation, the integrated assembler and object writers, DWARF and CodeView. |
| `llvm/lib/{Target/X86,Target/AArch64,TargetParser,Object}` | ZapTargets | The two targets, triples and CPU tables, object-file reading for the linker and LTO. |
| `clang` | ZapClang | The C and C++ frontend and the clang driver. |
| `lld/{COFF,ELF,MachO,Common}` | ZapLld | The linker for the three object formats. |
| `compiler-rt/lib/{builtins,profile}` | ZapLld | Compiler builtins for x86-64 and AArch64; the PGO instrumentation runtime. |

## Removed

| What | Why |
|---|---|
| libcxx, libcxxabi, libunwind, lldb, mlir, flang, flang-rt, polly, bolt, clang-tools-extra, libclc, offload, openmp, cross-project-tests, orc-rt, libsycl, llvm-libgcc, utils, .ci | Not part of a C/C++ toolchain for Zap's targets (first commit). |
| libc | Its only user was `llvm::exp(APFloat)`, which had no callers. |
| llvm/test, llvm/unittests, llvm/docs, llvm/examples, llvm/benchmarks, llvm/bindings, llvm/utils (but TableGen), llvm/projects | Tests, docs and tooling; Zap gets its own test infrastructure later. |
| llvm/tools (but llvm-ar, llvm-profdata, llvm-driver) | Developer, JIT and binutils tools. |
| ExecutionEngine (JIT, ORC, interpreter), CAS, Debuginfod, HTTP, XRay, FuzzMutate, Fuzzer, FileCheck, LineEditor, ObjCopy, DWARFLinker, DWP, InterfaceStub, Testing, Telemetry, ToolDrivers/llvm-dlltool | Served only deleted tools, projects or MinGW. |
| .github, CONTRIBUTING.md, CODE_OF_CONDUCT.md, SECURITY.md, .mailmap, .git-blame-ignore-revs, pyproject.toml, third-party/{benchmark,boost-math,unittest} | Upstream project infrastructure; test and libc dependencies. |
| CMake: lit/unittest/example/fuzzer/benchmark functions, Sphinx, OCaml, Doxygen, coverage, FFI, libedit, libpfm, curl, httplib, Z3, JIT event listeners, telemetry, libLLVM/LLVM-C dylibs, llvm-config, module maps, LLVM libc linking, OnDisk CAS, non-compiler-rt runtimes | Build switches and probes for deleted code. |

Sizes: see the before/after table at the end.

## Phase 2 rules for Zap's own binaries (owner requirements)

These apply once Zap's code is its own; Phase 1 only records the blockers below. They follow
the reference app's rules (D:/the reference app/AGENTS.md).

1. **Imports.** The Windows binaries import only `ntdll.dll`, `kernel32.dll` and `kernelbase.dll`;
   the process loads no other DLL (no ucrtbase, vcruntime, msvcp, advapi32, ole32, shell32,
   version, dbghelp, psapi, ws2_32). Use the native API, as the reference app's `tools/build.cpp` does, and
   check the import table at every link, as the reference app's `audit_image.py` does. Linux: raw syscalls,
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

## Phase 2 blockers (static inspection of zap/main 5d3a8bb18f, no builds)

Counts are over the retained production sources (llvm/lib, llvm/include, clang/lib without
Headers, clang/include, lld, llvm/tools, clang/tools: 4,656 files). Raw numbers:
`android/ZapCore-blockers-raw.txt`; script: `android/zapcore_blockers.py`.

### Windows imports outside ntdll/kernel32/kernelbase

`llvm/lib/Support/CMakeLists.txt` links `psapi shell32 ole32 uuid advapi32 ws2_32 ntdll` and
delay-loads shell32 and ole32; `#pragma comment(lib)` adds advapi32, ole32, psapi, shell32. Callers:

| DLL | API | Where | Replacement direction |
|---|---|---|---|
| advapi32 | `CryptAcquireContextW`, `CryptGenRandom` | Support `RandomNumberGenerator.cpp`, `Windows/Process.inc` (`getRandomNumbers`), `Windows/Path.inc` (temporary file names) | A local generator seeded from `rdrand`/`rdseed` or the high-resolution counter; `BCryptGenRandom` would add bcrypt.dll. |
| advapi32 | `RegOpenKeyExW`, `RegQueryValueExW`, `RegGetValueW` | `TargetParser/Host.cpp` (CPU name on Windows/ARM64), `WindowsDriver/MSVCPaths.cpp` (VS/SDK lookup), `Support/Windows/Signals.inc` (LocalDumps key) | `NtOpenKey`/`NtQueryValueKey` (ntdll). |
| advapi32 | `OpenProcessToken` | `Support/Windows/Memory.inc` (large pages), `Support/rpmalloc` | `NtOpenProcessToken` (ntdll) or drop large pages. |
| shell32 | `SHGetKnownFolderPath`, `SHFileOperationW` | `Support/Windows/Path.inc` (`home_directory`, `user_config_directory`, recursive remove) | Environment (`USERPROFILE`, `LOCALAPPDATA`) from the PEB; own recursive delete. |
| ole32 + uuid | `CoInitializeEx`, `CoCreateInstance`, `CoTaskMemFree` | `Support/Windows/COM.inc`, `Support/Windows/Path.inc`, `WindowsDriver/MSVCPaths.cpp` (Visual Studio Setup Configuration COM API, `<comdef.h>`) | Read the VS instance JSON under `%ProgramData%\Microsoft\VisualStudio\Packages\_Instances` directly; no COM. |
| version | `GetFileVersionInfoW`, `VerQueryValueW` | `clang/lib/Driver/ToolChains/MSVC.cpp` (cl.exe version probe) | Parse the PE resource directly, or require `-fms-compatibility-version`. |
| psapi | `GetProcessMemoryInfo`, `EnumProcessModules` | `Support/Windows/Program.inc` (child peak memory), `Windows/DynamicLibrary.inc` | `NtQueryInformationProcess`; DynamicLibrary goes with plugins. |
| dbghelp | `SymInitialize`, `StackWalk64`, `MiniDumpWriteDump` (LoadLibrary at crash time) | `Support/Windows/Signals.inc` (stack traces, minidumps) | Drop symbolized crash traces from production; print raw addresses. |
| ws2_32 | `WSA*` error codes only | `Support/ErrorHandling.cpp` (errno mapping) | Constants only; drop the import. |

### CRT and C++ runtime

- LLVM's Support is a portability layer over the CRT: on Windows every open file is a CRT file
  descriptor (`_open_osfhandle` over the `CreateFileW` handle, `_get_osfhandle` back, in
  `Windows/Path.inc` and `Path.cpp`), `raw_fd_ostream` writes through it, the environment comes from
  `_wgetenv`, errors go through the CRT's `errno` into `std::error_code`; `getenv` (55 call sites),
  `exit`/`abort` (149), `printf`/`fprintf` (144, mostly debug output), `malloc`/`realloc`/`free`
  (`Support/MemAlloc`, `SmallVector` growth, `BumpPtrAllocator` slabs, `StringMap` buckets, 190
  sites), `atexit` (10), `qsort`, `strtol`/`strtod` and `snprintf` (number formatting and parsing).
- C++ runtime: global `operator new/delete` everywhere (every `std::unique_ptr`, `std::vector`,
  `std::string`), `std::thread`/`std::mutex`/`std::condition_variable` in `ThreadPool`, `Parallel`,
  `RWMutex`, `ManagedStatic` and lld's parallel loops, thread-safe static initialisation guards,
  and the CRT's static-constructor list (below).
- Exceptions and RTTI: LLVM, clang and lld already build with `LLVM_ENABLE_EH=OFF` and
  `LLVM_ENABLE_RTTI=OFF`; the `throw`/`try`/`dynamic_cast`/`typeid` matches in clang are its
  handling of the C++ source language and stay. No retained component sets
  `LLVM_REQUIRES_EH`/`LLVM_REQUIRES_RTTI`. What remains is the C++ runtime's EH personality and
  unwind tables (`LLVM_PE_NO_UNWIND_TABLES` exists from the fork).

### Standard library

- 56,485 `std::` uses. Top names: `string` 7,659, `optional` 6,838, `move` 5,236, `nullopt` 4,309,
  `vector` 4,023, `unique_ptr` 3,847, `pair` 3,600, `make_pair` 1,773, `error_code` 1,572,
  `make_unique` 1,301, `function` 575, `map` 382, `tuple` 382, `shared_ptr` 267, `chrono` 138,
  `mutex` 112. By area: llvm/include 12,192, Transforms 6,760, CodeGen 3,828, clang/include 3,353,
  Support 2,732, Target 2,646, clang AST 2,572, Sema 2,217, clang CodeGen 2,104, lld ELF/COFF/MachO
  854/829/588.
- Standard headers included by retained files: `<cassert>` 828, `<cstdint>` 665, `<optional>` 656,
  `<utility>` 531, `<vector>` 428, `<string>` 413, `<memory>` 367, `<algorithm>` 323, `<map>` 114,
  `<tuple>` 114, `<system_error>` 87, `<functional>` 73, `<set>` 65, `<atomic>` 36,
  `<mutex>` 31, `<sstream>` 18. 1,640 files include at least one (817 of them in llvm/include, so
  most of the tree gets them transitively through ADT and Support).
- The ADT layer (`SmallVector`, `DenseMap`, `StringMap`, `StringRef`, `ArrayRef`, `Twine`) is the
  natural replacement base, but it is itself built on `<type_traits>`, `<iterator>`, `<memory>`,
  `<utility>`, `<algorithm>` and `std::` algorithms; making ADT freestanding comes first.

### Static constructors and global registries

| Mechanism | Count | Where |
|---|---:|---|
| `STATISTIC` (each a global with a constructor and a registration) | 1,256 | Transforms 651, CodeGen 336, Target 128, Analysis 93, MC 26 |
| `cl::opt`/`cl::list`/`cl::bits`/`cl::alias` globals (register into the global option map before `main`) | 930 | CodeGen 383, Transforms 327, llvm/tools 76, Analysis 34, IR 29, ProfileData 20 |
| `INITIALIZE_PASS*` (legacy PassRegistry, `call_once` + global `PassInfo`) | 327 | CodeGen 138, Target 78, Analysis 56, Transforms 49 |
| Target registry (`RegisterTarget*`, `TargetRegistry` hooks called from `LLVMInitialize*`) | 31 | Target 26 |
| `ManagedStatic` (lazy globals with `llvm_shutdown` destructors) | 31 | Support 24 |
| `DEBUG_COUNTER` | 24 | Transforms 19 |
| `MachinePassRegistry` nodes (`RegisterRegAlloc`, `RegisterScheduler`) | 12 | CodeGen 11 |

`lib/CMakeLists.txt` still lists the libraries allowed to have global constructors (the
`-Wno-global-constructors` exemption); the list is the work queue. The `-mllvm` interface that
clang and lld expose depends on the `cl::opt` registry, so it has to become an explicit options
table first.

### Shipped compiler headers

`clang/lib/Headers` ships 223 entries (125,690 lines), including CUDA/HIP/OpenMP/OpenCL/HLSL
wrappers (`cuda_wrappers`, `hip_wrappers`, `openmp_wrappers`, `llvm_offload_wrappers`,
`llvm_libc_wrappers`, `opencl-c*.h`, `hlsl*`), `module.modulemap` and `amdhsa_abi.h`. The rule
allows only intrinsics and freestanding headers; the language wrappers go with the Phase 2
language removal (ZapClang).

## Open Phase 2 items

### ZapCore

- Support: statistics (`STATISTIC`, ~800 users across all slices), `Timer`/`-ftime-report`, `TimeProfiler`
  (being cut from all slices now), `DebugCounter`, `CommandLine`'s global option registry, the
  YAML parser/traits (remarks, clang) and JSON (time traces, compilation databases) go once their
  users are cut; host-OS code for AIX, z/OS, Solaris, BSDs in `Support/Unix` and the CMake.
- Build: the CMake still carries generic LLVM machinery (component libraries, export sets, install
  targets, distribution components, cross-compilation of tblgen, multi-config); Phase 2 replaces it
  with a direct build of the few retained libraries and binaries.
- `runtimes` and `llvm/runtimes`: reduce the bootstrapping build to a direct per-triple compiler-rt
  build.
- TableGen: decide between build-time `llvm-tblgen`/`clang-tblgen` and checked-in generated tables.
- MLGO (`LLVM_HAVE_TFLITE`, `TENSORFLOW_AOT_PATH`, MLGOLower, TensorFlowCompile): delete with the ML
  advisors once ZapMiddle and ZapCodegen remove them.
- `llvm-driver` multicall: evaluate as the single zap executable (Phase 4).
