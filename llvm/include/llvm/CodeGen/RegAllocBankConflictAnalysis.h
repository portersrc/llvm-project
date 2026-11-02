//===- RegAllocBankConflictAnalysis.h - Register-file bank conflicts -----===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_CODEGEN_REGALLOCBANKCONFLICTANALYSIS_H
#define LLVM_CODEGEN_REGALLOCBANKCONFLICTANALYSIS_H

#include "llvm/CodeGen/MachinePassManager.h"
#include <cstdint>

namespace llvm {

class raw_ostream;

struct RegAllocBankConflictInfo {
  /// Number of same-bank pairs in instructions' simultaneous read/write sets.
  uint64_t ConflictCount = 0;
};

/// Count register-file bank conflicts left by register allocation.
///
/// Only physical registers in classes for which TargetRegisterInfo reports
/// multiple banks participate. Reads tied to definitions are ignored, as are
/// copies, because a copy can move a value between banks. Each pair of distinct
/// registers in the same bank is counted once per instruction and access type.
class RegAllocBankConflictAnalysis
    : public AnalysisInfoMixin<RegAllocBankConflictAnalysis> {
  friend AnalysisInfoMixin<RegAllocBankConflictAnalysis>;
  static AnalysisKey Key;

public:
  using Result = RegAllocBankConflictInfo;

  LLVM_ABI Result run(MachineFunction &MF,
                      MachineFunctionAnalysisManager &MFAM);
};

class RegAllocBankConflictPrinterPass
    : public RequiredPassInfoMixin<RegAllocBankConflictPrinterPass> {
  raw_ostream &OS;

public:
  explicit RegAllocBankConflictPrinterPass(raw_ostream &OS) : OS(OS) {}
  LLVM_ABI PreservedAnalyses run(MachineFunction &MF,
                                 MachineFunctionAnalysisManager &MFAM);
};

} // namespace llvm

#endif // LLVM_CODEGEN_REGALLOCBANKCONFLICTANALYSIS_H
