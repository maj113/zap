//===- LinuxLibc.cpp - The C library's system call wrappers, Zap's own ----===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The functions of the C library that only wrap a Linux system call, for
// Zap's programs on x86-64 Linux (Unix/Entry.inc), so that they import fewer
// functions from libc.so.6: each does what glibc 2.34's does, on the same
// structures (x86-64's struct stat, dirent and rlimit are the kernel's). A
// failure sets errno and returns -1 (the pthread and posix_ functions return
// the error number instead). The image's own definitions take precedence
// over libc.so.6's; libc's own functions keep calling theirs.
//
// The C library still gives the threads, thread-local storage, the heap,
// process creation, the signal handlers, the time zone and the user
// database, and errno.
//
//===----------------------------------------------------------------------===//

#if defined(__linux__) && defined(__x86_64__)

#include "LinuxSyscalls.h"
#include <cerrno>
#include <csignal>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <sched.h>
#include <sys/auxv.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

using llvm::linux::syscall6;
using llvm::linux::syscallFailed;

namespace {
long sys(long Number, long A = 0, long B = 0, long C = 0, long D = 0,
         long E = 0, long F = 0) {
  return syscall6(Number, A, B, C, D, E, F);
}
template <typename T> long arg(T *Pointer) {
  return reinterpret_cast<long>(Pointer);
}

/// A result as the C library returns it: the value, or -1 and errno.
long result(long Result) {
  if (syscallFailed(Result)) {
    errno = int(-Result);
    return -1;
  }
  return Result;
}

// glibc's own signals (thread cancellation and setxid), which its sets and
// masks leave out.
constexpr int SigCancel = 32;
constexpr int SigSetxid = 33;
constexpr unsigned long InternalSignals =
    1ul << (SigCancel - 1) | 1ul << (SigSetxid - 1);
// The kernel's signal sets are the first 64 bits of glibc's sigset_t.
constexpr long KernelSigsetSize = 8;

unsigned long &kernelSet(sigset_t *Set) {
  return *reinterpret_cast<unsigned long *>(Set);
}

long sigprocmaskCall(int How, const sigset_t *Set, sigset_t *Old) {
  sigset_t Copy;
  if (Set && How != SIG_UNBLOCK && (kernelSet(const_cast<sigset_t *>(Set)) &
                                    InternalSignals)) {
    Copy = *Set;
    kernelSet(&Copy) &= ~InternalSignals;
    Set = &Copy;
  }
  return sys(SYS_rt_sigprocmask, How, arg(Set), arg(Old), KernelSigsetSize);
}
} // namespace

/// A directory stream: the descriptor and a buffer of getdents64 records,
/// which on x86-64 are struct dirent.
struct __dirstream {
  int Fd;
  size_t Size;
  size_t Offset;
  alignas(dirent) char Buffer[32768];
};

