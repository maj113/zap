//===- llvm/Support/Job.h - The current job's view of its process -*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// What one compile, link or archive job sees of its process. A process that
// runs one job and exits has no job context: the process's environment,
// working directory and standard streams are the job's. A worker that runs
// many jobs, one after another, gives each its own context between beginJob()
// and endJob(), and every reader of that state goes through it:
// - sys::Process::GetEnv reads Env (the only way Zap reads the environment);
//   child processes started through sys::ExecuteAndWait get Env and Cwd too;
// - sys::fs::current_path returns Cwd and sys::fs::set_current_path changes it
//   (the real VFS's working directory is the job's), and Support resolves every
//   relative path against Cwd before it reaches the operating system;
// - llvm::outs() and llvm::errs() (and dbgs(), through errs()) are Out and Err;
// - FreeMemory: the process outlives the job, so the job frees what a one-shot
//   process leaks on purpose (clang's -disable-free, lld's linker context).
//
// One job runs at a time in a process.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_JOB_H
#define LLVM_SUPPORT_JOB_H

#include "llvm/ADT/SmallString.h"
#include "llvm/Support/Compiler.h"

namespace llvm {
class raw_fd_ostream;
namespace sys {

struct JobContext {
  /// The environment: NAME=value strings (UTF-8) ending with a null pointer.
  /// Null: the process's environment.
  const char *const *Env = nullptr;
  /// The absolute working directory. Empty: the process's.
  SmallString<128> Cwd;
  /// The job's standard output and error. Null: the process's.
  raw_fd_ostream *Out = nullptr;
  raw_fd_ostream *Err = nullptr;
  /// Their file descriptors, which child processes inherit. -1: the process's.
  int OutFD = -1;
  int ErrFD = -1;
  /// The process runs more jobs after this one: free the job's memory.
  bool FreeMemory = false;
};

/// The running job's context; null outside a job.
LLVM_ABI JobContext *currentJob();

/// Starts Job: installs its context and resets the process-wide settings a job
/// may change (the backend options and the parallel thread strategy).
LLVM_ABI void beginJob(JobContext &Job);

/// Ends the running job: flushes its streams and removes its context.
LLVM_ABI void endJob();

/// Whether the running job frees its memory at its end (the process outlives
/// it); false in a one-shot process, which exits instead.
inline bool jobFreesMemory() {
  JobContext *Job = currentJob();
  return Job && Job->FreeMemory;
}

} // namespace sys
} // namespace llvm

#endif
