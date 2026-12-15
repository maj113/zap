//===- LinuxLibc.cpp - The C library's system call wrappers, Zap's own ----===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The functions of the C library that wrap a Linux system call or need no
// state of the library, for Zap's programs on x86-64 Linux (Unix/Entry.inc),
// so that they import fewer functions from libc.so.6: each does what glibc
// 2.34's does, on the same structures (x86-64's struct stat, dirent and
// rlimit are the kernel's), with glibc's texts for errors and signals and
// glibc's stable merge sort for qsort. A failure sets errno and returns -1
// (the pthread and posix_ functions return the error number instead). The
// image's own definitions take precedence over libc.so.6's; libc's own
// functions keep calling theirs.
//
// The C library still gives the threads, thread-local storage, the heap,
// exit, process creation, the time zone and the user database, and errno.
//
//===----------------------------------------------------------------------===//

#if defined(__linux__) && defined(__x86_64__)

#include "LinuxSyscalls.h"
#include <cerrno>
#include <climits>
#include <csignal>
#include <cstdarg>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <dlfcn.h>
#include <elf.h>
#include <execinfo.h>
#include <fcntl.h>
#include <pwd.h>
#include <sched.h>
#include <setjmp.h>
#include <spawn.h>
#include <sys/auxv.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysinfo.h>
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

namespace {
/// Whether the rest of a path after a component that is not a symbolic link
/// needs that component to be a directory: a trailing slash, "/." or "/..".
bool suffixNeedsDirectory(const char *End) {
  while (*End == '/') {
    do
      ++End;
    while (*End == '/');
    switch (*End++) {
    default:
      return false;
    case '\0':
      return true;
    case '.':
      break;
    }
    if (!*End || (*End == '.' && (!End[1] || End[1] == '/')))
      return true;
  }
  return false;
}
} // namespace

