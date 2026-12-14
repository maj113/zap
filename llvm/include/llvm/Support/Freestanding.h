//===-- llvm/Support/Freestanding.h - Base-layer primitives -----*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// What the ADT and Support base layer takes from the compiler instead of the C
// and C++ standard library headers: the fixed-width integer types, assert,
// placement new, and the integer limits. The type traits are in
// llvm/Support/type_traits.h.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_FREESTANDING_H
#define LLVM_SUPPORT_FREESTANDING_H

#include "llvm/Support/ErrorHandling.h"

// The types <stdint.h> declares, from the compiler's predefined macros. They
// are the same types, so a later <stdint.h> may declare them again. size_t and
// ptrdiff_t come from the compiler's own <stddef.h> (llvm/Support/Compiler.h).
typedef __INT8_TYPE__ int8_t;
typedef __INT16_TYPE__ int16_t;
typedef __INT32_TYPE__ int32_t;
typedef __INT64_TYPE__ int64_t;
typedef __UINT8_TYPE__ uint8_t;
typedef __UINT16_TYPE__ uint16_t;
typedef __UINT32_TYPE__ uint32_t;
typedef __UINT64_TYPE__ uint64_t;
typedef __INTPTR_TYPE__ intptr_t;
typedef __UINTPTR_TYPE__ uintptr_t;

// <assert.h>'s assert. A later <assert.h> replaces it with its own.
#ifndef assert
#ifdef NDEBUG
#define assert(e) ((void)0)
#else
#define assert(e)                                                              \
  ((e) ? (void)0 : ::llvm::llvm_unreachable_internal(#e, __FILE__, __LINE__))
#endif
#endif

namespace llvm {

/// Selects the placement form of operator new below:
/// `new (Ptr, PlacementNew) T(...)` constructs a T in the storage at Ptr.
struct PlacementNewTag {};
inline constexpr PlacementNewTag PlacementNew{};

/// The largest and smallest values of the integer type T.
template <typename T>
inline constexpr T IntegerMax =
    T(-1) > T(0) ? T(~T(0))
                 : T((T(1) << (sizeof(T) * __CHAR_BIT__ - 2)) - 1 +
                     (T(1) << (sizeof(T) * __CHAR_BIT__ - 2)));
template <> inline constexpr bool IntegerMax<bool> = true;
template <typename T>
inline constexpr T IntegerMin = T(-1) > T(0) ? T(0) : T(-IntegerMax<T> - 1);

/// The number of value bits of the integer type T (the sign bit excluded), as
/// std::numeric_limits<T>::digits.
template <typename T>
inline constexpr int IntegerDigits =
    int(sizeof(T) * __CHAR_BIT__) - (T(-1) > T(0) ? 0 : 1);
template <> inline constexpr int IntegerDigits<bool> = 1;

} // namespace llvm

// The standard library's own namespaces, for the declarations below: MSVC's
// STL (Zap on Windows) declares everything in std; on Linux libc++ declares it
// in an inline namespace (std::__1) and libstdc++ in a few (std::__cxx11 for
// the strings, std::_V2 for error_category). <cstddef> brings their
// configuration macros and nothing heavy.
#if defined(_WIN32)
#define LLVM_STD_BEGIN namespace std {
#define LLVM_STD_END }
#define LLVM_STD_STRING_BEGIN
#define LLVM_STD_STRING_END
#define LLVM_STD_ERROR_CATEGORY_BEGIN
#define LLVM_STD_ERROR_CATEGORY_END
#else
#include <cstddef>
#if defined(_LIBCPP_VERSION)
#define LLVM_STD_BEGIN _LIBCPP_BEGIN_NAMESPACE_STD
#define LLVM_STD_END _LIBCPP_END_NAMESPACE_STD
#define LLVM_STD_STRING_BEGIN
#define LLVM_STD_STRING_END
#define LLVM_STD_ERROR_CATEGORY_BEGIN
#define LLVM_STD_ERROR_CATEGORY_END
#elif defined(__GLIBCXX__)
#define LLVM_STD_BEGIN                                                         \
  namespace std _GLIBCXX_VISIBILITY(default) {                                 \
  _GLIBCXX_BEGIN_NAMESPACE_VERSION
#define LLVM_STD_END                                                           \
  _GLIBCXX_END_NAMESPACE_VERSION                                               \
  }
#if _GLIBCXX_USE_CXX11_ABI
#define LLVM_STD_STRING_BEGIN inline namespace __cxx11 {
#define LLVM_STD_STRING_END }
#else
#define LLVM_STD_STRING_BEGIN
#define LLVM_STD_STRING_END
#endif
#define LLVM_STD_ERROR_CATEGORY_BEGIN inline namespace _V2 {
#define LLVM_STD_ERROR_CATEGORY_END }
#else
#error "Declarations for this C++ standard library are not written"
#endif
#endif

// The names of two protocols, declared as the standard library declares them,
// so the base layer takes part without the standard headers: the class
// templates of structured bindings (<utility>), which a class specializes, and
// the iterator category tags (<iterator>), which an iterator names and the
// standard algorithms read.
LLVM_STD_BEGIN
template <class T> struct tuple_size;
template <__SIZE_TYPE__ I, class T> struct tuple_element;
struct input_iterator_tag;
struct output_iterator_tag;
struct forward_iterator_tag;
struct bidirectional_iterator_tag;
struct random_access_iterator_tag;
LLVM_STD_END

// Standard library types by name, declared as the standard library declares
// them, without default template arguments, for the interfaces that take or
// return one (StringRef::str(), raw_fd_ostream's error_code). Using such an
// interface needs the standard header.
LLVM_STD_BEGIN
template <class Elem> struct char_traits;
template <class T> class allocator;
LLVM_STD_STRING_BEGIN
template <class Elem, class Traits, class Alloc> class basic_string;
LLVM_STD_STRING_END
using string = basic_string<char, char_traits<char>, allocator<char>>;
using wstring = basic_string<wchar_t, char_traits<wchar_t>, allocator<wchar_t>>;
template <class Elem, class Traits> class basic_string_view;
using string_view = basic_string_view<char, char_traits<char>>;
using wstring_view = basic_string_view<wchar_t, char_traits<wchar_t>>;
class error_code;
LLVM_STD_ERROR_CATEGORY_BEGIN
class error_category;
LLVM_STD_ERROR_CATEGORY_END
enum class errc;
template <class Enum> struct is_error_code_enum;
template <class Enum> struct is_error_condition_enum;
struct nullopt_t;
template <class T> class optional;
template <class Signature> class function;
template <class T> struct default_delete;
template <class T, class Deleter> class unique_ptr;
template <class T, class Alloc> class vector;
template <class T> struct hash;
LLVM_STD_END

#undef LLVM_STD_BEGIN
#undef LLVM_STD_END
#undef LLVM_STD_STRING_BEGIN
#undef LLVM_STD_STRING_END
#undef LLVM_STD_ERROR_CATEGORY_BEGIN
#undef LLVM_STD_ERROR_CATEGORY_END

// Not noexcept, so the compiler adds no null check before the construction.
inline void *operator new(size_t, void *Ptr, llvm::PlacementNewTag) {
  return Ptr;
}
inline void operator delete(void *, void *, llvm::PlacementNewTag) {}

#endif // LLVM_SUPPORT_FREESTANDING_H
