//===- ConcurrentIRPhase.h - Function passes on several threads -*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
/// \file
/// The module-level state that function passes share, kept as the serial order
/// leaves it while several threads run the passes, each on its own functions
/// of one module (llvm/CodeGen/ParallelMachineCodeGen.h). Each function has an
/// index in the serial order (the module order), and every change to shared
/// state is stamped with the time the serial run makes it: the function's
/// index and the change's place in that function's run.
///
/// - The use lists of values that several functions use (constants, global
///   values, metadata and inline asm) change under a lock. When the threads
///   are done, each such list is put in the order the serial run leaves:
///   the uses added by the phase first, the latest first, then the uses from
///   before the phase in their order. A constant that the phase creates counts
///   as created by the first function (in the serial order) that asks for it.
/// - A question about such a use list (how many uses, how many users) is
///   answered as the serial run would answer it: once the functions before
///   this one that can change the list are done, from the changes stamped
///   before this point. Those are the functions that, when the phase began,
///   reached the value through their operands: through instructions that use
///   it, or constants, global variables' initializers or functions that use
///   it, transitively. For a function declaration, which passes reach by name
///   to add calls to it, and for a constant with no global value under it,
///   which any function can build, they are all the functions before. A
///   function that changes the list without reaching the value so (by name,
///   from metadata) before a function that asked is a fatal error at the end
///   of the phase.
///   Walking such a use list is not supported in the phase (a fatal error).
/// - Declarations that Module::getOrInsertFunction creates are added to the
///   module under a lock, and moved into their serial creation order at the
///   end. A lookup by name that finds none, or one the phase created by a
///   later function, answers none; a lookup of a name that a function before
///   it created is a fatal error at the end of the phase.
/// - Global variables that passes create (switch tables, strings) are added
///   the same way; at the end they move to the end of the module's list in
///   their serial creation order and get the names the serial run gives them.
///   A function's passes may take off only the variables it created. Any
///   other change to the module's global lists, and renaming a global, is a
///   fatal error.
/// - The phase is active on a thread between setFunction(I, F) and
///   setFunction(~0u, nullptr); other threads (other jobs) do not see it.
//===----------------------------------------------------------------------===//

#ifndef LLVM_IR_CONCURRENTIRPHASE_H
#define LLVM_IR_CONCURRENTIRPHASE_H

#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/STLFunctionalExtras.h"
#include "llvm/Support/Compiler.h"
#include <memory>

namespace llvm {

class Function;
class Module;
class Use;
class Value;

class ConcurrentIRPhase {
public:
  /// A phase over \p M whose serial order is \p Order (the functions the
  /// threads run passes on). \p WaitFor(Indices) returns once the functions
  /// at those indices of the order are done; it must outlive the phase.
  LLVM_ABI ConcurrentIRPhase(Module &M, ArrayRef<Function *> Order,
                             function_ref<void(ArrayRef<unsigned>)> WaitFor);
  LLVM_ABI ~ConcurrentIRPhase();

  /// Ends the phase once the threads are done: the use lists and the
  /// declarations the phase created get their serial order.
  LLVM_ABI void end();

  /// The calling thread runs passes on \p F, the function at index \p Index
  /// of the serial order, from now on (~0u: on none, outside the phase).
  LLVM_ABI void setFunction(unsigned Index, const Function *F);

  struct Impl;
  Impl &impl() { return *P; }

private:
  std::unique_ptr<Impl> P;

  friend struct ConcurrentIRAccess;
};

/// Hands the functions of a phase to the threads that run passes on them, in
/// the serial order as far as their dependencies allow. A function starts once
/// its direct callers and callees before it in the order are done: passes read
/// a callee's body and attributes, which the serial run has changed for a
/// callee before the function and not yet for a callee after it.
///
/// A function that cannot start yet is skipped for the ones after it, so that
/// a thread waits only when no function in a window can start. A function
/// that waits for the ones before it (ConcurrentIRPhase's WaitFor) gets them
/// done as long as a thread is left for the lowest that has not started: at
/// most Threads - 1 functions run ahead of one that has not started.
class ConcurrentIRSchedule {
public:
  LLVM_ABI ConcurrentIRSchedule(ArrayRef<Function *> Order, unsigned Threads);
  LLVM_ABI ~ConcurrentIRSchedule();

  /// The index in the order of the function the calling thread runs passes on
  /// next, or ~0u once every function has been handed out.
  LLVM_ABI unsigned take();
  /// The function at index \p I, which take() returned, is done. The calling
  /// thread calls take() next: finish() wakes no thread waiting in take().
  LLVM_ABI void finish(unsigned I);
  /// Returns once the functions at \p Indices are done.
  LLVM_ABI void waitFor(ArrayRef<unsigned> Indices);

private:
  struct Impl;
  std::unique_ptr<Impl> P;
};

/// Calls \p Fn for the uses of \p V whose user is an instruction of \p F, in
/// use-list order, until \p Fn returns false. In a parallel phase the walk is
/// exact for a value other functions use too: a function's own uses keep the
/// order the serial run gives them. \p Fn must not change the IR.
LLVM_ABI void forEachUseIn(const Value &V, const Function &F,
                           function_ref<bool(const Use &)> Fn);

} // end namespace llvm

#endif // LLVM_IR_CONCURRENTIRPHASE_H
