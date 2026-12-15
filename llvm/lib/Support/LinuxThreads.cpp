//===- LinuxThreads.cpp - Threads, TLS, errno and exit without libc -------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The part of the C library a static Linux image of Zap needs for its
// threads (Unix/Entry.inc's _start calls startMainThread first):
// - thread-local storage: each thread's block, laid out as the x86-64 ABI's
//   variant II (the TLS segment's image below the thread pointer, a thread
//   control block at it whose first word points to itself), set with
//   arch_prctl; __tls_get_addr for the one module;
// - the pthread functions libstdc++'s headers and Support call: threads on
//   clone with their stack, TLS block and control block in one mapping,
//   joined through the kernel's clearing of the thread id; mutexes (normal
//   and recursive) and condition variables on futexes, in the storage of
//   glibc's types, whose zero (static) initializers they accept;
// - errno, thread_local destructors (__cxa_thread_atexit_impl), and
//   __libc_single_threaded, which libstdc++ reads;
// - exit, atexit, __cxa_atexit and abort, as glibc orders them: the calling
//   thread's thread_local destructors, the registered functions in reverse,
//   .fini_array in reverse, then exit_group.
//
//===----------------------------------------------------------------------===//

#if defined(__linux__) && defined(__x86_64__)

#include "LinuxSyscalls.h"
#include <atomic>
#include <cerrno>
#include <climits>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <elf.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

using llvm::linux::syscall6;
using llvm::linux::syscallFailed;

extern "C" void rpmalloc_thread_finalize(int ReleaseCaches);

namespace {
long sys(long Number, long A = 0, long B = 0, long C = 0, long D = 0,
         long E = 0, long F = 0) {
  return syscall6(Number, A, B, C, D, E, F);
}
template <typename T> long arg(T *Pointer) {
  return reinterpret_cast<long>(Pointer);
}

constexpr long KernelSigsetSize = 8;
constexpr unsigned long AllSignals = ~0ul;
constexpr int FutexWait = 0, FutexWake = 1, FutexPrivate = 128;

void futexWait(volatile void *Address, int Expected, bool Private = true) {
  sys(SYS_futex, arg(Address), FutexWait | (Private ? FutexPrivate : 0),
      Expected);
}
void futexWake(volatile void *Address, int Count) {
  sys(SYS_futex, arg(Address), FutexWake | FutexPrivate, Count);
}

struct Destructor {
  void (*Function)(void *);
  void *Object;
  Destructor *Next;
};

enum : int { Joinable, Detached, Exited };

/// A thread's control block, at its thread pointer (fs:0). The first three
/// words and the stack guard are where the x86-64 ABI and glibc's code put
/// them: the self pointer at 0, the stack protector's guard at 0x28.
struct alignas(64) Thread {
  Thread *Self;
  void *Vector;
  Thread *Header;
  uintptr_t Reserved[2];
  uintptr_t StackGuard;
  uintptr_t PointerGuard;
  /// The kernel's id of the thread; the kernel sets it at the start
  /// (CLONE_PARENT_SETTID) and clears and wakes it at the end
  /// (CLONE_CHILD_CLEARTID).
  volatile int Tid;
  std::atomic<int> State;
  void *(*Start)(void *);
  void *Argument;
  void *Result;
  char *Mapping;
  size_t MappingSize;
  Destructor *Destructors;
  unsigned long SignalMask;
};
static_assert(offsetof(Thread, StackGuard) == 0x28, "the ABI's stack guard");

/// The TLS segment (PT_TLS) of the image: the template, the size of the
/// block below the thread pointer and the alignment of the thread pointer.
const char *TlsImage;
size_t TlsFileSize, TlsMemorySize, TlsBlockSize;
size_t TlsAlignment = alignof(Thread);
size_t PageSize = 4096;
size_t DefaultStackSize;

size_t alignTo(size_t Value, size_t Alignment) {
  return (Value + Alignment - 1) & ~(Alignment - 1);
}

/// The bytes a thread's TLS block and control block take.
size_t tlsAreaSize() {
  return TlsBlockSize + TlsAlignment + sizeof(Thread);
}

/// Lays out a TLS block and control block in Area (zeroed memory of
/// tlsAreaSize() bytes) and returns the thread pointer.
Thread *makeThreadArea(char *Area) {
  auto Pointer = alignTo(uintptr_t(Area) + TlsBlockSize, TlsAlignment);
  auto *T = reinterpret_cast<Thread *>(Pointer);
  if (TlsFileSize)
    memcpy(reinterpret_cast<char *>(Pointer) - TlsBlockSize, TlsImage,
           TlsFileSize);
  T->Self = T;
  T->Header = T;
  return T;
}

Thread *currentThread() {
  Thread *T;
  __asm__("mov %%fs:0, %0" : "=r"(T));
  return T;
}

// thread_local destructors, run when their thread ends (exit for the main
// thread).
void runDestructors(Thread *T) {
  while (Destructor *D = T->Destructors) {
    T->Destructors = D->Next;
    D->Function(D->Object);
    free(D);
  }
}
} // namespace