/// The canonical absolute path, as glibc's realpath resolves it: component
/// by component, each symbolic link replaced by its target (at most 40),
/// "." and ".." removed. A null Resolved asks for the result on the heap.
char *realpath(const char *Path, char *Resolved) noexcept {
  if (!Path) {
    errno = EINVAL;
    return nullptr;
  }
  if (!*Path) {
    errno = ENOENT;
    return nullptr;
  }
  constexpr size_t Capacity = 2 * PATH_MAX;
  char Result[Capacity];
  char Rest[Capacity];
  char Link[PATH_MAX];
  char *Dest;
  if (*Path != '/') {
    if (!getcwd(Result, PATH_MAX))
      return nullptr;
    Dest = Result + strlen(Result);
  } else {
    Result[0] = '/';
    Dest = Result + 1;
  }
  int Links = 0;
  bool Failed = true;
  for (const char *Start = Path, *End; *Start; Start = End) {
    while (*Start == '/')
      ++Start;
    for (End = Start; *End && *End != '/'; ++End)
      ;
    size_t Length = size_t(End - Start);
    if (Length == 0)
      break;
    if (Length == 1 && Start[0] == '.')
      continue;
    if (Length == 2 && Start[0] == '.' && Start[1] == '.') {
      if (Dest > Result + 1)
        for (--Dest; Dest > Result && Dest[-1] != '/'; --Dest)
          ;
      continue;
    }
    if (Dest[-1] != '/')
      *Dest++ = '/';
    if (size_t(Dest - Result) + Length >= Capacity) {
      errno = ENAMETOOLONG;
      goto Done;
    }
    memcpy(Dest, Start, Length);
    Dest += Length;
    *Dest = '\0';
    long Count = sys(SYS_readlink, arg(Result), arg(Link), sizeof Link - 1);
    if (Count >= 0) {
      if (++Links > 40) {
        errno = ELOOP;
        goto Done;
      }
      size_t RestLength = strlen(End);
      if (size_t(Count) + RestLength >= Capacity) {
        errno = ENAMETOOLONG;
        goto Done;
      }
      // The target, then what followed the link (End may point into Rest).
      memmove(Rest + Count, End, RestLength + 1);
      memcpy(Rest, Link, size_t(Count));
      End = Rest;
      if (Link[0] == '/')
        Dest = Result + 1;
      else if (Dest > Result + 1)
        for (--Dest; Dest > Result && Dest[-1] != '/'; --Dest)
          ;
    } else if (suffixNeedsDirectory(End)) {
      Dest[0] = '/';
      Dest[1] = '\0';
      long Access = sys(SYS_access, arg(Result), F_OK);
      Dest[0] = '\0';
      if (result(Access) != 0)
        goto Done;
    } else if (Count != -EINVAL) {
      errno = int(-Count);
      goto Done;
    }
  }
  if (Dest > Result + 1 && Dest[-1] == '/')
    --Dest;
  Failed = false;
Done:
  *Dest++ = '\0';
  size_t Size = size_t(Dest - Result);
  if (Resolved && Size <= PATH_MAX) {
    memcpy(Resolved, Result, Size);
    return Failed ? nullptr : Resolved;
  }
  if (Failed)
    return nullptr;
  auto *Copy = static_cast<char *>(malloc(Size));
  if (!Copy) {
    errno = ENOMEM;
    return nullptr;
  }
  return static_cast<char *>(memcpy(Copy, Result, Size));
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
/// 0 and ENOENT when there is none. AT_HWCAP is glibc's own value on x86-64,
/// HWCAP_X86_64.
unsigned long getauxval(unsigned long Type) noexcept {
  if (Type == AT_HWCAP)
    return 2;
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

int execve(const char *Path, char *const Arguments[],
           char *const Environment[]) noexcept {
  return int(
      result(sys(SYS_execve, arg(Path), arg(Arguments), arg(Environment))));
}

int execv(const char *Path, char *const Arguments[]) noexcept {
  return execve(Path, Arguments, environ);
}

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

} // extern "C"

namespace {
using ClockFunction = int (*)(clockid_t, timespec *);

/// The kernel's clock_gettime in the vDSO (the image the auxiliary vector's
/// AT_SYSINFO_EHDR points to, which needs no system call for most clocks),
/// found by name in its dynamic symbol table; null without one.
ClockFunction findVdsoClock() {
  auto Base = getauxval(AT_SYSINFO_EHDR);
  if (!Base)
    return nullptr;
  const auto *Header = reinterpret_cast<const Elf64_Ehdr *>(Base);
  const auto *Segments =
      reinterpret_cast<const Elf64_Phdr *>(Base + Header->e_phoff);
  long Bias = 0;
  bool HaveBias = false;
  const Elf64_Dyn *Dynamic = nullptr;
  for (unsigned I = 0; I < Header->e_phnum; ++I) {
    if (Segments[I].p_type == PT_LOAD && !HaveBias) {
      Bias = long(Base + Segments[I].p_offset - Segments[I].p_vaddr);
      HaveBias = true;
    } else if (Segments[I].p_type == PT_DYNAMIC) {
      Dynamic = reinterpret_cast<const Elf64_Dyn *>(Base +
                                                    Segments[I].p_offset);
    }
  }
  if (!HaveBias || !Dynamic)
    return nullptr;
  const Elf64_Sym *Symbols = nullptr;
  const char *Strings = nullptr;
  const Elf32_Word *Hash = nullptr;
  for (const Elf64_Dyn *Entry = Dynamic; Entry->d_tag != DT_NULL; ++Entry) {
    auto Address = Entry->d_un.d_ptr + Bias;
    if (Entry->d_tag == DT_SYMTAB)
      Symbols = reinterpret_cast<const Elf64_Sym *>(Address);
    else if (Entry->d_tag == DT_STRTAB)
      Strings = reinterpret_cast<const char *>(Address);
    else if (Entry->d_tag == DT_HASH)
      Hash = reinterpret_cast<const Elf32_Word *>(Address);
  }
  if (!Symbols || !Strings || !Hash)
    return nullptr;
  for (Elf32_Word I = 0; I < Hash[1]; ++I) // Hash[1]: the symbol count
    if (Symbols[I].st_shndx != SHN_UNDEF &&
        ELF64_ST_TYPE(Symbols[I].st_info) == STT_FUNC &&
        !strcmp(Strings + Symbols[I].st_name, "__vdso_clock_gettime"))
      return reinterpret_cast<ClockFunction>(Symbols[I].st_value + Bias);
  return nullptr;
}

/// The vDSO's clock_gettime, else the system call; found at the first use.
int clockCall(clockid_t Clock, timespec *Time) {
  static ClockFunction Function = findVdsoClock();
  if (Function)
    return Function(Clock, Time);
  return int(sys(SYS_clock_gettime, Clock, arg(Time)));
}

/// The CPUs a list such as "0-3,8,10-11\n" names; 0 when it names none.
int countCpuList(const char *List) {
  int Count = 0;
  while (*List >= '0' && *List <= '9') {
    long First = 0, Last;
    while (*List >= '0' && *List <= '9')
      First = First * 10 + (*List++ - '0');
    Last = First;
    if (*List == '-') {
      ++List;
      Last = 0;
      while (*List >= '0' && *List <= '9')
        Last = Last * 10 + (*List++ - '0');
    }
    if (Last >= First)
      Count += int(Last - First + 1);
    if (*List != ',')
      break;
    ++List;
  }
  return Count;
}

/// Up to Size - 1 bytes of a file, null-terminated; false if it cannot be
/// read.
bool readSmallFile(const char *Path, char *Buffer, size_t Size) {
  long Fd = sys(SYS_openat, AT_FDCWD, arg(Path), O_RDONLY | O_CLOEXEC);
  if (syscallFailed(Fd))
    return false;
  size_t Total = 0;
  for (long Got; Total + 1 < Size &&
                 (Got = sys(SYS_read, Fd, arg(Buffer + Total),
                            long(Size - 1 - Total))) > 0;)
    Total += size_t(Got);
  sys(SYS_close, Fd);
  Buffer[Total] = '\0';
  return true;
}
} // namespace

extern "C" {

int clock_gettime(clockid_t Clock, timespec *Time) noexcept {
  return int(result(clockCall(Clock, Time)));
}

/// The CPUs online, as glibc 2.35 and later count them: the kernel's list
/// in /sys, else the cpuN lines of /proc/stat, else the CPUs the process
/// may run on, else 2.
int get_nprocs() noexcept {
  char Text[8192];
  if (readSmallFile("/sys/devices/system/cpu/online", Text, sizeof Text))
    if (int Count = countCpuList(Text))
      return Count;
  if (readSmallFile("/proc/stat", Text, sizeof Text)) {
    int Count = 0;
    for (const char *Line = Text; *Line;) {
      if (!strncmp(Line, "cpu", 3) && Line[3] >= '0' && Line[3] <= '9')
        ++Count;
      const char *Next = strchr(Line, '\n');
      if (!Next)
        break;
      Line = Next + 1;
    }
    if (Count)
      return Count;
  }
  unsigned long Set[16] = {};
  long Bytes = sys(SYS_sched_getaffinity, 0, sizeof Set, arg(Set));
  if (Bytes > 0) {
    int Count = 0;
    for (long I = 0; I < Bytes / long(sizeof(unsigned long)); ++I)
      Count += __builtin_popcountl(Set[I]);
    return Count;
  }
  return 2;
}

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

// The set functions touch only the kernel's 64 bits of sigset_t, as glibc's.
int sigemptyset(sigset_t *Set) noexcept {
  kernelSet(Set) = 0;
  return 0;
}

int sigfillset(sigset_t *Set) noexcept {
  kernelSet(Set) = ~InternalSignals;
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

/// The kernel's struct sigaction. Its handlers return through the restorer
/// (zapRestoreSignalFrame below).
constexpr unsigned long SaRestorer = 0x04000000; // the kernel's SA_RESTORER
struct KernelSigaction {
  void (*Handler)(int);
  unsigned long Flags;
  void (*Restorer)();
  unsigned long Mask;
};
__attribute__((visibility("hidden"))) void zapRestoreSignalFrame();

int sigaction(int Signal, const struct sigaction *Action,
              struct sigaction *Old) noexcept {
  if (Signal <= 0 || Signal > 64 || Signal == SigCancel ||
      Signal == SigSetxid) {
    errno = EINVAL;
    return -1;
  }
  KernelSigaction New, Previous;
  if (Action) {
    New.Handler = Action->sa_handler;
    New.Flags = unsigned(Action->sa_flags) | SaRestorer;
    New.Restorer = zapRestoreSignalFrame;
    New.Mask = kernelSet(const_cast<sigset_t *>(&Action->sa_mask));
  }
  long Result = sys(SYS_rt_sigaction, Signal, Action ? arg(&New) : 0,
                    Old ? arg(&Previous) : 0, KernelSigsetSize);
  if (Old && !syscallFailed(Result)) {
    Old->sa_handler = Previous.Handler;
    kernelSet(&Old->sa_mask) = Previous.Mask;
    Old->sa_flags = int(Previous.Flags);
    Old->sa_restorer = Previous.Restorer;
  }
  return int(result(Result));
}

// The environment, errors and signals as text.

char *getenv(const char *Name) noexcept {
  if (!environ || !*Name)
    return nullptr;
  size_t Length = strlen(Name);
  for (char **Variable = environ; *Variable; ++Variable)
    if (!strncmp(*Variable, Name, Length) && (*Variable)[Length] == '=')
      return *Variable + Length + 1;
  return nullptr;
}

/// glibc's messages of the errno values, by value; null for the values
/// that name no error.
static const char *const ErrorMessages[] = {
    "Success",
    "Operation not permitted",
    "No such file or directory",
    "No such process",
    "Interrupted system call",
    "Input/output error",
    "No such device or address",
    "Argument list too long",
    "Exec format error",
    "Bad file descriptor",
    "No child processes",
    "Resource temporarily unavailable",
    "Cannot allocate memory",
    "Permission denied",
    "Bad address",
    "Block device required",
    "Device or resource busy",
    "File exists",
    "Invalid cross-device link",
    "No such device",
    "Not a directory",
    "Is a directory",
    "Invalid argument",
    "Too many open files in system",
    "Too many open files",
    "Inappropriate ioctl for device",
    "Text file busy",
    "File too large",
    "No space left on device",
    "Illegal seek",
    "Read-only file system",
    "Too many links",
    "Broken pipe",
    "Numerical argument out of domain",
    "Numerical result out of range",
    "Resource deadlock avoided",
    "File name too long",
    "No locks available",
    "Function not implemented",
    "Directory not empty",
    "Too many levels of symbolic links",
    nullptr,
    "No message of desired type",
    "Identifier removed",
    "Channel number out of range",
    "Level 2 not synchronized",
    "Level 3 halted",
    "Level 3 reset",
    "Link number out of range",
    "Protocol driver not attached",
    "No CSI structure available",
    "Level 2 halted",
    "Invalid exchange",
    "Invalid request descriptor",
    "Exchange full",
    "No anode",
    "Invalid request code",
    "Invalid slot",
    nullptr,
    "Bad font file format",
    "Device not a stream",
    "No data available",
    "Timer expired",
    "Out of streams resources",
    "Machine is not on the network",
    "Package not installed",
    "Object is remote",
    "Link has been severed",
    "Advertise error",
    "Srmount error",
    "Communication error on send",
    "Protocol error",
    "Multihop attempted",
    "RFS specific error",
    "Bad message",
    "Value too large for defined data type",
    "Name not unique on network",
    "File descriptor in bad state",
    "Remote address changed",
    "Can not access a needed shared library",
    "Accessing a corrupted shared library",
    ".lib section in a.out corrupted",
    "Attempting to link in too many shared libraries",
    "Cannot exec a shared library directly",
    "Invalid or incomplete multibyte or wide character",
    "Interrupted system call should be restarted",
    "Streams pipe error",
    "Too many users",
    "Socket operation on non-socket",
    "Destination address required",
    "Message too long",
    "Protocol wrong type for socket",
    "Protocol not available",
    "Protocol not supported",
    "Socket type not supported",
    "Operation not supported",
    "Protocol family not supported",
    "Address family not supported by protocol",
    "Address already in use",
    "Cannot assign requested address",
    "Network is down",
    "Network is unreachable",
    "Network dropped connection on reset",
    "Software caused connection abort",
    "Connection reset by peer",
    "No buffer space available",
    "Transport endpoint is already connected",
    "Transport endpoint is not connected",
    "Cannot send after transport endpoint shutdown",
    "Too many references: cannot splice",
    "Connection timed out",
    "Connection refused",
    "Host is down",
    "No route to host",
    "Operation already in progress",
    "Operation now in progress",
    "Stale file handle",
    "Structure needs cleaning",
    "Not a XENIX named type file",
    "No XENIX semaphores available",
    "Is a named type file",
    "Remote I/O error",
    "Disk quota exceeded",
    "No medium found",
    "Wrong medium type",
    "Operation canceled",
    "Required key not available",
    "Key has expired",
    "Key has been revoked",
    "Key was rejected by service",
    "Owner died",
    "State not recoverable",
    "Operation not possible due to RF-kill",
    "Memory page has hardware error",
};

/// Writes Prefix and the decimal Value into Buffer (Size bytes, at least
/// one), truncated as snprintf truncates.
static char *formatNumber(char *Buffer, size_t Size, const char *Prefix,
                          int Value) {
  char Text[48];
  size_t Length = strlen(Prefix);
  memcpy(Text, Prefix, Length);
  unsigned long Magnitude =
      Value < 0 ? 0ul - (unsigned long)Value : (unsigned long)Value;
  char Digits[16];
  size_t Count = 0;
  do
    Digits[Count++] = char('0' + Magnitude % 10);
  while (Magnitude /= 10);
  if (Value < 0)
    Text[Length++] = '-';
  while (Count)
    Text[Length++] = Digits[--Count];
  if (Length >= Size)
    Length = Size - 1;
  memcpy(Buffer, Text, Length);
  Buffer[Length] = '\0';
  return Buffer;
}

/// The GNU strerror_r: glibc's message, else "Unknown error N" in Buffer.
char *strerror_r(int Error, char *Buffer, size_t Size) noexcept {
  if (Error >= 0 &&
      size_t(Error) < sizeof ErrorMessages / sizeof *ErrorMessages &&
      ErrorMessages[Error])
    return const_cast<char *>(ErrorMessages[Error]);
  if (!Size)
    return Buffer;
  return formatNumber(Buffer, Size, "Unknown error ", Error);
}

/// glibc's descriptions of the signals.
static const char *const SignalDescriptions[] = {
    nullptr,
    "Hangup",
    "Interrupt",
    "Quit",
    "Illegal instruction",
    "Trace/breakpoint trap",
    "Aborted",
    "Bus error",
    "Floating point exception",
    "Killed",
    "User defined signal 1",
    "Segmentation fault",
    "User defined signal 2",
    "Broken pipe",
    "Alarm clock",
    "Terminated",
    "Stack fault",
    "Child exited",
    "Continued",
    "Stopped (signal)",
    "Stopped",
    "Stopped (tty input)",
    "Stopped (tty output)",
    "Urgent I/O condition",
    "CPU time limit exceeded",
    "File size limit exceeded",
    "Virtual timer expired",
    "Profiling timer expired",
    "Window changed",
    "I/O possible",
    "Power failure",
    "Bad system call",
};

/// glibc's description; the real-time signals (34-64, glibc keeping 32
/// and 33) and others are numbered in a per-thread buffer.
char *strsignal(int Signal) noexcept {
  if (Signal > 0 && Signal < 32)
    return const_cast<char *>(SignalDescriptions[Signal]);
  static thread_local char Buffer[32];
  if (Signal >= 34 && Signal <= 64)
    return formatNumber(Buffer, sizeof Buffer, "Real-time signal ",
                        Signal - 34);
  return formatNumber(Buffer, sizeof Buffer, "Unknown signal ", Signal);
}

// Sorting.

using Comparison = int (*)(const void *, const void *);

/// glibc's merge sort (msort_with_tmp): the first half is the smaller one,
/// and the merge takes the left element unless it compares greater, so the
/// comparisons, and the order of equal elements, are glibc's.
static void mergeSort(char *Base, size_t Count, size_t Size, Comparison Compare,
                      char *Temporary) {
  if (Count <= 1)
    return;
  size_t LeftCount = Count / 2, RightCount = Count - LeftCount;
  char *Left = Base, *Right = Base + LeftCount * Size;
  mergeSort(Left, LeftCount, Size, Compare, Temporary);
  mergeSort(Right, RightCount, Size, Compare, Temporary);
  char *Out = Temporary;
  while (LeftCount && RightCount) {
    if (Compare(Left, Right) <= 0) {
      memcpy(Out, Left, Size);
      Left += Size;
      --LeftCount;
    } else {
      memcpy(Out, Right, Size);
      Right += Size;
      --RightCount;
    }
    Out += Size;
  }
  if (LeftCount)
    memcpy(Out, Left, LeftCount * Size);
  memcpy(Base, Temporary, (Count - RightCount) * Size);
}

/// qsort as glibc's (2.34-2.36, 2.39 and later): a stable merge sort
/// through a buffer on the stack or the heap. Without heap memory, an
/// insertion sort, which leaves equal elements in the same order.
void qsort(void *Base, size_t Count, size_t Size, Comparison Compare) {
  size_t Bytes = Count * Size;
  char Small[1024];
  char *Temporary = Bytes < sizeof Small ? Small
                                         : static_cast<char *>(malloc(Bytes));
  auto *Elements = static_cast<char *>(Base);
  if (Temporary) {
    mergeSort(Elements, Count, Size, Compare, Temporary);
    if (Temporary != Small)
      free(Temporary);
    return;
  }
  char Element[256];
  for (size_t I = 1; I < Count; ++I)
    for (size_t J = I; J && Compare(Elements + (J - 1) * Size,
                                    Elements + J * Size) > 0;
         --J)
      for (size_t Offset = 0; Offset < Size; Offset += sizeof Element) {
        size_t Part = Size - Offset < sizeof Element ? Size - Offset
                                                     : sizeof Element;
        char *A = Elements + (J - 1) * Size + Offset;
        char *B = Elements + J * Size + Offset;
        memcpy(Element, A, Part);
        memcpy(A, B, Part);
        memcpy(B, Element, Part);
      }
}

// Non-local jumps: _setjmp saves the registers a call preserves, the stack
// pointer and the return address in the jmp_buf's __jmpbuf; longjmp
// restores the signal mask if a sigsetjmp saved it, then them.

[[noreturn]] __attribute__((visibility("hidden"))) void
zapJump(const long *Registers, int Value);

void longjmp(struct __jmp_buf_tag Buffer[1], int Value) noexcept {
  if (Buffer->__mask_was_saved)
    sys(SYS_rt_sigprocmask, SIG_SETMASK, arg(&Buffer->__saved_mask), 0,
        KernelSigsetSize);
  zapJump(Buffer->__jmpbuf, Value ? Value : 1);
}

void _longjmp(struct __jmp_buf_tag Buffer[1], int Value) noexcept {
  longjmp(Buffer, Value);
}

// Processes: posix_spawn as glibc's __spawni, a child that shares the
// parent's memory (CLONE_VM | CLONE_VFORK) on its own stack, the parent
// waiting until it has called execve or ended.

/// Returns from the clone system call in the parent; the child, on Stack,
/// calls Function(Argument) and ends the thread with its result
/// (LinuxThreads.cpp starts its threads with it too).
long zapClone(unsigned long Flags, void *Stack, volatile int *ParentTid,
              volatile int *ChildTid, void *Tls, int (*Function)(void *),
              void *Argument) __attribute__((visibility("hidden")));

/// The file actions' storage: __actions points to __used of these.
struct SpawnAction {
  enum : int { Open, Dup2, Close } Kind;
  int Fd, NewFd, Flags;
  mode_t Mode;
  char *Path;
};

int posix_spawn_file_actions_init(posix_spawn_file_actions_t *Actions) noexcept {
  memset(Actions, 0, sizeof *Actions);
  return 0;
}

int posix_spawn_file_actions_destroy(
    posix_spawn_file_actions_t *Actions) noexcept {
  auto *List = reinterpret_cast<SpawnAction *>(Actions->__actions);
  for (int I = 0; I < Actions->__used; ++I)
    free(List[I].Path);
  free(List);
  return 0;
}

static SpawnAction *addAction(posix_spawn_file_actions_t *Actions) {
  auto *List = reinterpret_cast<SpawnAction *>(Actions->__actions);
  if (Actions->__used == Actions->__allocated) {
    int Capacity = Actions->__allocated ? 2 * Actions->__allocated : 8;
    List = static_cast<SpawnAction *>(
        realloc(List, size_t(Capacity) * sizeof(SpawnAction)));
    if (!List)
      return nullptr;
    Actions->__actions = reinterpret_cast<struct __spawn_action *>(List);
    Actions->__allocated = Capacity;
  }
  return &List[Actions->__used++];
}

int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *Actions,
                                     int Fd, const char *Path, int Flags,
                                     mode_t Mode) noexcept {
  if (Fd < 0)
    return EBADF;
  char *Copy = strdup(Path);
  if (!Copy)
    return ENOMEM;
  SpawnAction *A = addAction(Actions);
  if (!A) {
    free(Copy);
    return ENOMEM;
  }
  *A = {SpawnAction::Open, Fd, 0, Flags, Mode, Copy};
  return 0;
}

int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *Actions,
                                     int Fd, int NewFd) noexcept {
  if (Fd < 0 || NewFd < 0)
    return EBADF;
  SpawnAction *A = addAction(Actions);
  if (!A)
    return ENOMEM;
  *A = {SpawnAction::Dup2, Fd, NewFd, 0, 0, nullptr};
  return 0;
}

int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *Actions,
                                      int Fd) noexcept {
  if (Fd < 0)
    return EBADF;
  SpawnAction *A = addAction(Actions);
  if (!A)
    return ENOMEM;
  *A = {SpawnAction::Close, Fd, 0, 0, 0, nullptr};
  return 0;
}

