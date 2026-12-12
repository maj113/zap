//===- llvm/Support/ExponentialBackoff.h ------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/ExponentialBackoff.h"
#include "llvm/Support/Process.h"
#include <thread>

using namespace llvm;

bool ExponentialBackoff::waitForNextAttempt() {
  auto Now = std::chrono::steady_clock::now();
  if (Now >= EndTime)
    return false;

  duration CurMaxWait = std::min(MinWait * CurrentMultiplier, MaxWait);
  // A jittered wait in [MinWait, CurMaxWait]. Not std::random_device: MSVC's
  // calls rand_s, which loads advapi32.dll.
  uint64_t Range = uint64_t(CurMaxWait.count() - MinWait.count()) + 1;
  duration Jittered(MinWait.count() +
                    duration::rep(sys::Process::GetRandomNumber() % Range));
  duration WaitDuration = std::min(Jittered, EndTime - Now);
  if (CurMaxWait < MaxWait)
    CurrentMultiplier *= 2;
  std::this_thread::sleep_for(WaitDuration);
  return true;
}
