//===- llvm/Support/ErrorOr.h - Error Smart Pointer -------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
///
/// Provides ErrorOr<T> smart pointer.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_ERROROR_H
#define LLVM_SUPPORT_ERROROR_H

#include "llvm/Support/Freestanding.h"
#include "llvm/Support/type_traits.h"

namespace llvm {

/// Represents either an error or a value T.
///
/// ErrorOr<T> is a pointer-like class that represents the result of an
/// operation. The result is either an error, or a value of type T. This is
/// designed to emulate the usage of returning a pointer where nullptr indicates
/// failure. However instead of just knowing that the operation failed, we also
/// have an error_code that describes why it failed.
///
/// It is used like the following.
/// \code
///   ErrorOr<Buffer> getBuffer();
///
///   auto buffer = getBuffer();
///   if (error_code ec = buffer.getError())
///     return ec;
///   buffer->write("adena");
/// \endcode
///
///
/// Implicit conversion to bool returns true if there is a usable value. The
/// unary * and -> operators provide pointer like access to the value. Accessing
/// the value when there is an error has undefined behavior.
///
/// When T is a reference type the behavior is slightly different. The reference
/// is held as a pointer, and there is special handling to make operator -> work
/// as if T was not a reference.
///
/// T cannot be a rvalue reference.
///
/// The error is held as a std::error_code's value and category, so this header
/// does not include <system_error>; making or reading one needs it.
namespace detail {
/// A std::error_code's value and category.
struct ErrorCodeStorage {
  int Value;
  const std::error_category *Category;
};
} // namespace detail

template<class T>
class ErrorOr {
  template <class OtherT> friend class ErrorOr;

  static constexpr bool isRef = is_reference_v<T>;

  /// std::error_code, named dependently: the class template is defined before
  /// the type is complete.
  using error_code = typename DependentType<T, std::error_code>::type;

  /// A reference, held as a pointer, as std::reference_wrapper holds it.
  class wrap {
    remove_reference_t<T> *Ptr;

  public:
    wrap(remove_reference_t<T> &Ref) : Ptr(&Ref) {}
    remove_reference_t<T> &get() const { return *Ptr; }
    operator remove_reference_t<T> &() const { return *Ptr; }
  };

public:
  using storage_type = conditional_t<isRef, wrap, T>;

private:
  using reference = remove_reference_t<T> &;
  using const_reference = const remove_reference_t<T> &;
  using pointer = remove_reference_t<T> *;
  using const_pointer = const remove_reference_t<T> *;

public:
  template <class E>
  ErrorOr(E ErrorCode,
          enable_if_t<std::is_error_code_enum<E>::value ||
                          std::is_error_condition_enum<E>::value,
                      void *> = nullptr)
      : HasError(true) {
    setError(make_error_code(ErrorCode));
  }

  ErrorOr(error_code EC) : HasError(true) { setError(EC); }

  template <class OtherT>
  ErrorOr(OtherT &&Val,
          enable_if_t<is_convertible_v<OtherT, T>> * = nullptr)
      : HasError(false) {
    ::new ((void *)getStorage(), PlacementNew)
        storage_type(static_cast<OtherT &&>(Val));
  }

  ErrorOr(const ErrorOr &Other) {
    copyConstruct(Other);
  }

  template <class OtherT>
  ErrorOr(const ErrorOr<OtherT> &Other,
          enable_if_t<is_convertible_v<OtherT, T>> * = nullptr) {
    copyConstruct(Other);
  }

  template <class OtherT>
  explicit ErrorOr(
      const ErrorOr<OtherT> &Other,
      enable_if_t<!is_convertible_v<OtherT, const T &>> * = nullptr) {
    copyConstruct(Other);
  }

  ErrorOr(ErrorOr &&Other) {
    moveConstruct(static_cast<ErrorOr &&>(Other));
  }

  template <class OtherT>
  ErrorOr(ErrorOr<OtherT> &&Other,
          enable_if_t<is_convertible_v<OtherT, T>> * = nullptr) {
    moveConstruct(static_cast<ErrorOr<OtherT> &&>(Other));
  }