namespace {
struct SpawnArguments {
  const char *Path;
  const posix_spawn_file_actions_t *Actions;
  char *const *Argv;
  char *const *Envp;
  unsigned long OldMask;
  int Error;
};

/// The child: no signal handlers (they would run in the parent's memory),
/// the file actions in order, the parent's signal mask, then execve; any
/// failure ends it with 127 after storing errno for the parent.
int spawnChild(void *Argument) {
  auto *A = static_cast<SpawnArguments *>(Argument);
  for (int Signal = 1; Signal <= 64; ++Signal) {
    KernelSigaction Action;
    if (Signal == SigCancel || Signal == SigSetxid) {
      Action = {SIG_IGN, SaRestorer, zapRestoreSignalFrame, 0};
    } else {
      if (syscallFailed(sys(SYS_rt_sigaction, Signal, 0, arg(&Action),
                            KernelSigsetSize)) ||
          Action.Handler == SIG_IGN || Action.Handler == SIG_DFL)
        continue;
      Action = {SIG_DFL, SaRestorer, zapRestoreSignalFrame, 0};
    }
    sys(SYS_rt_sigaction, Signal, arg(&Action), 0, KernelSigsetSize);
  }
  long Result = 0;
  if (A->Actions) {
    const auto *List =
        reinterpret_cast<const SpawnAction *>(A->Actions->__actions);
    for (int I = 0; I < A->Actions->__used && !syscallFailed(Result); ++I) {
      const SpawnAction &Action = List[I];
      switch (Action.Kind) {
      case SpawnAction::Open:
        sys(SYS_close, Action.Fd);
        Result = sys(SYS_openat, AT_FDCWD, arg(Action.Path), Action.Flags,
                     Action.Mode);
        if (!syscallFailed(Result) && Result != Action.Fd) {
          long Fd = Result;
          Result = sys(SYS_dup2, Fd, Action.Fd);
          if (!syscallFailed(Result))
            Result = sys(SYS_close, Fd);
        }
        break;
      case SpawnAction::Dup2:
        if (Action.Fd == Action.NewFd) {
          // The same descriptor: only its close-on-exec flag goes.
          Result = sys(SYS_fcntl, Action.Fd, F_GETFD);
          if (!syscallFailed(Result))
            Result = sys(SYS_fcntl, Action.Fd, F_SETFD,
                         Result & ~long(FD_CLOEXEC));
        } else {
          Result = sys(SYS_dup2, Action.Fd, Action.NewFd);
        }
        break;
      case SpawnAction::Close:
        Result = sys(SYS_close, Action.Fd);
        if (Result == -EBADF)
          Result = 0;
        break;
      }
    }
  }
  if (!syscallFailed(Result)) {
    sys(SYS_rt_sigprocmask, SIG_SETMASK, arg(&A->OldMask), 0,
        KernelSigsetSize);
    Result = sys(SYS_execve, arg(A->Path), arg(A->Argv), arg(A->Envp));
  }
  A->Error = int(-Result);
  sys(SYS_exit_group, 127);
  return 127;
}
} // namespace

