//===- Utils.h - Common Utilities -------------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_UTILS_TABLEGEN_COMMON_UTILS_H
#define LLVM_UTILS_TABLEGEN_COMMON_UTILS_H

#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/StringRef.h"
#include <string>
#include <utility>

namespace llvm {
class Record;
struct TableGenOutputFiles;

/// Sort an array of Records on the "Name" field, and check for records with
/// duplicate "Name" field. If duplicates are found, report a fatal error.
void sortAndReportDuplicates(MutableArrayRef<const Record *> Records,
                             StringRef ObjectName);

/// Moves the body of each top-level `#ifdef Macro` block that IfDefEmitter
/// wrote into its own file, FilenamePrefix + Suffix, and leaves an #include of
/// that file inside the block. A translation unit that defines one macro then
/// no longer scans the other sections of a large output file. Every listed
/// file is written, empty when the block is missing, because the build
/// declares them as outputs. Suffixes must outlive the result.
TableGenOutputFiles
splitIfDefSections(std::string MainFile, StringRef FilenamePrefix,
                   ArrayRef<std::pair<StringRef, StringRef>> MacroAndSuffix);

} // namespace llvm

#endif // LLVM_UTILS_TABLEGEN_COMMON_UTILS_H
