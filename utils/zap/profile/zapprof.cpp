// ZapProfile's process monitor and sampling profiler for Windows: no elevation, no ETW.
//
//   zapprof run OUT.tsv -- COMMAND...
//       Runs COMMAND in a job object and writes one row per process of the tree (wall, CPU, cycles, peak working
//       set, peak commit, I/O, image, command line) and a "#total" row (job wall, CPU, process count).
//   zapprof sample OUT.prof [--hz N] [--only a.exe,b.exe] [--stack-kb N] -- COMMAND...
//       The same rows (OUT.prof.tsv), plus a user-mode sampling profiler over every thread of the matching
//       processes, one sampler thread per process (a slow suspension in one process does not delay the
//       others): each tick (default 1000 Hz), every thread whose cycle counter advanced is suspended, its
//       registers and stack are copied, and it is resumed; the copy is unwound offline with the modules' x64
//       unwind tables (RtlVirtualUnwind on a local image mapping) and the sample is weighted by the thread's
//       cycles since the last tick. At exit the stacks are symbolized with dbghelp from the modules' PDBs (inline
//       frames included) and written as folded stacks:
//         F <id> <module> <function> <file> <line>       one frame (line = position inside that function)
//         S <cycles> <samples> <image> <pid> <id,...>      one unique stack of one process, root first
//       plus "#" lines with the sampler's own cost (time each thread spent suspended per sample).
//
// Build (build_zapprof.py): clang++ -O2 -std=c++20 -fms-runtime-lib=static zapprof.cpp -fuse-ld=lld -ldbghelp -lntdll
// The modules need unwind tables (Zap's debuginfo variant): the release recipe builds without them.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winternl.h>
#include <psapi.h>
#include <dbghelp.h>
#include <ctype.h>
#include <stdio.h>
#include <stdint.h>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

extern "C" NTSTATUS NTAPI NtGetNextThread(HANDLE, HANDLE, ACCESS_MASK, ULONG, ULONG, PHANDLE);