int posix_spawn(pid_t *Pid, const char *Path,
                const posix_spawn_file_actions_t *Actions,
                const posix_spawnattr_t *, char *const Argv[],
                char *const Envp[]) {
  constexpr size_t StackSize = 64 * 1024;
  long Stack = sys(SYS_mmap, 0, StackSize, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
  if (syscallFailed(Stack))
    return int(-Stack);
  SpawnArguments A = {Path, Actions, Argv, Envp, 0, 0};
  unsigned long All = ~0ul;
  sys(SYS_rt_sigprocmask, SIG_SETMASK, arg(&All), arg(&A.OldMask),
      KernelSigsetSize);
  long Child = zapClone(CLONE_VM | CLONE_VFORK | SIGCHLD,
                        reinterpret_cast<char *>(Stack) + StackSize, nullptr,
                        nullptr, nullptr, spawnChild, &A);
  int Error;
  if (syscallFailed(Child)) {
    Error = int(-Child);
  } else {
    Error = A.Error;
    if (Error)
      sys(SYS_wait4, Child, 0, 0, 0);
  }
  sys(SYS_munmap, Stack, StackSize);
  if (!Error && Pid)
    *Pid = pid_t(Child);
  sys(SYS_rt_sigprocmask, SIG_SETMASK, arg(&A.OldMask), 0, KernelSigsetSize);
  return Error;
}

// The user database: /etc/passwd only (glibc's "files" source; the other
// NSS sources need glibc's modules).

namespace {
/// A decimal id that fits in 32 bits, the whole field.
bool parseId(const char *Text, unsigned long &Value) {
  Value = 0;
  if (!*Text)
    return false;
  for (; *Text; ++Text) {
    if (*Text < '0' || *Text > '9' || Value > 0xffffffffu / 10)
      return false;
    Value = Value * 10 + unsigned(*Text - '0');
  }
  return Value <= 0xffffffffu;
}

/// Finds the entry with Name (if not null) or Uid in /etc/passwd and copies
/// it into Entry and Buffer; glibc's results: 0 with *Result null when there
/// is none, ERANGE when Buffer is too small.
int findUser(const char *Name, uid_t Uid, struct passwd *Entry, char *Buffer,
             size_t Size, struct passwd **Result) {
  *Result = nullptr;
  long Fd = sys(SYS_openat, AT_FDCWD, arg("/etc/passwd"), O_RDONLY | O_CLOEXEC);
  if (syscallFailed(Fd))
    return int(-Fd) == ENOENT ? 0 : int(-Fd);
  size_t Capacity = 65536, Length = 0;
  char *Text = static_cast<char *>(malloc(Capacity + 1));
  for (long Got; Text;) {
    if (Length == Capacity) {
      Capacity *= 2;
      char *Grown = static_cast<char *>(realloc(Text, Capacity + 1));
      if (!Grown) {
        free(Text);
        Text = nullptr;
        break;
      }
      Text = Grown;
    }
    Got = sys(SYS_read, Fd, arg(Text + Length), long(Capacity - Length));
    if (Got <= 0)
      break;
    Length += size_t(Got);
  }
  sys(SYS_close, Fd);
  if (!Text)
    return ENOMEM;
  Text[Length] = '\0';
  int Status = 0;
  for (char *Line = Text; *Line;) {
    char *End = strchr(Line, '\n');
    if (End)
      *End = '\0';
    char *Fields[7];
    int Count = 0;
    for (char *P = Line; Count < 7; ++P) {
      Fields[Count++] = P;
      P = strchr(P, ':');
      if (!P)
        break;
      *P = '\0';
    }
    char *Next = End ? End + 1 : Line + strlen(Line);
    if (Count < 7 || *Line == '#' || !*Line) {
      Line = Next;
      continue;
    }
    unsigned long EntryUid, EntryGid;
    bool Numbers = parseId(Fields[2], EntryUid) && parseId(Fields[3], EntryGid);
    bool Match = Name ? !strcmp(Fields[0], Name) : EntryUid == Uid;
    if (!Numbers || !Match) {
      Line = Next;
      continue;
    }
    size_t Needed = 0;
    static constexpr int Strings[] = {0, 1, 4, 5, 6};
    for (int I : Strings)
      Needed += strlen(Fields[I]) + 1;
    if (Needed > Size) {
      Status = ERANGE;
      break;
    }
    char *Out = Buffer;
    auto copy = [&](int I) {
      size_t N = strlen(Fields[I]) + 1;
      char *Start = static_cast<char *>(memcpy(Out, Fields[I], N));
      Out += N;
      return Start;
    };
    Entry->pw_name = copy(0);
    Entry->pw_passwd = copy(1);
    Entry->pw_uid = uid_t(EntryUid);
    Entry->pw_gid = gid_t(EntryGid);
    Entry->pw_gecos = copy(4);
    Entry->pw_dir = copy(5);
    Entry->pw_shell = copy(6);
    *Result = Entry;
    break;
  }
  free(Text);
  return Status;
}
} // namespace

int getpwnam_r(const char *Name, struct passwd *Entry, char *Buffer,
               size_t Size, struct passwd **Result) {
  return findUser(Name, 0, Entry, Buffer, Size, Result);
}

int getpwuid_r(uid_t Uid, struct passwd *Entry, char *Buffer, size_t Size,
               struct passwd **Result) {
  return findUser(nullptr, Uid, Entry, Buffer, Size, Result);
}

// Stack traces. Zap's Linux images are built without unwind tables, so
// glibc's backtrace (libgcc's unwinder, which needs them) finds only the
// frame of backtrace itself: its caller's return address. dladdr names only
// the image (a static image has no dynamic symbols).

/// The return address into the caller, glibc's whole result for an image
/// without call frame information.
int backtrace(void **Buffer, int Size) {
  if (Size <= 0)
    return 0;
  Buffer[0] = __builtin_return_address(0);
  return 1;
}

extern char __ehdr_start __attribute__((visibility("hidden")));
extern char _end __attribute__((visibility("hidden")));

/// The module of an address: the image, whose name the dynamic loader would
/// give as "" (the main program), and no symbol.
int dladdr(const void *Address, Dl_info *Info) noexcept {
  if (Address < &__ehdr_start || Address >= &_end)
    return 0;
  Info->dli_fname = "";
  Info->dli_fbase = &__ehdr_start;
  Info->dli_sname = nullptr;
  Info->dli_saddr = nullptr;
  return 1;
}

} // extern "C"

