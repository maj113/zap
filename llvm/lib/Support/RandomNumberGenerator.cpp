//===-- RandomNumberGenerator.cpp - Implement RNG class -------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements getRandomBytes.
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/RandomNumberGenerator.h"

#include "llvm/Support/Error.h"
#ifdef _WIN32
#include "llvm/Support/Process.h"
#include <algorithm>
#include <cstring>
#else
#include "Unix/Unix.h"
#endif

using namespace llvm;

// Get random vector of specified size
std::error_code llvm::getRandomBytes(void *Buffer, size_t Size) {
#ifdef _WIN32
  // Process::GetRandomNumber: CryptGenRandom would load advapi32, cryptbase,
  // cryptsp and rsaenh. Its one user is lld's --build-id=uuid.
  for (char *Out = static_cast<char *>(Buffer); Size;) {
    unsigned Bits = sys::Process::GetRandomNumber();
    size_t N = std::min(Size, sizeof(Bits));
    std::memcpy(Out, &Bits, N);
    Out += N;
    Size -= N;
  }
  return std::error_code();
#else
  int Fd = open("/dev/urandom", O_RDONLY);
  if (Fd != -1) {
    std::error_code Ret;
    ssize_t BytesRead = read(Fd, Buffer, Size);
    if (BytesRead == -1)
      Ret = errnoAsErrorCode();
    else if (BytesRead != static_cast<ssize_t>(Size))
      Ret = std::error_code(EIO, std::system_category());
    if (close(Fd) == -1)
      Ret = errnoAsErrorCode();

    return Ret;
  }
  return errnoAsErrorCode();
#endif
}
