//===- llvm/ADT/Algorithms.h - The algorithms of the base layer -*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// The standard algorithms STLExtras.h wraps, without <algorithm>, <numeric>
/// and <memory>. Each computes what the standard one computes; sort and
/// partition, whose result order the standard leaves open, follow MSVC's STL
/// step by step (Zap builds with it), so that they order equivalent elements
/// as before. Ranges of simple elements move with memmove, compare with
/// memcmp and fill with memset, as the standard algorithms do.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_ADT_ALGORITHMS_H
#define LLVM_ADT_ALGORITHMS_H

#include "llvm/ADT/Pair.h"
#include "llvm/Support/Freestanding.h"
#include "llvm/Support/MemAlloc.h"
#include "llvm/Support/type_traits.h"
#include <initializer_list>
#include <utility>

// The algorithms compare values of the caller's types as written, mixed
// signedness included; as with the standard library (a system header),
// that is the caller's business.
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#endif

namespace llvm {
namespace detail {

/// std::less<> and std::equal_to<>.
struct Less {
  template <typename A, typename B>
  constexpr bool operator()(const A &L, const B &R) const {
    return L < R;
  }
};
struct EqualTo {
  template <typename A, typename B>
  constexpr bool operator()(const A &L, const B &R) const {
    return L == R;
  }
};
struct NotEqualTo {
  template <typename A, typename B>
  constexpr bool operator()(const A &L, const B &R) const {
    return L != R;
  }
};
/// std::plus<> and std::multiplies<>.
struct Plus {
  template <typename A, typename B>
  constexpr decltype(auto) operator()(A &&L, B &&R) const {
    return static_cast<A &&>(L) + static_cast<B &&>(R);
  }
};
struct Multiplies {
  template <typename A, typename B>
  constexpr decltype(auto) operator()(A &&L, B &&R) const {
    return static_cast<A &&>(L) * static_cast<B &&>(R);
  }
};

template <typename It>
using IterDiff = typename IteratorTraits<It>::difference_type;
template <typename It>
using IterValue = typename IteratorTraits<It>::value_type;
template <typename It>
inline constexpr bool IsRandomAccessIt =
    HasIteratorTag<It, std::random_access_iterator_tag>;
template <typename It>
inline constexpr bool IsBidirectionalIt =
    HasIteratorTag<It, std::bidirectional_iterator_tag>;

/// A pointer range of trivially copyable elements moves as bytes.
template <typename From, typename To>
inline constexpr bool IsBitCopy =
    is_pointer_v<From> && is_pointer_v<To> &&
    is_same_v<remove_cv_t<remove_pointer_t<From>>, remove_pointer_t<To>> &&
    __is_trivially_copyable(remove_pointer_t<To>) &&
    __is_trivially_assignable(remove_pointer_t<To> &,
                              remove_pointer_t<From> &);
/// Elements that are equal when their bytes are.
template <typename T>
inline constexpr bool IsBitEqual =
    __is_integral(T) || __is_enum(T) || __is_pointer(T);

/// The smallest of \p Values (which is not empty), as std::min.
template <typename T> constexpr T minOf(std::initializer_list<T> Values) {
  const T *Min = Values.begin();
  for (const T *I = Min + 1; I != Values.end(); ++I)
    if (*I < *Min)
      Min = I;
  return *Min;
}

template <typename M, typename C, typename Obj, typename... Args>
constexpr decltype(auto) invokeMember(M C::*Member, Obj &&O, Args &&...A) {
  if constexpr (__is_base_of(C, remove_cvref_t<Obj>)) {
    if constexpr (__is_function(M))
      return (static_cast<Obj &&>(O).*Member)(static_cast<Args &&>(A)...);
    else
      return static_cast<Obj &&>(O).*Member;
  } else {
    if constexpr (__is_function(M))
      return ((*static_cast<Obj &&>(O)).*Member)(static_cast<Args &&>(A)...);
    else
      return (*static_cast<Obj &&>(O)).*Member;
  }
}

/// Call \p Fn with \p Args, as std::invoke: a member pointer applies to the
/// first argument (an object, or a pointer to one).
template <typename Fn, typename... Args>
constexpr decltype(auto) invoke(Fn &&F, Args &&...A) {
  if constexpr (__is_member_pointer(remove_cvref_t<Fn>))
    return invokeMember(F, static_cast<Args &&>(A)...);
  else
    return static_cast<Fn &&>(F)(static_cast<Args &&>(A)...);
}

template <typename It> constexpr It next(It I, IterDiff<It> N = 1) {
  if constexpr (IsRandomAccessIt<It>) {
    return I + N;
  } else {
    for (; N > 0; --N)
      ++I;
    if constexpr (IsBidirectionalIt<It>)
      for (; N < 0; ++N)
        --I;
    return I;
  }
}

template <typename It> constexpr It prev(It I, IterDiff<It> N = 1) {
  if constexpr (IsRandomAccessIt<It>) {
    return I - N;
  } else {
    for (; N > 0; --N)
      --I;
    for (; N < 0; ++N)
      ++I;
    return I;
  }
}

/// The number of elements in [I, E), signed, as std::distance.
template <typename It> constexpr IterDiff<It> signedDistance(It I, It E) {
  if constexpr (IsRandomAccessIt<It>) {
    return E - I;
  } else {
    IterDiff<It> N = 0;
    for (; I != E; ++I)
      ++N;
    return N;
  }
}

template <typename It1, typename It2> void iter_swap(It1 A, It2 B) {
  using std::swap;
  swap(*A, *B);
}

template <typename It, typename Pred> constexpr It find_if(It I, It E, Pred P) {
  for (; I != E; ++I)
    if (P(*I))
      break;
  return I;
}

template <typename It, typename Pred>
constexpr It find_if_not(It I, It E, Pred P) {
  for (; I != E; ++I)
    if (!P(*I))
      break;
  return I;
}

template <typename It, typename T> constexpr It find(It I, It E, const T &V) {
  for (; I != E; ++I)
    if (*I == V)
      break;
  return I;
}

template <typename It, typename T>
constexpr IterDiff<It> count(It I, It E, const T &V) {
  IterDiff<It> N = 0;
  for (; I != E; ++I)
    if (*I == V)
      ++N;
  return N;
}

template <typename It, typename Pred>
constexpr IterDiff<It> count_if(It I, It E, Pred P) {
  IterDiff<It> N = 0;
  for (; I != E; ++I)
    if (P(*I))
      ++N;
  return N;
}

template <typename It, typename Fn> constexpr Fn for_each(It I, It E, Fn F) {
  for (; I != E; ++I)
    F(*I);
  return F;
}

template <typename It1, typename It2, typename Pred>
constexpr bool equal(It1 I1, It1 E1, It2 I2, Pred P) {
  for (; I1 != E1; ++I1, ++I2)
    if (!P(*I1, *I2))
      return false;
  return true;
}

template <typename It1, typename It2>
constexpr bool equal(It1 I1, It1 E1, It2 I2) {
  if constexpr (is_pointer_v<It1> && is_pointer_v<It2> &&
                is_same_v<remove_cv_t<remove_pointer_t<It1>>,
                          remove_cv_t<remove_pointer_t<It2>>> &&
                IsBitEqual<remove_cv_t<remove_pointer_t<It1>>>) {
    if (!__builtin_is_constant_evaluated())
      return I1 == E1 ||
             __builtin_memcmp(I1, I2, (E1 - I1) * sizeof(*I1)) == 0;
  }
  return detail::equal(I1, E1, I2, EqualTo());
}

template <typename It1, typename It2, typename Pred>
constexpr bool equal(It1 I1, It1 E1, It2 I2, It2 E2, Pred P) {
  if constexpr (IsRandomAccessIt<It1> && IsRandomAccessIt<It2>) {
    if (E1 - I1 != E2 - I2)
      return false;
    return detail::equal(I1, E1, I2, P);
  } else {
    for (; I1 != E1 && I2 != E2; ++I1, ++I2)
      if (!P(*I1, *I2))
        return false;
    return I1 == E1 && I2 == E2;
  }
}

template <typename It1, typename It2>
constexpr bool equal(It1 I1, It1 E1, It2 I2, It2 E2) {
  if constexpr (IsRandomAccessIt<It1> && IsRandomAccessIt<It2>) {
    if (E1 - I1 != E2 - I2)
      return false;
    return detail::equal(I1, E1, I2);
  } else {
    return detail::equal(I1, E1, I2, E2, EqualTo());
  }
}

template <typename It1, typename It2, typename Pred>
constexpr std::pair<It1, It2> mismatch(It1 I1, It1 E1, It2 I2, It2 E2, Pred P) {
  for (; I1 != E1 && I2 != E2 && P(*I1, *I2); ++I1, ++I2)
    ;
  return {I1, I2};
}

template <typename It1, typename It2, typename Pred>
constexpr It1 search(It1 I1, It1 E1, It2 I2, It2 E2, Pred P) {
  for (;; ++I1) {
    It1 A = I1;
    for (It2 B = I2;; ++A, ++B) {
      if (B == E2)
        return I1;
      if (A == E1)
        return E1;
      if (!P(*A, *B))
        break;
    }
  }
}

template <typename It, typename Pred>
constexpr It adjacent_find(It I, It E, Pred P) {
  if (I != E)
    for (It N = I; ++N != E; I = N)
      if (P(*I, *N))
        return I;
  return E;
}

template <typename It1, typename It2, typename Compare>
constexpr bool includes(It1 I1, It1 E1, It2 I2, It2 E2, Compare C) {
  for (; I2 != E2; ++I1) {
    if (I1 == E1 || C(*I2, *I1))
      return false;
    if (!C(*I1, *I2))
      ++I2;
  }
  return true;
}

template <typename It, typename T, typename Compare>
constexpr It lower_bound(It I, It E, const T &V, Compare C) {
  IterDiff<It> N = signedDistance(I, E);
  while (N > 0) {
    IterDiff<It> Half = N / 2;
    It Mid = detail::next(I, Half);
    if (C(*Mid, V)) {
      I = ++Mid;
      N -= Half + 1;
    } else {
      N = Half;
    }
  }
  return I;
}

template <typename It, typename T, typename Compare>
constexpr It upper_bound(It I, It E, const T &V, Compare C) {
  IterDiff<It> N = signedDistance(I, E);
  while (N > 0) {
    IterDiff<It> Half = N / 2;
    It Mid = detail::next(I, Half);
    if (C(V, *Mid)) {
      N = Half;
    } else {
      I = ++Mid;
      N -= Half + 1;
    }
  }
  return I;
}

template <typename It, typename Pred>
constexpr It partition_point(It I, It E, Pred P) {
  IterDiff<It> N = signedDistance(I, E);
  while (N > 0) {
    IterDiff<It> Half = N / 2;
    It Mid = detail::next(I, Half);
    if (P(*Mid)) {
      I = ++Mid;
      N -= Half + 1;
    } else {
      N = Half;
    }
  }
  return I;
}

template <typename It, typename T, typename Compare>
constexpr bool binary_search(It I, It E, const T &V, Compare C) {
  I = detail::lower_bound(I, E, V, C);
  return I != E && !C(V, *I);
}

template <typename It, typename Compare>
constexpr It min_element(It I, It E, Compare C) {
  It Found = I;
  if (I != E)
    while (++I != E)
      if (C(*I, *Found))
        Found = I;
  return Found;
}

template <typename It, typename Compare>
constexpr It max_element(It I, It E, Compare C) {
  It Found = I;
  if (I != E)
    while (++I != E)
      if (C(*Found, *I))
        Found = I;
  return Found;
}

template <typename It, typename Compare>
constexpr bool is_sorted(It I, It E, Compare C) {
  if (I != E)
    for (It N = I; ++N != E; I = N)
      if (C(*N, *I))
        return false;
  return true;
}

/// Copy [I, E) to \p Out, front to back.
template <typename It, typename OutIt>
constexpr OutIt copy(It I, It E, OutIt Out) {
  if constexpr (IsBitCopy<It, OutIt>) {
    if (!__builtin_is_constant_evaluated()) {
      if (I != E)
        __builtin_memmove(static_cast<void *>(Out), I, (E - I) * sizeof(*I));
      return Out + (E - I);
    }
  }
  for (; I != E; ++I, ++Out)
    *Out = *I;
  return Out;
}

/// Move [I, E) to \p Out, front to back.
template <typename It, typename OutIt>
constexpr OutIt move(It I, It E, OutIt Out) {
  if constexpr (IsBitCopy<It, OutIt>) {
    if (!__builtin_is_constant_evaluated()) {
      if (I != E)
        __builtin_memmove(static_cast<void *>(Out), I, (E - I) * sizeof(*I));
      return Out + (E - I);
    }
  }
  for (; I != E; ++I, ++Out)
    *Out = static_cast<remove_reference_t<decltype(*I)> &&>(*I);
  return Out;
}

/// Move [I, E) to the elements ending at \p OutEnd, back to front.
template <typename It, typename OutIt>
constexpr OutIt move_backward(It I, It E, OutIt OutEnd) {
  if constexpr (IsBitCopy<It, OutIt>) {
    if (!__builtin_is_constant_evaluated()) {
      if (I != E)
        __builtin_memmove(static_cast<void *>(OutEnd - (E - I)), I,
                          (E - I) * sizeof(*I));
      return OutEnd - (E - I);
    }
  }
  while (E != I)
    *--OutEnd = static_cast<remove_reference_t<decltype(*E)> &&>(*--E);
  return OutEnd;
}

template <typename It, typename OutIt, typename Pred>
constexpr OutIt copy_if(It I, It E, OutIt Out, Pred P) {
  for (; I != E; ++I)
    if (P(*I)) {
      *Out = *I;
      ++Out;
    }
  return Out;
}

template <typename It, typename OutIt, typename Fn>
constexpr OutIt transform(It I, It E, OutIt Out, Fn F) {
  for (; I != E; ++I, ++Out)
    *Out = F(*I);
  return Out;
}

template <typename It, typename Pred, typename T>
constexpr void replace_if(It I, It E, Pred P, const T &New) {
  for (; I != E; ++I)
    if (P(*I))
      *I = New;
}

template <typename It, typename OutIt, typename Pred, typename T>
constexpr OutIt replace_copy_if(It I, It E, OutIt Out, Pred P, const T &New) {
  for (; I != E; ++I, ++Out)
    *Out = P(*I) ? New : *I;
  return Out;
}

/// Whether \p V has all bits zero, for a scalar that is not a member pointer.
template <typename T> bool isAllBitsZero(const T &V) {
  if constexpr (__is_same(T, decltype(nullptr))) {
    return true;
  } else if constexpr (__is_integral(T) || __is_pointer(T)) {
    return V == T{};
  } else if constexpr (sizeof(T) == 1) {
    return __builtin_bit_cast(unsigned char, V) == 0;
  } else if constexpr (sizeof(T) == 2) {
    return __builtin_bit_cast(unsigned short, V) == 0;
  } else if constexpr (sizeof(T) == 4) {
    return __builtin_bit_cast(unsigned int, V) == 0;
  } else if constexpr (sizeof(T) == 8) {
    return __builtin_bit_cast(unsigned long long, V) == 0;
  } else {
    return false;
  }
}

/// As std::min for two values: \p A unless \p B is less.
template <typename T> constexpr const T &minOf(const T &A, const T &B) {
  return B < A ? B : A;
}

/// As std::max for two values: \p A unless it is less than \p B.
template <typename T> constexpr const T &maxOf(const T &A, const T &B) {
  return A < B ? B : A;
}

/// As std::fill: memset for single bytes of integral type, and for zero
/// scalars, as MSVC's STL does.
template <typename It, typename T>
constexpr void fill(It I, It E, const T &V) {
  if constexpr (is_pointer_v<It>) {
    using Elt = remove_pointer_t<It>;
    if constexpr (sizeof(Elt) == 1 && __is_integral(Elt) &&
                  __is_integral(T) && !__is_volatile(Elt)) {
      if (!__builtin_is_constant_evaluated()) {
        if (I != E)
          __builtin_memset(I, static_cast<unsigned char>(V), E - I);
        return;
      }
    } else if constexpr (__is_scalar(T) && __is_scalar(Elt) &&
                         !__is_member_pointer(Elt) && !__is_volatile(Elt) &&
                         __is_assignable(Elt &, const T &)) {
      if (!__builtin_is_constant_evaluated() && isAllBitsZero(V)) {
        if (I != E)
          __builtin_memset(I, 0, (E - I) * sizeof(Elt));
        return;
      }
    }
  }
  for (; I != E; ++I)
    *I = V;
}

template <typename It, typename Pred>
constexpr It remove_if(It I, It E, Pred P) {
  I = detail::find_if(I, E, P);
  if (I != E)
    for (It N = I; ++N != E;)
      if (!P(*N)) {
        *I = static_cast<remove_reference_t<decltype(*N)> &&>(*N);
        ++I;
      }
  return I;
}

template <typename It, typename Pred> constexpr It unique(It I, It E, Pred P) {
  if (I != E) {
    for (It Kept = I; ++I != E; Kept = I) {
      if (P(*Kept, *I)) {
        while (++I != E)
          if (!P(*Kept, *I))
            *++Kept = static_cast<remove_reference_t<decltype(*I)> &&>(*I);
        return ++Kept;
      }
    }
  }
  return E;
}

template <typename It, typename T, typename Op>
constexpr T accumulate(It I, It E, T Init, Op F) {
  for (; I != E; ++I)
    Init = F(Init, *I);
  return Init;
}

/// Copy-construct [I, E) into the raw storage at \p Out.
template <typename It, typename OutIt>
OutIt uninitialized_copy(It I, It E, OutIt Out) {
  if constexpr (IsBitCopy<It, OutIt>) {
    if (I != E)
      __builtin_memmove(static_cast<void *>(Out), I, (E - I) * sizeof(*I));
    return Out + (E - I);
  } else {
    using T = remove_reference_t<decltype(*Out)>;
    for (; I != E; ++I, ++Out)
      ::new ((void *)&*Out, PlacementNew) T(*I);
    return Out;
  }
}

/// std::partition, as MSVC's STL does it.
template <typename It, typename Pred> It partition(It I, It E, Pred P) {
  if constexpr (IsBidirectionalIt<It>) {
    for (;;) {
      for (;;) {
        if (I == E)
          return I;
        if (!P(*I))
          break;
        ++I;
      }
      do {
        --E;
        if (I == E)
          return I;
      } while (!P(*E));
      detail::iter_swap(I, E);
      ++I;
    }
  } else {
    for (;;) {
      if (I == E)
        return I;
      if (!P(*I))
        break;
      ++I;
    }
    for (It N = I; ++N != E;)
      if (P(*N)) {
        detail::iter_swap(I, N);
        ++I;
      }
    return I;
  }
}

// std::sort, as MSVC's STL does it (introsort: median-of-three or Tukey's
// ninther quicksort with a three-way partition, insertion sort below 33
// elements, heap sort after 1.5 log2(N) divisions), so that it orders
// equivalent elements as before.
namespace sorting {
inline constexpr int InsertionSortMax = 32;

template <typename It, typename Compare>
It insertionSort(const It First, const It Last, Compare C) {
  if (First != Last) {
    for (It Mid = First; ++Mid != Last;) {
      It Hole = Mid;
      IterValue<It> Val(static_cast<IterValue<It> &&>(*Mid));
      if (C(Val, *First)) {
        detail::move_backward(First, Mid, ++Hole);
        *First = static_cast<IterValue<It> &&>(Val);
      } else {
        for (It Prev = Hole; C(Val, *--Prev); Hole = Prev)
          *Hole = static_cast<IterValue<It> &&>(*Prev);
        *Hole = static_cast<IterValue<It> &&>(Val);
      }
    }
  }
  return Last;
}

template <typename It, typename Compare>
void med3(It First, It Mid, It Last, Compare C) {
  if (C(*Mid, *First))
    detail::iter_swap(Mid, First);
  if (C(*Last, *Mid)) {
    detail::iter_swap(Last, Mid);
    if (C(*Mid, *First))
      detail::iter_swap(Mid, First);
  }
}

template <typename It, typename Compare>
void guessMedian(It First, It Mid, It Last, Compare C) {
  using Diff = IterDiff<It>;
  const Diff Count = Last - First;
  if (40 < Count) {
    const Diff Step = (Count + 1) >> 3;
    const Diff TwoStep = Step << 1;
    sorting::med3(First, First + Step, First + TwoStep, C);
    sorting::med3(Mid - Step, Mid, Mid + Step, C);
    sorting::med3(Last - TwoStep, Last - Step, Last, C);
    sorting::med3(First + Step, Mid, Last - Step, C);
  } else {
    sorting::med3(First, Mid, Last, C);
  }
}

template <typename It, typename Compare>
Pair<It, It> partitionByPivot(It First, It PFirst, It Last, Compare C) {
  It PLast = PFirst + 1;
  while (First < PFirst && !C(*(PFirst - 1), *PFirst) &&
         !C(*PFirst, *(PFirst - 1)))
    --PFirst;
  while (PLast < Last && !C(*PLast, *PFirst) && !C(*PFirst, *PLast))
    ++PLast;

  It GFirst = PLast;
  It GLast = PFirst;
  for (;;) {
    for (; GFirst < Last; ++GFirst) {
      if (C(*PFirst, *GFirst))
        continue;
      if (C(*GFirst, *PFirst))
        break;
      if (PLast != GFirst)
        detail::iter_swap(PLast, GFirst);
      ++PLast;
    }
    for (; First < GLast; --GLast) {
      const It GLastPrev = GLast - 1;
      if (C(*GLastPrev, *PFirst))
        continue;
      if (C(*PFirst, *GLastPrev))
        break;
      if (--PFirst != GLastPrev)
        detail::iter_swap(PFirst, GLastPrev);
    }
    if (GLast == First && GFirst == Last)
      return {PFirst, PLast};
    if (GLast == First) {
      if (PLast != GFirst)
        detail::iter_swap(PFirst, PLast);
      ++PLast;
      detail::iter_swap(PFirst, GFirst);
      ++PFirst;
      ++GFirst;
    } else if (GFirst == Last) {
      if (--GLast != --PFirst)
        detail::iter_swap(GLast, PFirst);
      detail::iter_swap(PFirst, --PLast);
    } else {
      detail::iter_swap(GFirst, --GLast);
      ++GFirst;
    }
  }
}

template <typename It, typename T, typename Compare>
void pushHeapByIndex(It First, IterDiff<It> Hole, IterDiff<It> Top, T &&Val,
                     Compare C) {
  for (IterDiff<It> Idx = (Hole - 1) >> 1; Top < Hole && C(*(First + Idx), Val);
       Idx = (Hole - 1) >> 1) {
    *(First + Hole) = static_cast<IterValue<It> &&>(*(First + Idx));
    Hole = Idx;
  }
  *(First + Hole) = static_cast<T &&>(Val);
}

template <typename It, typename T, typename Compare>
void popHeapHoleByIndex(It First, IterDiff<It> Hole, IterDiff<It> Bottom,
                        T &&Val, Compare C) {
  using Diff = IterDiff<It>;
  const Diff Top = Hole;
  Diff Idx = Hole;
  const Diff MaxNonLeaf = (Bottom - 1) >> 1;
  while (Idx < MaxNonLeaf) {
    Idx = 2 * Idx + 2;
    if (C(*(First + Idx), *(First + (Idx - 1))))
      --Idx;
    *(First + Hole) = static_cast<IterValue<It> &&>(*(First + Idx));
    Hole = Idx;
  }
  if (Idx == MaxNonLeaf && Bottom % 2 == 0) {
    *(First + Hole) = static_cast<IterValue<It> &&>(*(First + (Bottom - 1)));
    Hole = Bottom - 1;
  }
  sorting::pushHeapByIndex(First, Hole, Top, static_cast<T &&>(Val), C);
}

template <typename It, typename Compare>
void makeHeap(It First, It Last, Compare C) {
  IterDiff<It> Bottom = Last - First;
  for (IterDiff<It> Hole = Bottom >> 1; Hole > 0;) {
    --Hole;
    IterValue<It> Val(static_cast<IterValue<It> &&>(*(First + Hole)));
    sorting::popHeapHoleByIndex(First, Hole, Bottom,
                                static_cast<IterValue<It> &&>(Val), C);
  }
}

template <typename It, typename Compare>
void sortHeap(It First, It Last, Compare C) {
  for (; Last - First >= 2; --Last) {
    It Dest = Last - 1;
    IterValue<It> Val(static_cast<IterValue<It> &&>(*Dest));
    *Dest = static_cast<IterValue<It> &&>(*First);
    sorting::popHeapHoleByIndex(First, IterDiff<It>(0),
                                IterDiff<It>(Dest - First),
                                static_cast<IterValue<It> &&>(Val), C);
  }
}

template <typename It, typename Compare>
void introSort(It First, It Last, IterDiff<It> Ideal, Compare C) {
  for (;;) {
    if (Last - First <= InsertionSortMax) {
      sorting::insertionSort(First, Last, C);
      return;
    }
    if (Ideal <= 0) {
      sorting::makeHeap(First, Last, C);
      sorting::sortHeap(First, Last, C);
      return;
    }
    It Mid = First + ((Last - First) >> 1);
    sorting::guessMedian(First, Mid, Last - 1, C);
    Pair<It, It> Eq = sorting::partitionByPivot(First, Mid, Last, C);
    Ideal = (Ideal >> 1) + (Ideal >> 2);
    if (Eq.first - First < Last - Eq.second) {
      sorting::introSort(First, Eq.first, Ideal, C);
      First = Eq.second;
    } else {
      sorting::introSort(Eq.second, Last, Ideal, C);
      Last = Eq.first;
    }
  }
}

/// Merge the sorted runs [First, Mid) and [Mid, Last) through \p Buf, which
/// holds raw storage for Mid - First elements.
template <typename It, typename Compare>
void mergeWithBuffer(It First, It Mid, It Last, IterValue<It> *Buf,
                     Compare C) {
  using T = IterValue<It>;
  T *BufEnd = Buf;
  for (It I = First; I != Mid; ++I, ++BufEnd)
    ::new ((void *)BufEnd, PlacementNew) T(static_cast<T &&>(*I));
  T *L = Buf;
  It R = Mid, Out = First;
  while (L != BufEnd && R != Last) {
    if (C(*R, *L)) {
      *Out = static_cast<T &&>(*R);
      ++R;
    } else {
      *Out = static_cast<T &&>(*L);
      ++L;
    }
    ++Out;
  }
  for (; L != BufEnd; ++L, ++Out)
    *Out = static_cast<T &&>(*L);
  for (T *I = Buf; I != BufEnd; ++I)
    I->~T();
}

template <typename It, typename Compare>
void mergeSort(It First, It Last, IterValue<It> *Buf, Compare C) {
  IterDiff<It> N = Last - First;
  if (N <= InsertionSortMax) {
    sorting::insertionSort(First, Last, C);
    return;
  }
  It Mid = First + N / 2;
  sorting::mergeSort(First, Mid, Buf, C);
  sorting::mergeSort(Mid, Last, Buf, C);
  if (!C(*Mid, *(Mid - 1)))
    return;
  sorting::mergeWithBuffer(First, Mid, Last, Buf, C);
}
} // namespace sorting

template <typename It, typename Compare> void sort(It First, It Last, Compare C) {
  sorting::introSort(First, Last, Last - First, C);
}

/// std::stable_sort. Any stable sort orders the elements alike.
template <typename It, typename Compare>
void stable_sort(It First, It Last, Compare C) {
  using T = IterValue<It>;
  IterDiff<It> N = Last - First;
  if (N <= sorting::InsertionSortMax) {
    sorting::insertionSort(First, Last, C);
    return;
  }
  T *Buf = static_cast<T *>(
      allocate_buffer(sizeof(T) * size_t((N + 1) / 2), alignof(T)));
  sorting::mergeSort(First, Last, Buf, C);
  deallocate_buffer(Buf, sizeof(T) * size_t((N + 1) / 2), alignof(T));
}

} // namespace detail
} // namespace llvm

#ifdef __clang__
#pragma clang diagnostic pop
#endif

#endif // LLVM_ADT_ALGORITHMS_H