extern "C" {
/// LinuxLibc.cpp's clone: returns in the parent; the child, on Stack, calls
/// Function(Argument) and ends the thread with its result.
long zapClone(unsigned long Flags, void *Stack, volatile int *ParentTid,
              volatile int *ChildTid, void *Tls, int (*Function)(void *),
              void *Argument) __attribute__((visibility("hidden")));
/// Unmaps the calling thread's own mapping and ends the thread, without a
/// stack between the two.
[[noreturn]] void zapUnmapAndExit(void *Mapping, size_t Size)
    __attribute__((visibility("hidden")));
}

__asm__(".text\n"
        ".globl zapUnmapAndExit\n"
        ".hidden zapUnmapAndExit\n"
        ".type zapUnmapAndExit,@function\n"
        "zapUnmapAndExit:\n"
        "  mov $11, %eax\n" // munmap(mapping, size)
        "  syscall\n"
        "  xor %edi, %edi\n"
        "  mov $60, %eax\n"
        "  syscall\n"
        "  hlt\n"
        ".size zapUnmapAndExit, .-zapUnmapAndExit\n");

namespace llvm {
namespace linux {
/// Sets up the main thread's TLS block from the image's program headers
/// (the auxiliary vector's AT_PHDR and AT_PHNUM) before any code reads a
/// thread-local variable, errno included.
void startMainThread(const unsigned long *Auxv) {
  const Elf64_Phdr *Headers = nullptr;
  size_t Count = 0;
  const unsigned char *Random = nullptr;
  for (const unsigned long *Entry = Auxv; Entry[0] != AT_NULL; Entry += 2) {
    if (Entry[0] == AT_PHDR)
      Headers = reinterpret_cast<const Elf64_Phdr *>(Entry[1]);
    else if (Entry[0] == AT_PHNUM)
      Count = Entry[1];
    else if (Entry[0] == AT_PAGESZ)
      PageSize = Entry[1];
    else if (Entry[0] == AT_RANDOM)
      Random = reinterpret_cast<const unsigned char *>(Entry[1]);
  }
  uintptr_t Bias = 0;
  for (size_t I = 0; I < Count; ++I)
    if (Headers[I].p_type == PT_PHDR)
      Bias = uintptr_t(Headers) - Headers[I].p_vaddr;
  for (size_t I = 0; I < Count; ++I) {
    if (Headers[I].p_type != PT_TLS)
      continue;
    TlsImage = reinterpret_cast<const char *>(Bias + Headers[I].p_vaddr);
    TlsFileSize = Headers[I].p_filesz;
    TlsMemorySize = Headers[I].p_memsz;
    size_t Align = Headers[I].p_align ? Headers[I].p_align : 1;
    TlsBlockSize = alignTo(TlsMemorySize, Align);
    if (Align > TlsAlignment)
      TlsAlignment = Align;
  }
  long Area = sys(SYS_mmap, 0, long(alignTo(tlsAreaSize(), PageSize)),
                  PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (syscallFailed(Area))
    sys(SYS_exit_group, 127);
  Thread *Main = makeThreadArea(reinterpret_cast<char *>(Area));
  Main->Tid = int(sys(SYS_gettid));
  Main->State.store(Joinable, std::memory_order_relaxed);
  // The stack protector's guard as glibc makes it: AT_RANDOM's first word
  // with its low byte zero.
  if (Random) {
    memcpy(&Main->StackGuard, Random, sizeof Main->StackGuard);
    Main->StackGuard &= ~uintptr_t(0xff);
  }
  sys(SYS_arch_prctl, 0x1002 /* ARCH_SET_FS */, arg(Main));
}
} // namespace linux
} // namespace llvm

extern "C" {

char __libc_single_threaded = 1;

int *__errno_location() noexcept {
  static thread_local int Error;
  return &Error;
}

/// The address of a thread-local variable of the image (module 1) in the
/// calling thread. The linker relaxes the calls to it in a static image.
void *__tls_get_addr(const unsigned long *Index) {
  return reinterpret_cast<char *>(currentThread()) - TlsBlockSize + Index[1];
}

int __cxa_thread_atexit_impl(void (*Function)(void *), void *Object,
                             void *) noexcept {
  auto *D = static_cast<Destructor *>(malloc(sizeof(Destructor)));
  if (!D)
    return -1;
  Thread *T = currentThread();
  *D = {Function, Object, T->Destructors};
  T->Destructors = D;
  return 0;
}

// Threads.

static int runThread(void *Argument) {
  auto *T = static_cast<Thread *>(Argument);
  sys(SYS_rt_sigprocmask, SIG_SETMASK, arg(&T->SignalMask), 0,
      KernelSigsetSize);
  T->Result = T->Start(T->Argument);
  runDestructors(T);
  rpmalloc_thread_finalize(1);
  int Expected = Joinable;
  if (T->State.compare_exchange_strong(Expected, Exited))
    return 0; // The joiner (or a later detach) unmaps the thread.
  // Detached: no one waits. The kernel must not clear the id in memory
  // that is about to be unmapped.
  sys(SYS_set_tid_address, 0);
  zapUnmapAndExit(T->Mapping, T->MappingSize);
}

int pthread_attr_init(pthread_attr_t *Attributes) noexcept {
  memset(Attributes, 0, sizeof *Attributes);
  return 0;
}

int pthread_attr_destroy(pthread_attr_t *) noexcept { return 0; }

/// The stack size lives in the first word of the attributes.
int pthread_attr_setstacksize(pthread_attr_t *Attributes,
                              size_t Size) noexcept {
  if (Size < 16384) // PTHREAD_STACK_MIN
    return EINVAL;
  memcpy(Attributes, &Size, sizeof Size);
  return 0;
}

int pthread_attr_getstacksize(const pthread_attr_t *Attributes,
                              size_t *Size) noexcept {
  memcpy(Size, Attributes, sizeof *Size);
  if (!*Size)
    *Size = DefaultStackSize;
  return 0;
}

/// The default stack as glibc's: the stack limit (RLIMIT_STACK), else 2 MiB
/// when it is unlimited or tiny.
static size_t defaultStackSize() {
  if (!DefaultStackSize) {
    struct rlimit_ {
      unsigned long Current, Maximum;
    } Limit;
    size_t Size = 2 * 1024 * 1024;
    if (!syscallFailed(sys(SYS_getrlimit, 3 /* RLIMIT_STACK */,
                           arg(&Limit))) &&
        Limit.Current != ~0ul && Limit.Current >= 16384)
      Size = alignTo(Limit.Current, PageSize);
    DefaultStackSize = Size;
  }
  return DefaultStackSize;
}

int pthread_create(pthread_t *Result, const pthread_attr_t *Attributes,
                   void *(*Start)(void *), void *Argument) noexcept {
  size_t StackSize = 0;
  if (Attributes)
    memcpy(&StackSize, Attributes, sizeof StackSize);
  StackSize = alignTo(StackSize ? StackSize : defaultStackSize(), PageSize);
  // The guard page, the stack, then the TLS block and control block.
  size_t Size = PageSize + StackSize + alignTo(tlsAreaSize(), PageSize);
  long Mapping = sys(SYS_mmap, 0, long(Size), PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
  if (syscallFailed(Mapping))
    return EAGAIN;
  char *Base = reinterpret_cast<char *>(Mapping);
  sys(SYS_mprotect, Mapping, long(PageSize), PROT_NONE);
  Thread *T = makeThreadArea(Base + PageSize + StackSize);
  T->StackGuard = currentThread()->StackGuard;
  T->State.store(Joinable, std::memory_order_relaxed);
  T->Start = Start;
  T->Argument = Argument;
  T->Mapping = Base;
  T->MappingSize = Size;
  __libc_single_threaded = 0;
  // The new thread starts with every signal blocked and then takes the
  // creator's mask, as glibc's do.
  sys(SYS_rt_sigprocmask, SIG_SETMASK, arg(&AllSignals), arg(&T->SignalMask),
      KernelSigsetSize);
  unsigned long Flags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND |
                        CLONE_THREAD | CLONE_SYSVSEM | CLONE_SETTLS |
                        CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID;
  long Tid = zapClone(Flags, Base + PageSize + StackSize, &T->Tid, &T->Tid, T,
                      runThread, T);
  sys(SYS_rt_sigprocmask, SIG_SETMASK, arg(&T->SignalMask), 0,
      KernelSigsetSize);
  if (syscallFailed(Tid)) {
    sys(SYS_munmap, Mapping, long(Size));
    return EAGAIN;
  }
  *Result = reinterpret_cast<pthread_t>(T);
  return 0;
}

/// Waits until the thread has ended and the kernel has cleared its id.
static void waitForEnd(Thread *T) {
  for (int Tid; (Tid = T->Tid) != 0;)
    futexWait(&T->Tid, Tid, /*Private=*/false);
}

int pthread_join(pthread_t Handle, void **Result) {
  auto *T = reinterpret_cast<Thread *>(Handle);
  if (T == currentThread())
    return EDEADLK;
  if (T->State.load() == Detached)
    return EINVAL;
  waitForEnd(T);
  if (Result)
    *Result = T->Result;
  sys(SYS_munmap, arg(T->Mapping), long(T->MappingSize));
  return 0;
}

int pthread_detach(pthread_t Handle) noexcept {
  auto *T = reinterpret_cast<Thread *>(Handle);
  int Expected = Joinable;
  if (T->State.compare_exchange_strong(Expected, Detached))
    return 0;
  if (Expected != Exited)
    return EINVAL;
  waitForEnd(T); // It ended unjoined: its resources are the detacher's.
  sys(SYS_munmap, arg(T->Mapping), long(T->MappingSize));
  return 0;
}

pthread_t pthread_self() noexcept {
  return reinterpret_cast<pthread_t>(currentThread());
}

/// The thread's name (at most 15 bytes): prctl for the calling thread, else
/// the thread's comm file, as glibc's.
int pthread_setname_np(pthread_t Handle, const char *Name) noexcept {
  size_t Length = strlen(Name);
  if (Length > 15)
    return ERANGE;
  auto *T = reinterpret_cast<Thread *>(Handle);
  if (T == currentThread())
    return int(-sys(SYS_prctl, 15 /* PR_SET_NAME */, arg(Name)));
  char Path[48] = "/proc/self/task/";
  char *P = Path + strlen(Path);
  char Digits[12];
  int N = 0;
  for (unsigned Tid = unsigned(T->Tid); Tid || !N; Tid /= 10)
    Digits[N++] = char('0' + Tid % 10);
  while (N)
    *P++ = Digits[--N];
  memcpy(P, "/comm", 6);
  long Fd = sys(SYS_openat, AT_FDCWD, arg(Path), O_RDWR | O_CLOEXEC);
  if (syscallFailed(Fd))
    return int(-Fd);
  long Written = sys(SYS_write, Fd, arg(Name), long(Length));
  sys(SYS_close, Fd);
  if (syscallFailed(Written))
    return int(-Written);
  return Written == long(Length) ? 0 : EIO;
}

/// fork as glibc's: the child's copy of the thread's control block gets the
/// child's id.
pid_t fork() noexcept {
  long Pid = sys(SYS_clone, CLONE_CHILD_SETTID | SIGCHLD, 0, 0,
                 arg(&currentThread()->Tid), 0);
  if (syscallFailed(Pid)) {
    errno = int(-Pid);
    return -1;
  }
  return pid_t(Pid);
}

// Mutexes: __lock is 0 (free), 1 (held) or 2 (held, maybe waiters); a
// recursive mutex (__kind 1, PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP) also
// counts its owner's locks.

static void lockWord(volatile int *Word) {
  int Expected = 0;
  if (__atomic_compare_exchange_n(Word, &Expected, 1, false, __ATOMIC_ACQUIRE,
                                  __ATOMIC_RELAXED))
    return;
  while (__atomic_exchange_n(Word, 2, __ATOMIC_ACQUIRE) != 0)
    futexWait(Word, 2);
}

static void unlockWord(volatile int *Word) {
  if (__atomic_exchange_n(Word, 0, __ATOMIC_RELEASE) == 2)
    futexWake(Word, 1);
}

int pthread_mutex_lock(pthread_mutex_t *Mutex) noexcept {
  if (Mutex->__data.__kind == PTHREAD_MUTEX_RECURSIVE_NP) {
    int Self = currentThread()->Tid;
    if (__atomic_load_n(&Mutex->__data.__owner, __ATOMIC_RELAXED) == Self) {
      ++Mutex->__data.__count;
      return 0;
    }
    lockWord(&Mutex->__data.__lock);
    __atomic_store_n(&Mutex->__data.__owner, Self, __ATOMIC_RELAXED);
    Mutex->__data.__count = 1;
    return 0;
  }
  lockWord(&Mutex->__data.__lock);
  return 0;
}

int pthread_mutex_trylock(pthread_mutex_t *Mutex) noexcept {
  int Self = currentThread()->Tid;
  bool Recursive = Mutex->__data.__kind == PTHREAD_MUTEX_RECURSIVE_NP;
  if (Recursive &&
      __atomic_load_n(&Mutex->__data.__owner, __ATOMIC_RELAXED) == Self) {
    ++Mutex->__data.__count;
    return 0;
  }
  int Expected = 0;
  if (!__atomic_compare_exchange_n(&Mutex->__data.__lock, &Expected, 1, false,
                                   __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
    return EBUSY;
  if (Recursive) {
    __atomic_store_n(&Mutex->__data.__owner, Self, __ATOMIC_RELAXED);
    Mutex->__data.__count = 1;
  }
  return 0;
}

int pthread_mutex_unlock(pthread_mutex_t *Mutex) noexcept {
  if (Mutex->__data.__kind == PTHREAD_MUTEX_RECURSIVE_NP) {
    if (--Mutex->__data.__count)
      return 0;
    __atomic_store_n(&Mutex->__data.__owner, 0, __ATOMIC_RELAXED);
  }
  unlockWord(&Mutex->__data.__lock);
  return 0;
}

int pthread_mutex_destroy(pthread_mutex_t *) noexcept { return 0; }

// Condition variables: the first word counts the signals; a waiter sleeps
// while it holds the value it read before it released the mutex. The second
// word counts the waiters, so that a signal with none (a static guard's
// release, mostly) makes no system call: a waiter counts itself before it
// reads the first word, a signal bumps that word before it reads the count,
// so either the signal sees the waiter or the waiter sees the signal.

static volatile int *sequence(pthread_cond_t *Condition) {
  return reinterpret_cast<volatile int *>(Condition);
}

static volatile int *waiters(pthread_cond_t *Condition) {
  return reinterpret_cast<volatile int *>(Condition) + 1;
}

int pthread_cond_wait(pthread_cond_t *Condition, pthread_mutex_t *Mutex) {
  __atomic_fetch_add(waiters(Condition), 1, __ATOMIC_SEQ_CST);
  int Seen = __atomic_load_n(sequence(Condition), __ATOMIC_SEQ_CST);
  pthread_mutex_unlock(Mutex);
  futexWait(sequence(Condition), Seen);
  __atomic_fetch_sub(waiters(Condition), 1, __ATOMIC_RELAXED);
  // Taken as contended: other waiters woken by a broadcast may sleep on it.
  volatile int *Word = &Mutex->__data.__lock;
  while (__atomic_exchange_n(Word, 2, __ATOMIC_ACQUIRE) != 0)
    futexWait(Word, 2);
  return 0;
}

int pthread_cond_signal(pthread_cond_t *Condition) noexcept {
  __atomic_fetch_add(sequence(Condition), 1, __ATOMIC_SEQ_CST);
  if (__atomic_load_n(waiters(Condition), __ATOMIC_SEQ_CST))
    futexWake(sequence(Condition), 1);
  return 0;
}

int pthread_cond_broadcast(pthread_cond_t *Condition) noexcept {
  __atomic_fetch_add(sequence(Condition), 1, __ATOMIC_SEQ_CST);
  if (__atomic_load_n(waiters(Condition), __ATOMIC_SEQ_CST))
    futexWake(sequence(Condition), INT_MAX);
  return 0;
}

int pthread_cond_destroy(pthread_cond_t *) noexcept { return 0; }

// Exit.

/// The functions __cxa_atexit and atexit registered, run in reverse by exit.
struct ExitFunction {
  void (*Function)(void *);
  void *Argument;
};
static ExitFunction *ExitFunctions;
static size_t ExitFunctionCount, ExitFunctionCapacity;
static volatile int ExitLock;

int __cxa_atexit(void (*Function)(void *), void *Argument, void *) noexcept {
  lockWord(&ExitLock);
  if (ExitFunctionCount == ExitFunctionCapacity) {
    size_t Capacity = ExitFunctionCapacity ? 2 * ExitFunctionCapacity : 64;
    auto *Grown = static_cast<ExitFunction *>(
        realloc(ExitFunctions, Capacity * sizeof(ExitFunction)));
    if (!Grown) {
      unlockWord(&ExitLock);
      return -1;
    }
    ExitFunctions = Grown;
    ExitFunctionCapacity = Capacity;
  }
  ExitFunctions[ExitFunctionCount++] = {Function, Argument};
  unlockWord(&ExitLock);
  return 0;
}

int atexit(void (*Function)()) noexcept {
  return __cxa_atexit(reinterpret_cast<void (*)(void *)>(Function), nullptr,
                      nullptr);
}

extern void (*__fini_array_start[])() __attribute__((visibility("hidden")));
extern void (*__fini_array_end[])() __attribute__((visibility("hidden")));

/// exit as glibc's: the calling thread's thread_local destructors, the
/// registered functions in reverse (a function may register more), the
/// .fini_array functions in reverse, then the end of the process.
void exit(int Status) noexcept {
  runDestructors(currentThread());
  for (;;) {
    lockWord(&ExitLock);
    if (!ExitFunctionCount) {
      unlockWord(&ExitLock);
      break;
    }
    ExitFunction F = ExitFunctions[--ExitFunctionCount];
    unlockWord(&ExitLock);
    F.Function(F.Argument);
  }
  for (auto *F = __fini_array_end; F != __fini_array_start;)
    (*--F)();
  _exit(Status);
}

/// abort as glibc's: SIGABRT unblocked and raised; if a handler returns, the
/// default action and SIGABRT again; then a fault, then exit code 127.
void abort() noexcept {
  sigset_t Set;
  sigemptyset(&Set);
  sigaddset(&Set, SIGABRT);
  sigprocmask(SIG_UNBLOCK, &Set, nullptr);
  raise(SIGABRT);
  struct sigaction Default = {};
  Default.sa_handler = SIG_DFL;
  sigfillset(&Default.sa_mask);
  sigaction(SIGABRT, &Default, nullptr);
  raise(SIGABRT);
  __asm__ volatile("hlt");
  _exit(127);
}

} // extern "C"

#endif