  // This might eventually need SFINAE but it's more complex than is_convertible
  // & I'm too lazy to write it right now.
  template <class OtherT>
  explicit ErrorOr(
      ErrorOr<OtherT> &&Other,
      enable_if_t<!is_convertible_v<OtherT, T>> * = nullptr) {
    moveConstruct(static_cast<ErrorOr<OtherT> &&>(Other));
  }

  ErrorOr &operator=(const ErrorOr &Other) {
    copyAssign(Other);
    return *this;
  }

  ErrorOr &operator=(ErrorOr &&Other) {
    moveAssign(static_cast<ErrorOr &&>(Other));
    return *this;
  }

  ~ErrorOr() {
    if (!HasError)
      getStorage()->~storage_type();
  }

  /// Return false if there is an error.
  explicit operator bool() const {
    return !HasError;
  }

  reference get() { return *getStorage(); }
  const_reference get() const { return const_cast<ErrorOr<T> *>(this)->get(); }

  error_code getError() const {
    if (!HasError)
      return error_code();
    return error_code(ErrorStorage.Value, *ErrorStorage.Category);
  }

  pointer operator ->() {
    return toPointer(getStorage());
  }

  const_pointer operator->() const { return toPointer(getStorage()); }

  reference operator *() {
    return *getStorage();
  }

  const_reference operator*() const { return *getStorage(); }

private:
  template <class OtherT>
  void copyConstruct(const ErrorOr<OtherT> &Other) {
    if (!Other.HasError) {
      // Get the other value.
      HasError = false;
      ::new ((void *)getStorage(), PlacementNew)
          storage_type(*Other.getStorage());
    } else {
      // Get other's error.
      HasError = true;
      ErrorStorage = Other.ErrorStorage;
    }
  }

  template <class T1>
  static bool compareThisIfSameType(const T1 &a, const T1 &b) {
    return &a == &b;
  }

  template <class T1, class T2>
  static bool compareThisIfSameType(const T1 &, const T2 &) {
    return false;
  }

  template <class OtherT>
  void copyAssign(const ErrorOr<OtherT> &Other) {
    if (compareThisIfSameType(*this, Other))
      return;

    this->~ErrorOr();
    ::new ((void *)this, PlacementNew) ErrorOr(Other);
  }

  template <class OtherT>
  void moveConstruct(ErrorOr<OtherT> &&Other) {
    if (!Other.HasError) {
      // Get the other value.
      HasError = false;
      ::new ((void *)getStorage(), PlacementNew) storage_type(
          static_cast<typename ErrorOr<OtherT>::storage_type &&>(
              *Other.getStorage()));
    } else {
      // Get other's error.
      HasError = true;
      ErrorStorage = Other.ErrorStorage;
    }
  }

  template <class OtherT>
  void moveAssign(ErrorOr<OtherT> &&Other) {
    if (compareThisIfSameType(*this, Other))
      return;

    this->~ErrorOr();
    ::new ((void *)this, PlacementNew)
        ErrorOr(static_cast<ErrorOr<OtherT> &&>(Other));
  }

  pointer toPointer(pointer Val) {
    return Val;
  }

  const_pointer toPointer(const_pointer Val) const { return Val; }

  pointer toPointer(wrap *Val) {
    return &Val->get();
  }

  const_pointer toPointer(const wrap *Val) const { return &Val->get(); }

  storage_type *getStorage() {
    assert(!HasError && "Cannot get value when an error exists!");
    return &TStorage;
  }

  const storage_type *getStorage() const {
    assert(!HasError && "Cannot get value when an error exists!");
    return &TStorage;
  }

  template <class EC> void setError(const EC &Code) {
    ErrorStorage.Value = Code.value();
    ErrorStorage.Category = &Code.category();
  }

  union {
    storage_type TStorage;
    detail::ErrorCodeStorage ErrorStorage;
  };
  bool HasError : 1;
};

template <class T, class E>
enable_if_t<std::is_error_code_enum<E>::value ||
                std::is_error_condition_enum<E>::value,
            bool>
operator==(const ErrorOr<T> &Err, E Code) {
  return Err.getError() == Code;
}

} // end namespace llvm

#endif // LLVM_SUPPORT_ERROROR_H