static double qpc_us() {
    static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1e6 / (double)f.QuadPart;
}
static uint64_t ft64(FILETIME f) { return ((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime; }
static std::string narrow(const wchar_t* w, int n = -1) {
    int len = WideCharToMultiByte(CP_UTF8, 0, w, n, nullptr, 0, nullptr, nullptr);
    std::string s(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, n, s.data(), len, nullptr, nullptr);
    if (n < 0 && !s.empty()) s.pop_back();
    return s;
}
static std::string clean(std::string s) {  // one TSV field
    for (char& c : s)
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return s;
}
static std::string base_name(const std::string& path) {
    size_t i = path.find_last_of("\\/");
    std::string b = i == std::string::npos ? path : path.substr(i + 1);
    for (char& c : b) c = (char)tolower((unsigned char)c);
    return b;
}

// ---- Local image mappings and the target processes' module lists ----

struct LocalModule {
    std::wstring path;
    uint8_t* base = nullptr;  // the image mapped (not loaded) into this process
    uint32_t size = 0;
    const RUNTIME_FUNCTION* pdata = nullptr;
    uint32_t count = 0;
};
// Reserved up front: the samplers read published entries while another sampler appends one under the lock.
static const size_t MAX_MODULES = 16384;
static std::vector<LocalModule> g_modules;
static std::unordered_map<std::wstring, int> g_module_index;
static std::mutex g_module_lock;

static int local_module(const std::wstring& path) {
    std::lock_guard<std::mutex> l(g_module_lock);
    auto it = g_module_index.find(path);
    if (it != g_module_index.end()) return it->second;
    LocalModule m;
    m.path = path;
    HMODULE h = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (h) {
        m.base = (uint8_t*)((uintptr_t)h & ~(uintptr_t)3);
        auto* nt = (IMAGE_NT_HEADERS64*)(m.base + ((IMAGE_DOS_HEADER*)m.base)->e_lfanew);
        m.size = nt->OptionalHeader.SizeOfImage;
        auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
        if (dir.VirtualAddress && dir.Size) {
            m.pdata = (const RUNTIME_FUNCTION*)(m.base + dir.VirtualAddress);
            m.count = dir.Size / sizeof(RUNTIME_FUNCTION);
        }
    }
    if (g_modules.size() == MAX_MODULES) {
        fprintf(stderr, "zapprof: more than %zu distinct modules\n", MAX_MODULES);
        ExitProcess(3);
    }
    g_modules.push_back(m);
    return g_module_index[path] = (int)g_modules.size() - 1;
}

static const RUNTIME_FUNCTION* find_function(const LocalModule& m, uint32_t rva) {
    const RUNTIME_FUNCTION* lo = m.pdata;
    const RUNTIME_FUNCTION* hi = m.pdata + m.count;
    while (lo < hi) {
        const RUNTIME_FUNCTION* mid = lo + (hi - lo) / 2;
        if (rva < mid->BeginAddress) hi = mid;
        else if (rva >= mid->EndAddress) lo = mid + 1;
        else return mid;
    }
    return nullptr;
}

struct RemoteModule {
    uint64_t base, size;
    int local;
};

struct Thread {
    HANDLE handle;
    uint64_t cycles;
    uint64_t stack_base;
    bool seen;
};

struct StackKey {
    std::vector<uint64_t> frames;  // leaf first
    bool operator==(const StackKey& o) const { return frames == o.frames; }
};
struct StackHash {
    size_t operator()(const StackKey& k) const {
        uint64_t h = 1469598103934665603ull;
        for (uint64_t f : k.frames) h = (h ^ f) * 1099511628211ull;
        return (size_t)h;
    }
};
struct StackValue { uint64_t cycles, samples; };

struct Process {
    DWORD pid = 0;
    HANDLE handle = nullptr, sampler = nullptr;
    std::string image, cmdline;
    double start_us = 0;
    bool sampled = false;
    volatile bool exited = false;
    std::vector<RemoteModule> modules;
    double modules_us = -1e18;
    std::vector<RemoteModule> seeds;  // known before the loader's list exists: the image and the system DLLs
    std::unordered_map<DWORD, Thread> threads;
    // The sampler's results and its own cost.
    std::unordered_map<StackKey, StackValue, StackHash> stacks;
    uint64_t samples = 0, truncated = 0, failed = 0, ticks = 0;
    double suspended_us = 0, busy_us = 0;
    uint64_t suspend_hist[64] = {};  // microseconds, log2 buckets
};

static void sort_modules(Process& p) {
    std::sort(p.modules.begin(), p.modules.end(), [](auto& a, auto& b) { return a.base < b.base; });
}

// A process sampled right after its creation has no loader module list yet (K32EnumProcessModulesEx fails or
// lists only some modules). Its executable is at the PEB's ImageBaseAddress, and ntdll, kernel32 and kernelbase
// are mapped at the same address in every process of a boot session, so take them from this process.
static void seed_modules(Process& p) {
    struct { NTSTATUS status; uint8_t* peb; ULONG_PTR affinity; LONG priority; ULONG_PTR pid, parent; } pbi{};
    uint64_t image = 0;
    wchar_t path[MAX_PATH * 2];
    DWORD len = MAX_PATH * 2;
    if (NtQueryInformationProcess(p.handle, ProcessBasicInformation, &pbi, sizeof pbi, nullptr) >= 0 &&
        ReadProcessMemory(p.handle, pbi.peb + 0x10, &image, 8, nullptr) && image &&
        QueryFullProcessImageNameW(p.handle, 0, path, &len)) {
        int local = local_module(path);
        p.seeds.push_back({image, g_modules[local].size, local});
    }
    for (const wchar_t* dll : {L"ntdll.dll", L"kernel32.dll", L"kernelbase.dll"}) {
        HMODULE h = GetModuleHandleW(dll);
        MODULEINFO mi;
        if (h && K32GetModuleInformation(GetCurrentProcess(), h, &mi, sizeof mi) &&
            K32GetModuleFileNameExW(GetCurrentProcess(), h, path, MAX_PATH * 2))
            p.seeds.push_back({(uint64_t)mi.lpBaseOfDll, mi.SizeOfImage, local_module(path)});
    }
    p.modules = p.seeds;
    sort_modules(p);
}

static void refresh_modules(Process& p) {
    double now = qpc_us();
    if (now - p.modules_us < 10000) return;
    p.modules_us = now;
    HMODULE mods[1024];
    DWORD need = 0;
    if (!K32EnumProcessModulesEx(p.handle, mods, sizeof mods, &need, LIST_MODULES_ALL)) return;
    p.modules.clear();
    for (DWORD i = 0; i < std::min<DWORD>(need / sizeof(HMODULE), 1024); i++) {
        MODULEINFO mi;
        wchar_t path[MAX_PATH * 2];
        if (!K32GetModuleInformation(p.handle, mods[i], &mi, sizeof mi)) continue;
        if (!K32GetModuleFileNameExW(p.handle, mods[i], path, MAX_PATH * 2)) continue;
        p.modules.push_back({(uint64_t)mi.lpBaseOfDll, mi.SizeOfImage, local_module(path)});
    }
    for (const RemoteModule& s : p.seeds) {
        bool listed = false;
        for (const RemoteModule& m : p.modules) listed |= m.base == s.base;
        if (!listed) p.modules.push_back(s);
    }
    sort_modules(p);
}

static const RemoteModule* find_module(Process& p, uint64_t address, bool refresh) {
    for (int pass = 0; pass < 2; pass++) {
        auto it = std::upper_bound(p.modules.begin(), p.modules.end(), address,
                                   [](uint64_t a, const RemoteModule& m) { return a < m.base; });
        if (it != p.modules.begin() && address < (it - 1)->base + (it - 1)->size) return &*(it - 1);
        if (!refresh || pass) return nullptr;
        refresh_modules(p);
    }
    return nullptr;
}

// ---- Unwinding a stack copy ----

// Frame key: local module index << 40 | rva (return addresses minus one); unknown: 0xFFFFFF << 40 | low bits.
static const uint64_t UNKNOWN = 0xFFFFFFull << 40;

struct Snapshot {
    CONTEXT ctx;
    uint64_t lo;  // the target's Rsp at the sample
    size_t n;     // bytes copied from [lo, lo + n)
};

// One RtlVirtualUnwind step on a local mapping, guarded: a corrupt stack must not take the profiler down.
static bool unwind_step(const LocalModule& m, const RUNTIME_FUNCTION* fe, uint32_t rva, CONTEXT* c) {
    __try {
        PVOID handler_data;
        DWORD64 frame;
        c->Rip = (DWORD64)(m.base + rva);
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, (DWORD64)m.base, c->Rip, (PRUNTIME_FUNCTION)fe, c, &handler_data,
                         &frame, nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static int unwind(Process& p, const Snapshot& s, const uint8_t* buf, uint64_t* frames, int max) {
    CONTEXT c = s.ctx;
    uint64_t lb = (uint64_t)buf, le = lb + s.n;
    auto local = [&](DWORD64& r) {
        if (r >= s.lo && r < s.lo + s.n) r = r - s.lo + lb;
    };
    int n = 0;
    uint64_t rip = c.Rip;
    local(c.Rsp);
    for (; n < max && rip; n++) {
        const RemoteModule* rm = find_module(p, rip, true);
        if (!rm || !g_modules[rm->local].base) {
            frames[n++] = UNKNOWN | (rip & 0xFFFFFFFFFFull);
            break;
        }
        const LocalModule& m = g_modules[rm->local];
        uint32_t rva = (uint32_t)(rip - rm->base);
        frames[n] = ((uint64_t)rm->local << 40) | (n ? rva - 1 : rva);
        DWORD64* regs = &c.Rax;
        for (int r = 0; r < 16; r++)
            if (r != 4) local(regs[r]);
        uint64_t sp = c.Rsp;
        if (sp < lb || sp + 8 > le) { n++; break; }
        const RUNTIME_FUNCTION* fe = m.pdata ? find_function(m, n ? rva - 1 : rva) : nullptr;
        if (fe) {
            if (!unwind_step(m, fe, rva, &c)) { n++; break; }
        } else {  // a leaf without unwind data: the return address is on top
            c.Rip = *(const uint64_t*)sp;
            c.Rsp = sp + 8;
        }
        if (c.Rsp <= sp && fe) { n++; break; }
        rip = c.Rip;
    }
    return n;
}

// ---- The monitor and the sampler ----

static std::mutex g_lock;
static std::vector<Process*> g_processes;
static std::vector<std::string> g_only;
static bool g_sample = false;
static int g_hz = 1000;
static double g_t0;

static void refresh_threads(Process& p) {
    for (auto& t : p.threads) t.second.seen = false;
    HANDLE prev = nullptr, h;
    while (NtGetNextThread(p.handle, prev, THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION,
                           0, 0, &h) >= 0) {
        if (prev) CloseHandle(prev);
        prev = h;
        DWORD tid = GetThreadId(h);
        auto it = p.threads.find(tid);
        if (it != p.threads.end()) {
            it->second.seen = true;
            continue;
        }
        HANDLE dup;
        DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &dup, 0, FALSE, DUPLICATE_SAME_ACCESS);
        struct { NTSTATUS status; PVOID teb; CLIENT_ID id; KAFFINITY affinity; LONG priority, base; } tbi{};
        uint64_t stack_base = 0;
        if (NtQueryInformationThread(dup, (THREADINFOCLASS)0, &tbi, sizeof tbi, nullptr) >= 0 && tbi.teb)
            ReadProcessMemory(p.handle, (uint8_t*)tbi.teb + 8, &stack_base, 8, nullptr);
        ULONG64 cycles = 0;
        QueryThreadCycleTime(dup, &cycles);
        p.threads[tid] = {dup, cycles, stack_base, true};
    }
    if (prev) CloseHandle(prev);
    for (auto it = p.threads.begin(); it != p.threads.end();)
        if (!it->second.seen) { CloseHandle(it->second.handle); it = p.threads.erase(it); }
        else ++it;
}

static size_t g_stack_max = 1 << 20;

static void sample_process(Process& p, uint8_t* buf, uint64_t* frames) {
    for (auto& [tid, t] : p.threads) {
        ULONG64 cycles = 0;
        if (!QueryThreadCycleTime(t.handle, &cycles) || cycles == t.cycles) continue;
        uint64_t weight = cycles - t.cycles;
        t.cycles = cycles;
        if (!t.stack_base) continue;
        Snapshot s;
        s.ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
        double a = qpc_us();
        if (SuspendThread(t.handle) == (DWORD)-1) continue;
        bool ok = GetThreadContext(t.handle, &s.ctx) != 0;
        SIZE_T got = 0;
        if (ok && s.ctx.Rsp < t.stack_base) {
            s.lo = s.ctx.Rsp;
            s.n = (size_t)std::min<uint64_t>(t.stack_base - s.ctx.Rsp, g_stack_max);
            if (t.stack_base - s.ctx.Rsp > g_stack_max) p.truncated++;
            ok = ReadProcessMemory(p.handle, (void*)s.lo, buf, s.n, &got) && got == s.n;
        } else {
            ok = false;
        }
        ResumeThread(t.handle);
        double d = qpc_us() - a;
        p.suspended_us += d;
        p.suspend_hist[std::min(63, (int)std::log2(std::max(1.0, d)))]++;
        if (!ok) { p.failed++; continue; }
        int n = unwind(p, s, buf, frames, 512);
        auto& v = p.stacks[StackKey{std::vector<uint64_t>(frames, frames + n)}];
        v.cycles += weight;
        v.samples++;
        p.samples++;
    }
}

static DWORD WINAPI sampler(void* arg) {
    Process& p = *(Process*)arg;
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    LARGE_INTEGER due;
    due.QuadPart = -10000000ll / g_hz;
    SetWaitableTimer(timer, &due, std::max(1, 1000 / g_hz), nullptr, nullptr, FALSE);
    std::vector<uint8_t> buf(g_stack_max);
    std::vector<uint64_t> frames(512);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    seed_modules(p);
    while (!p.exited) {
        WaitForSingleObject(timer, INFINITE);
        double a = qpc_us();
        if (p.ticks % 16 == 0 || p.threads.empty()) refresh_threads(p);
        sample_process(p, buf.data(), frames.data());
        p.ticks++;
        p.busy_us += qpc_us() - a;
    }
    CloseHandle(timer);
    return 0;
}

static bool matches(const std::string& image) {
    if (g_only.empty()) return true;
    for (auto& o : g_only)
        if (o == image) return true;
    return false;
}

static void open_process(DWORD pid, HANDLE given) {
    auto* p = new Process;
    p->pid = pid;
    p->start_us = qpc_us() - g_t0;
    p->handle = given ? given
                      : OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE, FALSE, pid);
    if (!p->handle) {
        p->image = "?";
        p->exited = true;
    } else {
        wchar_t path[MAX_PATH * 2];
        DWORD len = MAX_PATH * 2;
        if (QueryFullProcessImageNameW(p->handle, 0, path, &len)) p->image = base_name(narrow(path));
        std::vector<uint8_t> cl(65536);
        ULONG ret = 0;
        if (NtQueryInformationProcess(p->handle, (PROCESSINFOCLASS)60, cl.data(), (ULONG)cl.size(), &ret) >= 0) {
            auto* us = (UNICODE_STRING*)cl.data();
            p->cmdline = clean(narrow(us->Buffer, us->Length / 2));
        }
        p->sampled = g_sample && matches(p->image);
    }
    {
        std::lock_guard<std::mutex> l(g_lock);
        g_processes.push_back(p);
    }
    if (p->sampled) p->sampler = CreateThread(nullptr, 0, sampler, p, 0, nullptr);
}

static void close_process(FILE* out, DWORD pid) {
    Process* p = nullptr;
    {
        std::lock_guard<std::mutex> l(g_lock);
        for (Process* q : g_processes)
            if (q->pid == pid && !q->exited) { p = q; break; }
        if (!p) return;
        p->exited = true;
    }
    if (p->sampler) WaitForSingleObject(p->sampler, INFINITE);
    FILETIME c, e, k, u;
    GetProcessTimes(p->handle, &c, &e, &k, &u);
    ULONG64 cycles = 0;
    QueryProcessCycleTime(p->handle, &cycles);
    PROCESS_MEMORY_COUNTERS_EX mc{};
    K32GetProcessMemoryInfo(p->handle, (PROCESS_MEMORY_COUNTERS*)&mc, sizeof mc);
    IO_COUNTERS io{};
    GetProcessIoCounters(p->handle, &io);
    fprintf(out, "%lu\t%.1f\t%.1f\t%.1f\t%.1f\t%llu\t%llu\t%llu\t%lu\t%llu\t%llu\t%s\t%s\n", p->pid,
            p->start_us / 1000, (ft64(e) - ft64(c)) / 1e4, ft64(u) / 1e4, ft64(k) / 1e4, cycles,
            (unsigned long long)mc.PeakWorkingSetSize / 1024, (unsigned long long)mc.PeakPagefileUsage / 1024,
            mc.PageFaultCount, io.ReadTransferCount, io.WriteTransferCount, p->image.c_str(), p->cmdline.c_str());
}

// ---- Symbolization ----

static void write_profile(const char* path, int hz, double wall_ms) {
    HANDLE sym = (HANDLE)(uintptr_t)0x5A50;
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES | SYMOPT_FAIL_CRITICAL_ERRORS |
                  SYMOPT_NO_PROMPTS | SYMOPT_INCLUDE_32BIT_MODULES);
    SymInitializeW(sym, L"", FALSE);
    const uint64_t SPAN = 1ull << 32;
    for (size_t i = 0; i < g_modules.size(); i++)
        if (g_modules[i].base)
            SymLoadModuleExW(sym, nullptr, g_modules[i].path.c_str(), nullptr, (DWORD64)(0x100000000ull + i * SPAN),
                             g_modules[i].size, nullptr, 0);
    // A frame key expands to physical function + inline chain (outermost first).
    std::unordered_map<uint64_t, std::vector<int>> expand;
    std::unordered_map<std::string, int> frame_ids;
    std::vector<std::string> frame_rows;
    auto frame_id = [&](const std::string& module, const std::string& fn, const std::string& file, DWORD line) {
        std::string row = module + "\t" + clean(fn) + "\t" + clean(file) + "\t" + std::to_string(line);
        auto it = frame_ids.find(row);
        if (it != frame_ids.end()) return it->second;
        frame_rows.push_back(row);
        return frame_ids[row] = (int)frame_rows.size() - 1;
    };
    alignas(SYMBOL_INFOW) uint8_t symbuf[sizeof(SYMBOL_INFOW) + 4096 * sizeof(wchar_t)];
    auto* si = (SYMBOL_INFOW*)symbuf;
    auto resolve = [&](uint64_t key) -> const std::vector<int>& {
        auto it = expand.find(key);
        if (it != expand.end()) return it->second;
        std::vector<int> ids;
        uint32_t mi = (uint32_t)(key >> 40);
        if ((key & UNKNOWN) == UNKNOWN || mi >= g_modules.size()) {
            ids.push_back(frame_id("?", "?", "", 0));
            return expand[key] = ids;
        }
        std::string module = base_name(narrow(g_modules[mi].path.c_str()));
        DWORD64 addr = 0x100000000ull + mi * SPAN + (key & 0xFFFFFFFFFFull);
        DWORD64 disp = 0;
        DWORD ldisp = 0;
        IMAGEHLP_LINEW64 line{sizeof line};
        si->SizeOfStruct = sizeof(SYMBOL_INFOW);
        si->MaxNameLen = 4096;
        std::string fn = SymFromAddrW(sym, addr, &disp, si) ? narrow(si->Name) : "?";
        std::vector<std::pair<std::string, std::pair<std::string, DWORD>>> chain;  // innermost first
        DWORD inlines = SymAddrIncludeInlineTrace(sym, addr);
        DWORD ctx = 0, index = 0;
        if (inlines && SymQueryInlineTrace(sym, addr, 0, addr, addr, &ctx, &index)) {
            for (DWORD i = 0; i < inlines; i++) {
                si->SizeOfStruct = sizeof(SYMBOL_INFOW);
                si->MaxNameLen = 4096;
                std::string name = SymFromInlineContextW(sym, addr, ctx + i, &disp, si) ? narrow(si->Name) : "?";
                std::string file;
                DWORD ln = 0;
                if (SymGetLineFromInlineContextW(sym, addr, ctx + i, 0, &ldisp, &line)) {
                    file = narrow(line.FileName);
                    ln = line.LineNumber;
                }
                chain.push_back({name, {file, ln}});
            }
        }
        std::string file;
        DWORD ln = 0;
        // The physical frame's line: where its own code (the outermost inline call site) sits.
        if (inlines && SymGetLineFromInlineContextW(sym, addr, ctx + inlines, 0, &ldisp, &line)) {
            file = narrow(line.FileName);
            ln = line.LineNumber;
        } else if (SymGetLineFromAddrW64(sym, addr, &ldisp, &line)) {
            file = narrow(line.FileName);
            ln = line.LineNumber;
        }
        ids.push_back(frame_id(module, fn, file, ln));
        for (size_t i = chain.size(); i-- > 0;)
            ids.push_back(frame_id(module, chain[i].first, chain[i].second.first, chain[i].second.second));
        return expand[key] = ids;
    };
    std::vector<std::string> stack_rows;
    uint64_t samples = 0, failed = 0, truncated = 0, ticks = 0, hist[64] = {};
    double suspended = 0, busy = 0, sampled_wall = 0;
    for (Process* p : g_processes) {
        if (!p->sampled) continue;
        for (auto& [key, value] : p->stacks) {
            std::string ids;
            for (size_t i = key.frames.size(); i-- > 0;)
                for (int id : resolve(key.frames[i])) ids += (ids.empty() ? "" : ",") + std::to_string(id);
            stack_rows.push_back("S\t" + std::to_string(value.cycles) + "\t" + std::to_string(value.samples) +
                                 "\t" + p->image + "\t" + std::to_string(p->pid) + "\t" + ids);
        }
        samples += p->samples, failed += p->failed, truncated += p->truncated, ticks += p->ticks;
        suspended += p->suspended_us, busy += p->busy_us;
        FILETIME c, e, k, u;
        if (GetProcessTimes(p->handle, &c, &e, &k, &u)) sampled_wall += (ft64(e) - ft64(c)) / 1e4;
        for (int i = 0; i < 64; i++) hist[i] += p->suspend_hist[i];
    }
    FILE* out = fopen(path, "wb");
    uint64_t total = 0, half = 0, p99 = 0;
    for (uint64_t h : hist) total += h;
    int p50b = 0, p99b = 0;
    for (int i = 0; i < 64; i++) {
        half += hist[i];
        p99 += hist[i];
        if (half * 2 < total) p50b = i + 1;
        if (p99 * 100 < total * 99) p99b = i + 1;
    }
    // ticks / sampled process wall time = the rate each sampler achieved; suspended = the time sampled threads
    // spent stopped by the sampler (an upper bound of its overhead on them).
    fprintf(out, "# zapprof hz=%d wall_ms=%.1f sampled_process_wall_ms=%.1f ticks=%llu achieved_hz=%.0f "
                 "samples=%llu failed=%llu truncated=%llu\n",
            hz, wall_ms, sampled_wall, ticks, sampled_wall ? ticks / (sampled_wall / 1000) : 0.0, samples, failed,
            truncated);
    fprintf(out, "# suspended_ms=%.1f suspended_us_mean=%.1f suspended_us_p50<%d suspended_us_p99<%d "
                 "sampler_busy_ms=%.1f\n",
            suspended / 1000, total ? suspended / (double)total : 0.0, 1 << p50b, 1 << p99b, busy / 1000);
    for (size_t i = 0; i < frame_rows.size(); i++) fprintf(out, "F\t%zu\t%s\n", i, frame_rows[i].c_str());
    for (auto& r : stack_rows) fprintf(out, "%s\n", r.c_str());
    fclose(out);
    SymCleanup(sym);
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: zapprof run OUT.tsv -- COMMAND... | zapprof sample OUT.prof [--hz N] "
                        "[--only a.exe,b.exe] [--stack-kb N] -- COMMAND...\n");
        return 2;
    }
    bool sample = wcscmp(argv[1], L"sample") == 0;
    std::string out_path = narrow(argv[2]);
    g_sample = sample;
    g_modules.reserve(MAX_MODULES);
    int i = 3;
    for (; i < argc && wcscmp(argv[i], L"--"); i++) {
        if (!wcscmp(argv[i], L"--hz")) g_hz = _wtoi(argv[++i]);
        else if (!wcscmp(argv[i], L"--stack-kb")) g_stack_max = (size_t)_wtoi(argv[++i]) * 1024;
        else if (!wcscmp(argv[i], L"--only")) {
            std::string list = narrow(argv[++i]);
            for (size_t a = 0, b; a <= list.size(); a = b + 1) {
                b = list.find(',', a);
                if (b == std::string::npos) b = list.size();
                if (b > a) g_only.push_back(base_name(list.substr(a, b - a)));
            }
        }
    }
    if (i + 1 >= argc) return 2;
    // The command line after "--", as the caller's shell quoted it.
    std::wstring cmd;
    const wchar_t* full = GetCommandLineW();
    const wchar_t* dd = wcsstr(full, L" -- ");
    cmd = dd ? dd + 4 : argv[i + 1];

    std::string tsv = sample ? out_path + ".tsv" : out_path;
    FILE* out = fopen(tsv.c_str(), "wb");
    if (!out) return 2;
    fprintf(out, "pid\tstart_ms\twall_ms\tuser_ms\tkernel_ms\tcycles\tpeak_ws_kb\tpeak_commit_kb\tfaults\tread_b\t"
                 "write_b\timage\tcmdline\n");
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    HANDLE port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1);
    JOBOBJECT_ASSOCIATE_COMPLETION_PORT acp{job, port};
    SetInformationJobObject(job, JobObjectAssociateCompletionPortInformation, &acp, sizeof acp);
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi;
    g_t0 = qpc_us();
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED, nullptr, nullptr, &si, &pi)) {
        fprintf(stderr, "zapprof: cannot start: %ls (%lu)\n", cmd.c_str(), GetLastError());
        return 2;
    }
    AssignProcessToJobObject(job, pi.hProcess);
    open_process(pi.dwProcessId, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    DWORD msg;
    ULONG_PTR key;
    LPOVERLAPPED ov;
    while (GetQueuedCompletionStatus(port, &msg, &key, &ov, INFINITE)) {
        DWORD pid = (DWORD)(uintptr_t)ov;
        if (msg == JOB_OBJECT_MSG_NEW_PROCESS && pid != pi.dwProcessId) open_process(pid, nullptr);
        else if (msg == JOB_OBJECT_MSG_EXIT_PROCESS || msg == JOB_OBJECT_MSG_ABNORMAL_EXIT_PROCESS)
            close_process(out, pid);
        else if (msg == JOB_OBJECT_MSG_ACTIVE_PROCESS_ZERO) break;
    }
    double wall = (qpc_us() - g_t0) / 1000;
    std::vector<DWORD> left;
    for (Process* p : g_processes)
        if (!p->exited) left.push_back(p->pid);
    for (DWORD pid : left) close_process(out, pid);
    JOBOBJECT_BASIC_AND_IO_ACCOUNTING_INFORMATION acc{};
    QueryInformationJobObject(job, JobObjectBasicAndIoAccountingInformation, &acc, sizeof acc, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION ext{};
    QueryInformationJobObject(job, JobObjectExtendedLimitInformation, &ext, sizeof ext, nullptr);
    size_t unopened = 0;
    for (Process* p : g_processes) unopened += p->image == "?";
    fprintf(out, "#total\twall_ms=%.1f\tuser_ms=%.1f\tkernel_ms=%.1f\tprocesses=%lu\tunopened=%zu\t"
                 "peak_process_commit_kb=%llu\tpeak_job_commit_kb=%llu\n",
            wall, acc.BasicInfo.TotalUserTime.QuadPart / 1e4, acc.BasicInfo.TotalKernelTime.QuadPart / 1e4,
            acc.BasicInfo.TotalProcesses, unopened, (unsigned long long)ext.PeakProcessMemoryUsed / 1024,
            (unsigned long long)ext.PeakJobMemoryUsed / 1024);
    fclose(out);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    if (sample) write_profile(out_path.c_str(), g_hz, wall);
    return (int)code;
}
