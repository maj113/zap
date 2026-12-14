//===--- Demangle.h ---------------------------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_DEMANGLE_DEMANGLE_H
#define LLVM_DEMANGLE_DEMANGLE_H

#include "DemangleConfig.h"
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace llvm {
namespace itanium_demangle {
class OutputBuffer;
} // namespace itanium_demangle

/// This is a llvm local version of __cxa_demangle. Other than the name and
/// being in the llvm namespace it is identical.
///
/// The mangled_name is demangled into buf and returned. If the buffer is not
/// large enough, realloc is used to expand it.
///
/// The *status will be set to a value from the following enumeration
enum : int {
  demangle_unknown_error = -4,
  demangle_invalid_args = -3,
  demangle_invalid_mangled_name = -2,
  demangle_memory_alloc_failure = -1,
  demangle_success = 0,
};

/// Returns a non-NULL pointer to a NUL-terminated C style string
/// that should be explicitly freed, if successful. Otherwise, may return
/// nullptr if mangled_name is not a valid mangling or is nullptr.
DEMANGLE_ABI char *itaniumDemangle(std::string_view mangled_name,
                                   bool ParseParams = true);

/// itaniumDemangle's text appended to OB; false if mangled_name does not
/// demangle.
DEMANGLE_ABI bool itaniumDemangle(std::string_view mangled_name,
                                  itanium_demangle::OutputBuffer &OB,
                                  bool ParseParams);

enum MSDemangleFlags {
  MSDF_None = 0,
  MSDF_NoAccessSpecifier = 1 << 1,
  /// Don't write the calling convention (`__cdecl`, `__stdcall`...) in function
  /// and function pointers.
  MSDF_NoCallingConvention = 1 << 2,
  /// Don't write the return type for functions. That flag doesn't apply to the
  /// return type of function pointers since it is an essential part of their
  /// type.
  MSDF_NoReturnType = 1 << 3,
  MSDF_NoMemberType = 1 << 4,
  MSDF_NoVariableType = 1 << 5,
  MSDF_NoTagSpecifier = 1 << 6,
  /// Don't write "(void)" for functions that take no parameters.
  MSDF_NoVoidParameter = 1 << 7,
  /// Don't add decoration to RTTI type descriptors:
  ///   struct MyStruct `RTTI Type Descriptor Name'
  /// will instead output
  ///   struct MyStruct
  MSDF_NoDecorativeRTTITypeDescriptor = 1 << 8,
  /// Do not insert a space between template arguments (matches MSVC).
  MSDF_CompactTemplateLists = 1 << 9,
  /// Add a space between nested closing braces of templates.
  MSDF_SplitTemplateClosers = 1 << 10,
};

/// Demangles the Microsoft symbol pointed at by mangled_name and returns it.
/// Returns a pointer to the start of a null-terminated demangled string on
/// success, or nullptr on error.
/// If n_read is non-null and demangling was successful, it receives how many
/// bytes of the input string were consumed.
/// status receives one of the demangle_ enum entries above if it's not nullptr.
/// Flags controls various details of the demangled representation.
DEMANGLE_ABI char *microsoftDemangle(std::string_view mangled_name,
                                     size_t *n_read, int *status,
                                     MSDemangleFlags Flags = MSDF_None);

DEMANGLE_ABI std::optional<size_t>
getArm64ECInsertionPointInMangledName(std::string_view MangledName);

// Demangles a Rust v0 mangled symbol.
DEMANGLE_ABI char *rustDemangle(std::string_view MangledName);

// Demangles a D mangled symbol.
DEMANGLE_ABI char *dlangDemangle(std::string_view MangledName);

/// Attempt to demangle a string using different demangling schemes.
/// The function uses heuristics to determine which demangling scheme to use.
/// \param MangledName - reference to string to demangle.
/// \returns - the demangled string, or a copy of the input string if no
/// demangling occurred.
DEMANGLE_ABI std::string demangle(std::string_view MangledName);

/// Storage that demangle(MangledName, Buffer) reuses from call to call, so a
/// caller demangling many names allocates once instead of twice per name.
struct DemangleBuffer {
  char *Data = nullptr;
  size_t Capacity = 0;

  DemangleBuffer() = default;
  DemangleBuffer(const DemangleBuffer &) = delete;
  DemangleBuffer &operator=(const DemangleBuffer &) = delete;
  DEMANGLE_ABI ~DemangleBuffer();
};

/// The text demangle(MangledName) returns, written into Buffer; it stays
/// valid until the next call with Buffer.
DEMANGLE_ABI std::string_view demangle(std::string_view MangledName,
                                       DemangleBuffer &Buffer);

DEMANGLE_ABI bool nonMicrosoftDemangle(std::string_view MangledName,
                                       std::string &Result,
                                       bool CanHaveLeadingDot = true,
                                       bool ParseParams = true);

/// "Partial" demangler. This supports demangling a string into an AST
/// (typically an intermediate stage in itaniumDemangle) and querying certain
/// properties or partially printing the demangled name.
struct ItaniumPartialDemangler {
  DEMANGLE_ABI ItaniumPartialDemangler();

  /// Demangle into an AST. Subsequent calls to the rest of the member functions
  /// implicitly operate on the AST this produces.
  /// \return true on error, false otherwise
  DEMANGLE_ABI bool partialDemangle(const char *MangledName);

  /// Get the entire name of this function. Buf and N behave like the second
  /// and third parameters to __cxa_demangle.
  DEMANGLE_ABI char *getFunctionName(char *Buf, size_t *N) const;

  /// If this symbol describes a function.
  DEMANGLE_ABI bool isFunction() const;

  DEMANGLE_ABI ~ItaniumPartialDemangler();

private:
  void *RootNode;
  void *Context;
};
} // namespace llvm

#endif
