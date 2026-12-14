//===---- Delinearization.h - MultiDimensional Index Delinearization ------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This implements an analysis pass that tries to delinearize all GEP
// instructions in all loops using the SCEV analysis functionality.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_ANALYSIS_DELINEARIZATION_H
#define LLVM_ANALYSIS_DELINEARIZATION_H

#include "llvm/IR/PassManager.h"
#include "llvm/IR/Value.h"

namespace llvm {
class raw_ostream;
template <typename T> class SmallVectorImpl;
class GetElementPtrInst;
class Instruction;
class ScalarEvolution;
class SCEV;

/// Compute the array dimensions Sizes from the set of Terms extracted from
/// the memory access function of this SCEVAddRecExpr (second step of
/// delinearization).
LLVM_ABI void findArrayDimensions(ScalarEvolution &SE,
                                  SmallVectorImpl<const SCEV *> &Terms,
                                  SmallVectorImpl<const SCEV *> &Sizes,
                                  const SCEV *ElementSize);

/// Collect parametric terms occurring in step expressions (first step of
/// delinearization).
LLVM_ABI void collectParametricTerms(ScalarEvolution &SE, const SCEV *Expr,
                                     SmallVectorImpl<const SCEV *> &Terms);

/// Return in Subscripts the access functions for each dimension in Sizes
/// (third step of delinearization).
LLVM_ABI void computeAccessFunctions(ScalarEvolution &SE, const SCEV *Expr,
                                     SmallVectorImpl<const SCEV *> &Subscripts,
                                     SmallVectorImpl<const SCEV *> &Sizes);

/// Compute the dimensions of fixed size array from \Expr and save the results
/// in \p Sizes.
LLVM_ABI bool findFixedSizeArrayDimensions(ScalarEvolution &SE,
                                           const SCEV *Expr,
                                           SmallVectorImpl<uint64_t> &Sizes,
                                           const SCEV *ElementSize);

/// Split this SCEVAddRecExpr into two vectors of SCEVs representing the
/// subscripts and sizes of an access to a fixed size array. This is a special
/// case of delinearization for fixed size arrays.
///
/// The delinearization is a 2 step process: the first step estimates the sizes
/// of each dimension of the array. The second step computes the access
/// functions for the delinearized array:
///
/// 1. Compute the array size
/// 2. Compute the access function: same as normal delinearization
///
/// Different from the normal delinearization, this function assumes that NO
/// terms exist in the \p Expr. In other words, it assumes that the all step
/// values are constant.
LLVM_ABI bool
delinearizeFixedSizeArray(ScalarEvolution &SE, const SCEV *Expr,
                          SmallVectorImpl<const SCEV *> &Subscripts,
                          SmallVectorImpl<const SCEV *> &Sizes,
                          const SCEV *ElementSize);

/// Check that each subscript in \p Subscripts is within the corresponding size
/// in \p Sizes. For the outermost dimension, the subscript being negative is
/// allowed.
LLVM_ABI bool validateDelinearizationResult(ScalarEvolution &SE,
                                            ArrayRef<const SCEV *> Sizes,
                                            ArrayRef<const SCEV *> Subscripts);
} // namespace llvm

#endif // LLVM_ANALYSIS_DELINEARIZATION_H
