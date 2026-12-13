//===- ArrayRef.h - Array Reference Wrapper ---------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_ADT_ARRAYREF_H
#define LLVM_ADT_ARRAYREF_H

#include "llvm/ADT/Hashing.h"
#include "llvm/ADT/ReverseIterator.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/Freestanding.h"
#include "llvm/Support/type_traits.h"
#include "llvm/Support/xxhash.h"
#include <initializer_list>

namespace llvm {
template <typename T> class [[nodiscard]] MutableArrayRef;

namespace detail {
template <typename S> using TraitsTypeOf = typename S::traits_type;

/// A container ArrayRef can refer to: its data() converts to \p PtrPtr and its
/// size() is an integer.
template <typename C, typename PtrPtr, typename = void>
inline constexpr bool IsContiguousRange = false;
template <typename C, typename PtrPtr>
inline constexpr bool IsContiguousRange<
    C, PtrPtr,
    enable_if_t<is_convertible_v<decltype(declval<C>().data()) *, PtrPtr> &&
                is_integral_v<decltype(declval<C>().size())>>> = true;

/// A std::vector of T: a container with T elements, an allocator_type and
/// capacity() that is not a string.
template <typename V, typename T, typename = void>
inline constexpr bool IsStdVectorOf = false;
template <typename V, typename T>
inline constexpr bool IsStdVectorOf<
    V, T,
    void_t<typename V::allocator_type, decltype(declval<const V &>().capacity()),
           decltype(declval<V &>().shrink_to_fit())>> =
    is_same_v<typename V::value_type, T> &&
    !is_detected<detail::TraitsTypeOf, V>::value;

/// The first element in [I, E) for which \p Pred returns \p Want, or E.
template <typename T, typename PredicateT>
T *findIf(T *I, T *E, PredicateT &Pred, bool Want) {
  for (; I != E; ++I)
    if (bool(Pred(*I)) == Want)
      break;
  return I;
}
} // namespace detail

/// Represent a constant reference to an array (0 or more elements
/// consecutively in memory), i.e. a start pointer and a length.  It allows
/// various APIs to take consecutive elements easily and conveniently.
///
/// This class does not own the underlying data, it is expected to be used in
/// situations where the data resides in some other buffer, whose lifetime
/// extends past that of the ArrayRef. For this reason, it is not in general
/// safe to store an ArrayRef.
///
/// This is intended to be trivially copyable, so it should be passed by
/// value.
template <typename T> class LLVM_GSL_POINTER [[nodiscard]] ArrayRef {
public:
  using value_type = T;
  using pointer = value_type *;
  using const_pointer = const value_type *;
  using reference = value_type &;
  using const_reference = const value_type &;
  using iterator = const_pointer;
  using const_iterator = const_pointer;
  using reverse_iterator = ReverseIterator<const T>;
  using const_reverse_iterator = ReverseIterator<const T>;
  using size_type = size_t;
  using difference_type = ptrdiff_t;

private:
  /// The start of the array, in an external buffer.
  const T *Data = nullptr;

  /// The number of elements.
  size_type Length = 0;

public:
  /// @name Constructors
  /// @{

  /// Construct an empty ArrayRef.
  /*implicit*/ ArrayRef() = default;

  /// Construct an ArrayRef from a single element.
  /*implicit*/ ArrayRef(const T &OneElt LLVM_LIFETIME_BOUND)
      : Data(&OneElt), Length(1) {}

  /// Construct an ArrayRef from a pointer and length.
  constexpr /*implicit*/ ArrayRef(const T *data LLVM_LIFETIME_BOUND,
                                  size_t length)
      : Data(data), Length(length) {}

  /// Construct an ArrayRef from a range.
  constexpr ArrayRef(const T *begin LLVM_LIFETIME_BOUND, const T *end)
      : Data(begin), Length(end - begin) {
    assert(begin <= end);
  }

  /// Construct an ArrayRef from a type that has a data() method that returns
  /// a pointer convertible to const T *.
  template <typename C,
            typename = enable_if_t<
                detail::IsContiguousRange<const C &, const T *const *>>>
  /*implicit*/ constexpr ArrayRef(const C &V)
      : Data(V.data()), Length(V.size()) {}

  /// Construct an ArrayRef from a C array.
  template <size_t N>
  /*implicit*/ constexpr ArrayRef(const T (&Arr LLVM_LIFETIME_BOUND)[N])
      : Data(Arr), Length(N) {}

  /// Construct an ArrayRef from a std::initializer_list.
#if LLVM_GNUC_PREREQ(9, 0, 0)
// Disable gcc's warning in this constructor as it generates an enormous amount
// of messages. Anyone using ArrayRef should already be aware of the fact that
// it does not do lifetime extension.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Winit-list-lifetime"
#endif
  constexpr /*implicit*/ ArrayRef(
      std::initializer_list<T> Vec LLVM_LIFETIME_BOUND)
      : Data(Vec.begin() == Vec.end() ? (T *)nullptr : Vec.begin()),
        Length(Vec.size()) {}
#if LLVM_GNUC_PREREQ(9, 0, 0)
#pragma GCC diagnostic pop
#endif

  /// Construct an ArrayRef<T> from iterator_range<U*>. This uses SFINAE
  /// to ensure that this is only used for iterator ranges over plain pointer
  /// iterators.
  template <typename U,
            typename = enable_if_t<is_convertible_v<U *const *, const T *const *>>>
  ArrayRef(const iterator_range<U *> &Range)
      : Data(Range.begin()), Length(Range.end() - Range.begin()) {}

  /// @}
  /// @name Simple Operations
  /// @{

  iterator begin() const { return Data; }
  iterator end() const { return Data + Length; }

  reverse_iterator rbegin() const { return reverse_iterator(end()); }
  reverse_iterator rend() const { return reverse_iterator(begin()); }

  /// Check if the array is empty.
  bool empty() const { return Length == 0; }

  const T *data() const { return Data; }

  /// Get the array size.
  size_t size() const { return Length; }

  /// Get the first element.
  const T &front() const {
    assert(!empty());
    return Data[0];
  }

  /// Get the last element.
  const T &back() const {
    assert(!empty());
    return Data[Length - 1];
  }

  /// consume_front() - Returns the first element and drops it from ArrayRef.
  const T &consume_front() {
    const T &Ret = front();
    *this = drop_front();
    return Ret;
  }

  /// consume_back() - Returns the last element and drops it from ArrayRef.
  const T &consume_back() {
    const T &Ret = back();
    *this = drop_back();
    return Ret;
  }

  // copy - Allocate copy in Allocator and return ArrayRef<T> to it.
  template <typename Allocator> MutableArrayRef<T> copy(Allocator &A) {
    T *Buff = A.template Allocate<T>(Length);
    if constexpr (__is_trivially_copyable(T)) {
      if (Length)
        __builtin_memmove(static_cast<void *>(Buff), Data, Length * sizeof(T));
    } else {
      for (size_t I = 0; I != Length; ++I)
        ::new ((void *)(Buff + I), PlacementNew) T(Data[I]);
    }
    return MutableArrayRef<T>(Buff, Length);
  }

  /// Check for element-wise equality.
  bool equals(ArrayRef RHS) const {
    if (Length != RHS.Length)
      return false;
    // Integers, enumerations and pointers are equal when their bytes are, so
    // compare those with memcmp, as std::equal does.
    if constexpr (__is_integral(T) || __is_enum(T) || __is_pointer(T))
      return !Length ||
             __builtin_memcmp(Data, RHS.Data, Length * sizeof(T)) == 0;
    for (size_t I = 0; I != Length; ++I)
      if (!(Data[I] == RHS.Data[I]))
        return false;
    return true;
  }

  /// slice(n, m) - Chop off the first N elements of the array, and keep M
  /// elements in the array.
  ArrayRef<T> slice(size_t N, size_t M) const {
    assert(N + M <= size() && "Invalid specifier");
    return ArrayRef<T>(data() + N, M);
  }

  /// slice(n) - Chop off the first N elements of the array.
  ArrayRef<T> slice(size_t N) const { return drop_front(N); }

  /// Drop the first \p N elements of the array.
  ArrayRef<T> drop_front(size_t N = 1) const {
    assert(size() >= N && "Dropping more elements than exist");
    return slice(N, size() - N);
  }

  /// Drop the last \p N elements of the array.
  ArrayRef<T> drop_back(size_t N = 1) const {
    assert(size() >= N && "Dropping more elements than exist");
    return slice(0, size() - N);
  }

  /// Return a copy of *this with the first N elements satisfying the
  /// given predicate removed.
  template <class PredicateT> ArrayRef<T> drop_while(PredicateT Pred) const {
    return ArrayRef<T>(detail::findIf(begin(), end(), Pred, false), end());
  }

  /// Return a copy of *this with the first N elements not satisfying
  /// the given predicate removed.
  template <class PredicateT> ArrayRef<T> drop_until(PredicateT Pred) const {
    return ArrayRef<T>(detail::findIf(begin(), end(), Pred, true), end());
  }

  /// Return a copy of *this with only the first \p N elements.
  ArrayRef<T> take_front(size_t N = 1) const {
    if (N >= size())
      return *this;
    return drop_back(size() - N);
  }

  /// Return a copy of *this with only the last \p N elements.
  ArrayRef<T> take_back(size_t N = 1) const {
    if (N >= size())
      return *this;
    return drop_front(size() - N);
  }

  /// Return the first N elements of this Array that satisfy the given
  /// predicate.
  template <class PredicateT> ArrayRef<T> take_while(PredicateT Pred) const {
    return ArrayRef<T>(begin(), detail::findIf(begin(), end(), Pred, false));
  }

  /// Return the first N elements of this Array that don't satisfy the
  /// given predicate.
  template <class PredicateT> ArrayRef<T> take_until(PredicateT Pred) const {
    return ArrayRef<T>(begin(), detail::findIf(begin(), end(), Pred, true));
  }

  /// @}
  /// @name Operator Overloads
  /// @{
  const T &operator[](size_t Index) const {
    assert(Index < Length && "Invalid index!");
    return Data[Index];
  }

  /// Disallow accidental assignment from a temporary.
  ///
  /// The declaration here is extra complicated so that "arrayRef = {}"
  /// continues to select the move assignment operator.
  template <typename U>
  enable_if_t<is_same_v<U, T>, ArrayRef<T>> &operator=(U &&Temporary) = delete;

  /// Disallow accidental assignment from a temporary.
  ///
  /// The declaration here is extra complicated so that "arrayRef = {}"
  /// continues to select the move assignment operator.
  template <typename U>
  enable_if_t<is_same_v<U, T>, ArrayRef<T>> &
  operator=(std::initializer_list<U>) = delete;

  /// @}
  /// @name Conversion operators
  /// @{

  /// Copy the elements into a std::vector.
  template <typename Vector,
            typename = enable_if_t<detail::IsStdVectorOf<Vector, T>>>
  operator Vector() const {
    return Vector(Data, Data + Length);
  }

  /// @}
};

/// Represent a mutable reference to an array (0 or more elements
/// consecutively in memory), i.e. a start pointer and a length.  It allows
/// various APIs to take and modify consecutive elements easily and
/// conveniently.
///
/// This class does not own the underlying data, it is expected to be used in
/// situations where the data resides in some other buffer, whose lifetime
/// extends past that of the MutableArrayRef. For this reason, it is not in
/// general safe to store a MutableArrayRef.
///
/// This is intended to be trivially copyable, so it should be passed by
/// value.
template <typename T> class [[nodiscard]] MutableArrayRef : public ArrayRef<T> {
public:
  using value_type = T;
  using pointer = value_type *;
  using const_pointer = const value_type *;
  using reference = value_type &;
  using const_reference = const value_type &;
  using iterator = pointer;
  using const_iterator = const_pointer;
  using reverse_iterator = ReverseIterator<T>;
  using const_reverse_iterator = ReverseIterator<const T>;
  using size_type = size_t;
  using difference_type = ptrdiff_t;

  /// Construct an empty MutableArrayRef.
  /*implicit*/ MutableArrayRef() = default;

  /// Construct a MutableArrayRef from a single element.
  /*implicit*/ MutableArrayRef(T &OneElt) : ArrayRef<T>(OneElt) {}

  /// Construct a MutableArrayRef from a pointer and length.
  /*implicit*/ MutableArrayRef(T *data, size_t length)
      : ArrayRef<T>(data, length) {}

  /// Construct a MutableArrayRef from a range.
  MutableArrayRef(T *begin, T *end) : ArrayRef<T>(begin, end) {}

  /// Construct a MutableArrayRef from a type that has data() and size(),
  /// where data() returns a pointer convertible to T *const *.
  template <typename C, typename = enable_if_t<
                            detail::IsContiguousRange<C &, T *const *>>>
  /*implicit*/ constexpr MutableArrayRef(C &&V) : ArrayRef<T>(V) {}

  /// Construct a MutableArrayRef from a C array.
  template <size_t N>
  /*implicit*/ constexpr MutableArrayRef(T (&Arr)[N]) : ArrayRef<T>(Arr) {}

  T *data() const { return const_cast<T *>(ArrayRef<T>::data()); }

  iterator begin() const { return data(); }
  iterator end() const { return data() + this->size(); }

  reverse_iterator rbegin() const { return reverse_iterator(end()); }
  reverse_iterator rend() const { return reverse_iterator(begin()); }

  /// Get the first element.
  T &front() const {
    assert(!this->empty());
    return data()[0];
  }

  /// Get the last element.
  T &back() const {
    assert(!this->empty());
    return data()[this->size() - 1];
  }

  /// Returns the first element and drops it from ArrayRef.
  T &consume_front() {
    T &Ret = front();
    *this = drop_front();
    return Ret;
  }

  /// Returns the last element and drops it from ArrayRef.
  T &consume_back() {
    T &Ret = back();
    *this = drop_back();
    return Ret;
  }

  /// Chop off the first \p N elements of the array, and keep \p M elements
  /// in the array.
  MutableArrayRef<T> slice(size_t N, size_t M) const {
    assert(N + M <= this->size() && "Invalid specifier");
    return MutableArrayRef<T>(this->data() + N, M);
  }

  /// Chop off the first \p N elements of the array.
  MutableArrayRef<T> slice(size_t N) const {
    return slice(N, this->size() - N);
  }

  /// Drop the first \p N elements of the array.
  MutableArrayRef<T> drop_front(size_t N = 1) const {
    assert(this->size() >= N && "Dropping more elements than exist");
    return slice(N, this->size() - N);
  }

  MutableArrayRef<T> drop_back(size_t N = 1) const {
    assert(this->size() >= N && "Dropping more elements than exist");
    return slice(0, this->size() - N);
  }

  /// Return a copy of *this with the first N elements satisfying the
  /// given predicate removed.
  template <class PredicateT>
  MutableArrayRef<T> drop_while(PredicateT Pred) const {
    return MutableArrayRef<T>(detail::findIf(begin(), end(), Pred, false),
                              end());
  }

  /// Return a copy of *this with the first N elements not satisfying
  /// the given predicate removed.
  template <class PredicateT>
  MutableArrayRef<T> drop_until(PredicateT Pred) const {
    return MutableArrayRef<T>(detail::findIf(begin(), end(), Pred, true),
                              end());
  }

  /// Return a copy of *this with only the first \p N elements.
  MutableArrayRef<T> take_front(size_t N = 1) const {
    if (N >= this->size())
      return *this;
    return drop_back(this->size() - N);
  }

  /// Return a copy of *this with only the last \p N elements.
  MutableArrayRef<T> take_back(size_t N = 1) const {
    if (N >= this->size())
      return *this;
    return drop_front(this->size() - N);
  }

  /// Return the first N elements of this Array that satisfy the given
  /// predicate.
  template <class PredicateT>
  MutableArrayRef<T> take_while(PredicateT Pred) const {
    return MutableArrayRef<T>(begin(),
                              detail::findIf(begin(), end(), Pred, false));
  }

  /// Return the first N elements of this Array that don't satisfy the
  /// given predicate.
  template <class PredicateT>
  MutableArrayRef<T> take_until(PredicateT Pred) const {
    return MutableArrayRef<T>(begin(),
                              detail::findIf(begin(), end(), Pred, true));
  }

  /// @}
  /// @name Operator Overloads
  /// @{
  T &operator[](size_t Index) const {
    assert(Index < this->size() && "Invalid index!");
    return data()[Index];
  }
};

/// @name ArrayRef Deduction guides
/// @{
/// Deduction guide to construct an ArrayRef from a single element.
template <typename T> ArrayRef(const T &OneElt) -> ArrayRef<T>;

/// Deduction guide to construct an ArrayRef from a pointer and length
template <typename T> ArrayRef(const T *data, size_t length) -> ArrayRef<T>;

/// Deduction guide to construct an ArrayRef from a range
template <typename T> ArrayRef(const T *data, const T *end) -> ArrayRef<T>;

/// Deduction guide to construct an ArrayRef from a SmallVector
template <typename T> ArrayRef(const SmallVectorImpl<T> &Vec) -> ArrayRef<T>;

/// Deduction guide to construct an ArrayRef from a SmallVector
template <typename T, unsigned N>
ArrayRef(const SmallVector<T, N> &Vec) -> ArrayRef<T>;

/// Deduction guide to construct an ArrayRef from a std::vector (an instance of
/// a two-parameter template with data() and size()).
template <template <typename, typename> class Vector, typename T, typename A,
          typename = enable_if_t<
              detail::IsContiguousRange<const Vector<T, A> &, const T *const *>>>
ArrayRef(const Vector<T, A> &Vec) -> ArrayRef<T>;

/// Deduction guide to construct an ArrayRef from a std::array (an instance of
/// a template of a type and a size with data() and size()).
template <template <typename, size_t> class Array, typename T, size_t N,
          typename = enable_if_t<
              detail::IsContiguousRange<const Array<T, N> &, const T *const *>>>
ArrayRef(const Array<T, N> &Vec) -> ArrayRef<T>;

/// Deduction guide to construct an ArrayRef from an ArrayRef (const)
template <typename T> ArrayRef(const ArrayRef<T> &Vec) -> ArrayRef<T>;

/// Deduction guide to construct an ArrayRef from an ArrayRef
template <typename T> ArrayRef(ArrayRef<T> &Vec) -> ArrayRef<T>;

/// Deduction guide to construct an ArrayRef from a C array.
template <typename T, size_t N> ArrayRef(const T (&Arr)[N]) -> ArrayRef<T>;

/// @}

/// @name MutableArrayRef Deduction guides
/// @{
/// Deduction guide to construct a `MutableArrayRef` from a single element
template <class T> MutableArrayRef(T &OneElt) -> MutableArrayRef<T>;

/// Deduction guide to construct a `MutableArrayRef` from a pointer and
/// length.
template <class T>
MutableArrayRef(T *data, size_t length) -> MutableArrayRef<T>;

/// Deduction guide to construct a `MutableArrayRef` from a `SmallVector`.
template <class T>
MutableArrayRef(SmallVectorImpl<T> &Vec) -> MutableArrayRef<T>;

template <class T, unsigned N>
MutableArrayRef(SmallVector<T, N> &Vec) -> MutableArrayRef<T>;

/// Deduction guide to construct a `MutableArrayRef` from a `std::vector` (an
/// instance of a two-parameter template with data() and size()).
template <template <typename, typename> class Vector, typename T, typename A,
          typename = enable_if_t<
              detail::IsContiguousRange<Vector<T, A> &, T *const *>>>
MutableArrayRef(Vector<T, A> &Vec) -> MutableArrayRef<T>;

/// Deduction guide to construct a `MutableArrayRef` from a `std::array` (an
/// instance of a template of a type and a size with data() and size()).
template <template <typename, size_t> class Array, typename T, size_t N,
          typename = enable_if_t<
              detail::IsContiguousRange<Array<T, N> &, T *const *>>>
MutableArrayRef(Array<T, N> &Vec) -> MutableArrayRef<T>;

/// Deduction guide to construct a `MutableArrayRef` from a C array.
template <typename T, size_t N>
MutableArrayRef(T (&Arr)[N]) -> MutableArrayRef<T>;

/// @}
/// @name ArrayRef Comparison Operators
/// @{

template <typename T> inline bool operator==(ArrayRef<T> LHS, ArrayRef<T> RHS) {
  return LHS.equals(RHS);
}

template <typename T>
[[nodiscard]] inline bool operator==(const SmallVectorImpl<T> &LHS,
                                     ArrayRef<T> RHS) {
  return ArrayRef<T>(LHS).equals(RHS);
}

template <typename T> inline bool operator!=(ArrayRef<T> LHS, ArrayRef<T> RHS) {
  return !(LHS == RHS);
}

template <typename T>
[[nodiscard]] inline bool operator!=(const SmallVectorImpl<T> &LHS,
                                     ArrayRef<T> RHS) {
  return !(LHS == RHS);
}

template <typename T> inline bool operator<(ArrayRef<T> LHS, ArrayRef<T> RHS) {
  // Unsigned bytes order as memcmp orders them, as
  // std::lexicographical_compare uses.
  if constexpr (is_same_v<remove_cv_t<T>, unsigned char>) {
    size_t N = LHS.size() < RHS.size() ? LHS.size() : RHS.size();
    if (int Res = N ? __builtin_memcmp(LHS.data(), RHS.data(), N) : 0)
      return Res < 0;
    return LHS.size() < RHS.size();
  }
  const T *L = LHS.begin(), *LE = LHS.end(), *R = RHS.begin(), *RE = RHS.end();
  for (; L != LE && R != RE; ++L, ++R) {
    if (*L < *R)
      return true;
    if (*R < *L)
      return false;
  }
  return L == LE && R != RE;
}

template <typename T> inline bool operator>(ArrayRef<T> LHS, ArrayRef<T> RHS) {
  return RHS < LHS;
}

template <typename T> inline bool operator<=(ArrayRef<T> LHS, ArrayRef<T> RHS) {
  return !(LHS > RHS);
}

template <typename T> inline bool operator>=(ArrayRef<T> LHS, ArrayRef<T> RHS) {
  return !(LHS < RHS);
}

/// @}

template <typename T> hash_code hash_value(ArrayRef<T> S) {
  return hash_combine_range(S);
}

/// Inline ArrayRef overloads of the xxhash entry points declared
/// out-of-line in llvm/Support/xxhash.h. They live here so xxhash.h can stay
/// free of ADT dependencies.
inline uint64_t xxh3_64bits(ArrayRef<uint8_t> data) {
  return xxh3_64bits(data.data(), data.size());
}
inline XXH128_hash_t xxh3_128bits(ArrayRef<uint8_t> data) {
  return xxh3_128bits(data.data(), data.size());
}

// Provide DenseMapInfo for ArrayRefs.
template <typename T> struct DenseMapInfo<ArrayRef<T>, void> {
  static unsigned getHashValue(ArrayRef<T> Val) {
    return (unsigned)(hash_value(Val));
  }

  static bool isEqual(ArrayRef<T> LHS, ArrayRef<T> RHS) { return LHS == RHS; }
};

} // end namespace llvm

#endif // LLVM_ADT_ARRAYREF_H
