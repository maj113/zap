//===--- OffloadArch.h - Definition of offloading architectures --- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_CLANG_BASIC_OFFLOADARCH_H
#define LLVM_CLANG_BASIC_OFFLOADARCH_H

#include "llvm/ADT/StringRef.h"
#include "llvm/TargetParser/Triple.h"
#include <cstdint>
#include <tuple>

namespace clang {

/// A processor an offloading action can target. The GPU processors are no
/// longer recognized: the NVPTX, AMDGPU and Intel GPU targets were removed, so
/// only the payload-free architectures can be constructed.
class OffloadArch {
public:
  enum class TargetArch : uint8_t {
    Unused,      // Default-constructed; no architecture bound.
    Unknown,     // A name that matched no known architecture.
    NVPTX,
    AMDGPU,
    AMDGCNSPIRV, // The 'amdgcnspirv' pseudo target.
    IntelCPU,    // The 'graniterapids' processor.
    IntelGPU,
    IntelIGCA,
    Generic,     // The 'generic' processor model.
  };

private:
  TargetArch V = TargetArch::Unused;

  constexpr OffloadArch(TargetArch V) : V(V) {}

public:
  constexpr OffloadArch() = default;

  /// Intel CPU offload, which has a single target.
  static constexpr OffloadArch getIntelCPU() { return {TargetArch::IntelCPU}; }
  static constexpr OffloadArch getUnused() { return {TargetArch::Unused}; }
  static constexpr OffloadArch getUnknown() { return {TargetArch::Unknown}; }
  static constexpr OffloadArch getAMDGCNSPIRV() {
    return {TargetArch::AMDGCNSPIRV};
  }
  static constexpr OffloadArch getGeneric() { return {TargetArch::Generic}; }

  TargetArch targetArch() const { return V; }

  bool isNVPTX() const { return V == TargetArch::NVPTX; }
  bool isAMDGPU() const { return V == TargetArch::AMDGPU; }
  bool isAMDGCNSPIRV() const { return V == TargetArch::AMDGCNSPIRV; }
  bool isIntelCPU() const { return V == TargetArch::IntelCPU; }
  bool isIntelGPU() const { return V == TargetArch::IntelGPU; }
  bool isIntelIGCA() const { return V == TargetArch::IntelIGCA; }
  bool isIntel() const { return isIntelCPU() || isIntelGPU() || isIntelIGCA(); }
  bool isGeneric() const { return V == TargetArch::Generic; }
  bool isUnused() const { return V == TargetArch::Unused; }
  bool isUnknown() const { return V == TargetArch::Unknown; }

  bool operator==(const OffloadArch &Other) const { return V == Other.V; }
  bool operator!=(const OffloadArch &Other) const { return !(*this == Other); }
  bool operator<(const OffloadArch &Other) const { return V < Other.V; }
};

const char *OffloadArchToString(OffloadArch A);

// Convert a string to an OffloadArch. Returns an Unknown OffloadArch if the
// string is not recognized.
OffloadArch StringToOffloadArch(llvm::StringRef S);

llvm::Triple OffloadArchToTriple(const llvm::Triple &DefaultToolchainTriple,
                                 OffloadArch ID);

/// Represents a bound architecture for offload / multiple architecture
/// compilation.
struct BoundArch {
  llvm::StringRef ArchName;

  /// The parsed offload architecture.
  /// Will be an Unknown OffloadArch if ArchName is not recognized.
  OffloadArch Arch = OffloadArch::getUnused();

  BoundArch() = default;
  explicit BoundArch(llvm::StringRef Name)
      : ArchName(Name), Arch(Name.empty() ? OffloadArch::getUnknown()
                                          : StringToOffloadArch(Name)) {}

  BoundArch(llvm::StringRef Name, OffloadArch A) : ArchName(Name), Arch(A) {}

  bool empty() const { return ArchName.empty(); }
  explicit operator bool() const { return !Arch.isUnused(); }

  bool operator==(const BoundArch &Other) const {
    return Arch == Other.Arch && ArchName == Other.ArchName;
  }

  bool operator<(const BoundArch &Other) const {
    return std::tie(Arch, ArchName) < std::tie(Other.Arch, Other.ArchName);
  }
};

} // namespace clang

#endif // LLVM_CLANG_BASIC_OFFLOADARCH_H
