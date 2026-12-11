//===- Caching.h - LLVM Local File Cache ------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines CachedFileStream and AddStreamFn, the output-stream
// callback through which LTO hands object files to the linker.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_CACHING_H
#define LLVM_SUPPORT_CACHING_H

#include "llvm/Support/Compiler.h"
#include "llvm/Support/Error.h"
#include "llvm/Support/MemoryBuffer.h"

namespace llvm {

/// This class wraps an output stream for a file. Most clients should just be
/// able to return an instance of this base class from the stream callback, but
/// if a client needs to perform some action after the stream is written to,
/// that can be done by deriving from this class and overriding the destructor
/// or the commit() method.
/// Before destruction of this class, either commit() or abort() must be called.
class CachedFileStream {
public:
  CachedFileStream(std::unique_ptr<raw_pwrite_stream> OS,
                   std::string OSPath = "")
      : OS(std::move(OS)), ObjectPathName(OSPath) {}

  /// Must be called after the writes to OS have been completed successfully
  /// but before the CachedFileStream object is destroyed.
  virtual Error commit() {
    if (Committed)
      return createStringError(make_error_code(std::errc::invalid_argument),
                               Twine("CacheStream already committed."));
    if (Aborted)
      return createStringError(make_error_code(std::errc::invalid_argument),
                               "CacheStream already aborted.");
    Committed = true;

    return Error::success();
  }

  virtual Error commit(std::unique_ptr<MemoryBuffer> MemBuf) {
    return commit();
  }

  /// Must be called if the file was not committed before its destroyed (for
  /// example if some writes didn't complete).
  virtual Error abort() {
    if (Committed)
      return createStringError(make_error_code(std::errc::invalid_argument),
                               "CacheStream already committed.");

    OS.reset();
    Aborted = true;
    return Error::success();
  }

  bool Committed = false;
  bool Aborted = false;
  std::unique_ptr<raw_pwrite_stream> OS;
  std::string ObjectPathName;
  virtual ~CachedFileStream() {
    if (!Committed && !Aborted)
      report_fatal_error("CachedFileStream was not committed or aborted.\n");
  }
};

/// This type defines the callback to add a file that is generated on the fly.
///
/// Stream callbacks must be thread safe.
using AddStreamFn = std::function<Expected<std::unique_ptr<CachedFileStream>>(
    unsigned Task, const Twine &ModuleName)>;
} // namespace llvm

#endif
