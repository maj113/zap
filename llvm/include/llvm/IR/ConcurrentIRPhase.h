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
///   of the phase. A question that the uses no function before can change
///   already answer (a function changes only its own uses: those of the
///   functions after this one and this one's own) is answered at once: one
///   use too many for "exactly N uses", N for "at least N".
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
/// - The phase is active on a thread while it runs a function's passes; other
///   threads (other jobs) do not see it.
///
/// Functions start in the serial order as far as their dependencies allow:
/// a function starts once its direct callers and callees before it in the
/// order are done, because passes read a callee's body and attributes, which
/// the serial run has changed for a callee before the function and not yet
/// for a callee after it. A function that cannot start yet is skipped for the
/// ones after it, so a thread waits only when no function in a window can
/// start. A function that waits for the ones before it (to answer a question
/// about a use list) gets them done as long as a thread is left for the
/// lowest that has not started: at most Threads - 1 functions run ahead of
/// one that has not started.
//===----------------------------------------------------------------------===//

#ifndef LLVM_IR_CONCURRENTIRPHASE_H
#define LLVM_IR_CONCURRENTIRPHASE_H

#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/STLFunctionalExtras.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Compiler.h"

namespace llvm {

class Function;
class GlobalValue;
class Module;
class Use;
class Value;

/// Runs a phase over \p M whose serial order is \p Order on \p Threads (at
/// least 2) threads: \p Run(Worker, Index) runs the passes of worker
/// \p Worker (0 to Threads - 1, one per thread) on the function at \p Index.
/// The context is concurrent meanwhile; the diagnostics come out afterwards,
/// in the serial order.
LLVM_ABI void
runConcurrentIRPhase(Module &M, ArrayRef<Function *> Order, unsigned Threads,
                     function_ref<void(unsigned Worker, unsigned Index)> Run);

/// Calls \p Fn for the uses of \p V whose user is an instruction of \p F, in
/// use-list order, until \p Fn returns false. In a parallel phase the walk is
/// exact for a value other functions use too: a function's own uses keep the
/// order the serial run gives them. \p Fn must not change the IR.
LLVM_ABI void forEachUseIn(const Value &V, const Function &F,
                           function_ref<bool(const Use &)> Fn);

/// The global named \p Name of \p M as it is now: Module::getNamedValue
/// without a parallel phase's serial-order bookkeeping, and \p CreatedInPhase
/// whether a running phase created it (for any function). Only for a caller
/// whose answer is the same whether or not such a declaration exists yet
/// (isLibFuncEmittable).
LLVM_ABI GlobalValue *getNamedValueNow(const Module &M, StringRef Name,
                                       bool &CreatedInPhase);

} // end namespace llvm

#endif // LLVM_IR_CONCURRENTIRPHASE_H