static_assert(offsetof(struct __jmp_buf_tag, __mask_was_saved) == 64,
              "the jmp_buf of _setjmp below");

__asm__(".text\n"
        ".globl _setjmp\n"
        ".type _setjmp,@function\n"
        "_setjmp:\n"
        "  mov %rbx, 0(%rdi)\n"
        "  mov %rbp, 8(%rdi)\n"
        "  mov %r12, 16(%rdi)\n"
        "  mov %r13, 24(%rdi)\n"
        "  mov %r14, 32(%rdi)\n"
        "  mov %r15, 40(%rdi)\n"
        "  lea 8(%rsp), %rdx\n"
        "  mov %rdx, 48(%rdi)\n"
        "  mov (%rsp), %rdx\n"
        "  mov %rdx, 56(%rdi)\n"
        "  movl $0, 64(%rdi)\n"
        "  xor %eax, %eax\n"
        "  ret\n"
        ".size _setjmp, .-_setjmp\n"
        ".globl zapJump\n"
        ".hidden zapJump\n"
        ".type zapJump,@function\n"
        "zapJump:\n"
        "  mov %esi, %eax\n"
        "  mov 0(%rdi), %rbx\n"
        "  mov 8(%rdi), %rbp\n"
        "  mov 16(%rdi), %r12\n"
        "  mov 24(%rdi), %r13\n"
        "  mov 32(%rdi), %r14\n"
        "  mov 40(%rdi), %r15\n"
        "  mov 48(%rdi), %rsp\n"
        "  jmp *56(%rdi)\n"
        ".size zapJump, .-zapJump\n"
        // The return of a signal handler, byte for byte glibc's
        // __restore_rt (mov $15, %rax; syscall), which unwinders recognize
        // as a signal frame.
        ".globl zapRestoreSignalFrame\n"
        ".hidden zapRestoreSignalFrame\n"
        ".type zapRestoreSignalFrame,@function\n"
        ".align 16\n"
        "  nop\n"
        "zapRestoreSignalFrame:\n"
        "  movq $15, %rax\n"
        "  syscall\n"
        ".size zapRestoreSignalFrame, .-zapRestoreSignalFrame\n"
        ".globl zapClone\n"
        ".hidden zapClone\n"
        ".type zapClone,@function\n"
        "zapClone:\n"
        "  and $-16, %rsi\n"
        "  sub $16, %rsi\n"
        "  mov 8(%rsp), %rax\n"
        "  mov %rax, 8(%rsi)\n"
        "  mov %r9, 0(%rsi)\n"
        "  mov %rcx, %r10\n"
        "  mov $56, %eax\n" // clone(flags, stack, ptid, ctid, tls)
        "  syscall\n"
        "  test %rax, %rax\n"
        "  jnz 1f\n"
        "  xor %ebp, %ebp\n"
        "  pop %rax\n"
        "  pop %rdi\n"
        "  call *%rax\n"
        "  mov %eax, %edi\n"
        "  mov $60, %eax\n" // exit: this thread only
        "  syscall\n"
        "  hlt\n"
        "1:\n"
        "  ret\n"
        ".size zapClone, .-zapClone\n");

#endif