extern "C" {

// Files and directories.

int open(const char *Path, int Flags, ...) {
  mode_t Mode = 0;
  if (Flags & O_CREAT || (Flags & O_TMPFILE) == O_TMPFILE) {
    va_list Arguments;
    va_start(Arguments, Flags);
    Mode = va_arg(Arguments, mode_t);
    va_end(Arguments);
  }
  return int(result(sys(SYS_openat, AT_FDCWD, arg(Path), Flags, Mode)));
}

int close(int Fd) { return int(result(sys(SYS_close, Fd))); }

ssize_t read(int Fd, void *Buffer, size_t Size) {
  return result(sys(SYS_read, Fd, arg(Buffer), long(Size)));
}

ssize_t write(int Fd, const void *Buffer, size_t Size) {
  return result(sys(SYS_write, Fd, arg(Buffer), long(Size)));
}

ssize_t pread(int Fd, void *Buffer, size_t Size, off_t Offset) {
  return result(sys(SYS_pread64, Fd, arg(Buffer), long(Size), Offset));
}

off_t lseek(int Fd, off_t Offset, int Whence) noexcept {
  return result(sys(SYS_lseek, Fd, Offset, Whence));
}

int ftruncate(int Fd, off_t Size) noexcept {
  return int(result(sys(SYS_ftruncate, Fd, Size)));
}

int fcntl(int Fd, int Command, ...) {
  va_list Arguments;
  va_start(Arguments, Command);
  long Argument = va_arg(Arguments, long);
  va_end(Arguments);
  return int(result(sys(SYS_fcntl, Fd, Command, Argument)));
}

int ioctl(int Fd, unsigned long Request, ...) noexcept {
  va_list Arguments;
  va_start(Arguments, Request);
  long Argument = va_arg(Arguments, long);
  va_end(Arguments);
  return int(result(sys(SYS_ioctl, Fd, long(Request), Argument)));
}

int dup(int Fd) noexcept { return int(result(sys(SYS_dup, Fd))); }

int dup2(int Fd, int Target) noexcept {
  return int(result(sys(SYS_dup2, Fd, Target)));
}

/// Whether the descriptor is a terminal: TCGETS answers.
int isatty(int Fd) noexcept {
  char Termios[64]; // the kernel's struct termios: 36 bytes
  return result(sys(SYS_ioctl, Fd, TCGETS, arg(Termios))) == 0;
}

int stat(const char *Path, struct stat *Status) noexcept {
  return int(
      result(sys(SYS_newfstatat, AT_FDCWD, arg(Path), arg(Status), 0)));
}

int lstat(const char *Path, struct stat *Status) noexcept {
  return int(result(sys(SYS_newfstatat, AT_FDCWD, arg(Path), arg(Status),
                        AT_SYMLINK_NOFOLLOW)));
}

int fstat(int Fd, struct stat *Status) noexcept {
  return int(result(sys(SYS_fstat, Fd, arg(Status))));
}

int access(const char *Path, int Mode) noexcept {
  return int(result(sys(SYS_access, arg(Path), Mode)));
}

ssize_t readlink(const char *Path, char *Buffer, size_t Size) noexcept {
  return result(sys(SYS_readlink, arg(Path), arg(Buffer), long(Size)));
}

int mkdir(const char *Path, mode_t Mode) noexcept {
  return int(result(sys(SYS_mkdir, arg(Path), Mode)));
}

int chdir(const char *Path) noexcept {
  return int(result(sys(SYS_chdir, arg(Path))));
}

int rename(const char *From, const char *To) noexcept {
  return int(result(sys(SYS_rename, arg(From), arg(To))));
}

int unlink(const char *Path) noexcept {
  return int(result(sys(SYS_unlink, arg(Path))));
}

/// unlink, or for a directory rmdir.
int remove(const char *Path) noexcept {
  long Result = sys(SYS_unlink, arg(Path));
  if (Result == -EISDIR)
    Result = sys(SYS_rmdir, arg(Path));
  return int(result(Result));
}

/// The current directory; ENOENT when it is not reachable from the root
/// (the kernel then returns a path that does not start with '/'). A null
/// Buffer asks for one on the heap, of Size bytes or as large as needed.
char *getcwd(char *Buffer, size_t Size) noexcept {
  char Path[4096];
  char *Target = Buffer ? Buffer : Path;
  size_t Capacity = Buffer ? Size : sizeof Path;
  long Result = sys(SYS_getcwd, arg(Target), long(Capacity));
  if (syscallFailed(Result)) {
    errno = int(-Result);
    return nullptr;
  }
  if (Result == 0 || Target[0] != '/') {
    errno = ENOENT;
    return nullptr;
  }
  if (Buffer)
    return Buffer;
  if (Size && Size < size_t(Result)) {
    errno = ERANGE;
    return nullptr;
  }
  auto *Copy = static_cast<char *>(malloc(Size ? Size : size_t(Result)));
  if (!Copy)
    return nullptr;
  return static_cast<char *>(memcpy(Copy, Path, size_t(Result)));
}

DIR *opendir(const char *Path) {
  long Fd = sys(SYS_openat, AT_FDCWD, arg(Path),
                O_RDONLY | O_NONBLOCK | O_DIRECTORY | O_CLOEXEC);
  if (result(Fd) < 0)
    return nullptr;
  auto *Directory = static_cast<DIR *>(malloc(sizeof(DIR)));
  if (!Directory) {
    sys(SYS_close, Fd);
    errno = ENOMEM;
    return nullptr;
  }
  Directory->Fd = int(Fd);
  Directory->Size = Directory->Offset = 0;
  return Directory;
}

/// The next entry, in the kernel's order, skipping deleted ones (inode 0);
/// null at the end (errno kept) or on an error.
dirent *readdir(DIR *Directory) {
  dirent *Entry;
  do {
    if (Directory->Offset >= Directory->Size) {
      long Bytes = sys(SYS_getdents64, Directory->Fd, arg(Directory->Buffer),
                       sizeof Directory->Buffer);
      if (Bytes <= 0) {
        if (Bytes < 0)
          result(Bytes);
        return nullptr;
      }
      Directory->Size = size_t(Bytes);
      Directory->Offset = 0;
    }
    Entry = reinterpret_cast<dirent *>(Directory->Buffer + Directory->Offset);
    Directory->Offset += Entry->d_reclen;
  } while (Entry->d_ino == 0);
  return Entry;
}

int closedir(DIR *Directory) {
  int Fd = Directory->Fd;
  free(Directory);
  return int(result(sys(SYS_close, Fd)));
}

// Memory.

void *mmap(void *Address, size_t Size, int Protection, int Flags, int Fd,
           off_t Offset) noexcept {
  if (Offset & 4095) {
    errno = EINVAL;
    return MAP_FAILED;
  }
  long Result = sys(SYS_mmap, arg(Address), long(Size), Protection, Flags, Fd,
                    Offset);
  if (syscallFailed(Result)) {
    errno = int(-Result);
    return MAP_FAILED;
  }
  return reinterpret_cast<void *>(Result);
}

int munmap(void *Address, size_t Size) noexcept {
  return int(result(sys(SYS_munmap, arg(Address), long(Size))));
}

int mprotect(void *Address, size_t Size, int Protection) noexcept {
  return int(
      result(sys(SYS_mprotect, arg(Address), long(Size), Protection)));
}

int madvise(void *Address, size_t Size, int Advice) noexcept {
  return int(result(sys(SYS_madvise, arg(Address), long(Size), Advice)));
}

/// POSIX's advice, which returns the error number. The kernel's
/// MADV_DONTNEED discards private changes, unlike POSIX_MADV_DONTNEED, which
/// glibc therefore ignores.
int posix_madvise(void *Address, size_t Size, int Advice) noexcept {
  if (Advice == POSIX_MADV_DONTNEED)
    return 0;
  return int(-sys(SYS_madvise, arg(Address), long(Size), Advice));
}

// The process.

pid_t getpid() noexcept { return pid_t(sys(SYS_getpid)); }

uid_t getuid() noexcept { return uid_t(sys(SYS_getuid)); }

int kill(pid_t Process, int Signal) noexcept {
  return int(result(sys(SYS_kill, Process, Signal)));
}

int getrlimit(__rlimit_resource_t Resource, struct rlimit *Limit) noexcept {
  return int(result(sys(SYS_getrlimit, Resource, arg(Limit))));
}

int setrlimit(__rlimit_resource_t Resource,
              const struct rlimit *Limit) noexcept {
  return int(result(sys(SYS_setrlimit, Resource, arg(Limit))));
}

int getrusage(__rusage_who_t Who, struct rusage *Usage) noexcept {
  return int(result(sys(SYS_getrusage, Who, arg(Usage))));
}

ssize_t getrandom(void *Buffer, size_t Size, unsigned Flags) {
  return result(sys(SYS_getrandom, arg(Buffer), long(Size), Flags));
}

int sched_yield() noexcept { return int(result(sys(SYS_sched_yield))); }

/// The processors the process may run on; the bytes of the set the kernel
/// does not write are cleared.
int sched_getaffinity(pid_t Process, size_t Size, cpu_set_t *Set) noexcept {
  long Result = sys(SYS_sched_getaffinity, Process,
                    long(Size < 0x7fffffff ? Size : 0x7fffffff), arg(Set));
  if (result(Result) < 0)
    return -1;
  memset(reinterpret_cast<char *>(Set) + Result, 0, Size - size_t(Result));
  return 0;
}

/// CPU_COUNT: the bits set in the first Size bytes of Set.
int __sched_cpucount(size_t Size, const cpu_set_t *Set) noexcept {
  const auto *Words = reinterpret_cast<const unsigned long *>(Set);
  int Count = 0;
  for (size_t I = 0; I < Size / sizeof(unsigned long); ++I)
    Count += __builtin_popcountl(Words[I]);
  return Count;
}

/// The value of an auxiliary vector entry the kernel passed at the start;
/// 0 and ENOENT when there is none.
unsigned long getauxval(unsigned long Type) noexcept {
  if (const unsigned long *Entry = llvm::linux::AuxiliaryVector)
    for (; Entry[0] != AT_NULL; Entry += 2)
      if (Entry[0] == Type)
        return Entry[1];
  errno = ENOENT;
  return 0;
}

pid_t wait4(pid_t Process, int *Status, int Options,
            struct rusage *Usage) noexcept {
  return pid_t(result(sys(SYS_wait4, Process, arg(Status), Options,
                          arg(Usage))));
}

pid_t wait(int *Status) { return wait4(-1, Status, 0, nullptr); }

unsigned alarm(unsigned Seconds) noexcept {
  return unsigned(sys(SYS_alarm, Seconds));
}

void _exit(int Status) {
  for (;;) {
    sys(SYS_exit_group, Status);
    sys(SYS_exit, Status);
  }
}

void _Exit(int Status) noexcept { _exit(Status); }

time_t time(time_t *Time) noexcept {
  time_t Now = sys(SYS_time, 0);
  if (Time)
    *Time = Now;
  return Now;
}

ssize_t send(int Fd, const void *Buffer, size_t Size, int Flags) {
  return result(
      sys(SYS_sendto, Fd, arg(Buffer), long(Size), Flags, 0, 0));
}

ssize_t recvmsg(int Fd, struct msghdr *Message, int Flags) {
  return result(sys(SYS_recvmsg, Fd, arg(Message), Flags));
}

long syscall(long Number, ...) noexcept {
  va_list Arguments;
  va_start(Arguments, Number);
  long A = va_arg(Arguments, long), B = va_arg(Arguments, long),
       C = va_arg(Arguments, long), D = va_arg(Arguments, long),
       E = va_arg(Arguments, long), F = va_arg(Arguments, long);
  va_end(Arguments);
  return result(sys(Number, A, B, C, D, E, F));
}

// Signals.

int sigemptyset(sigset_t *Set) noexcept {
  memset(Set, 0, sizeof *Set);
  return 0;
}

int sigfillset(sigset_t *Set) noexcept {
  memset(Set, 0xff, sizeof *Set);
  kernelSet(Set) &= ~InternalSignals;
  return 0;
}

int sigaddset(sigset_t *Set, int Signal) noexcept {
  if (Signal <= 0 || Signal > 64 || Signal == SigCancel ||
      Signal == SigSetxid) {
    errno = EINVAL;
    return -1;
  }
  kernelSet(Set) |= 1ul << (Signal - 1);
  return 0;
}

int sigprocmask(int How, const sigset_t *Set, sigset_t *Old) noexcept {
  return int(result(sigprocmaskCall(How, Set, Old)));
}

int pthread_sigmask(int How, const sigset_t *Set, sigset_t *Old) noexcept {
  return int(-sigprocmaskCall(How, Set, Old));
}

int sigaltstack(const stack_t *Stack, stack_t *Old) noexcept {
  return int(result(sys(SYS_sigaltstack, arg(Stack), arg(Old))));
}

/// Sends the signal to the calling thread, all others blocked meanwhile.
int raise(int Signal) noexcept {
  sigset_t All, Old;
  sigfillset(&All);
  sys(SYS_rt_sigprocmask, SIG_BLOCK, arg(&All), arg(&Old), KernelSigsetSize);
  long Result =
      sys(SYS_tgkill, sys(SYS_getpid), sys(SYS_gettid), Signal);
  sys(SYS_rt_sigprocmask, SIG_SETMASK, arg(&Old), 0, KernelSigsetSize);
  return int(result(Result));
}

} // extern "C"

#endif
