//===- RegAllocBankConflictAnalysis.cpp - Register-file bank conflicts ---===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Statically count register-file bank conflicts after register allocation.
// Simultaneous reads form one conflict set and simultaneous writes another.
// A conflict is a pair of distinct banked physical registers in the same bank.
//
//===----------------------------------------------------------------------===//

#include "llvm/CodeGen/RegAllocBankConflictAnalysis.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/SmallSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/Statistic.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/CodeGen/MachineFunction.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/MachineInstr.h"
#include "llvm/CodeGen/Passes.h"
#include "llvm/CodeGen/TargetInstrInfo.h"
#include "llvm/CodeGen/TargetRegisterInfo.h"
#include "llvm/CodeGen/TargetSubtargetInfo.h"
#include "llvm/InitializePasses.h"
#include "llvm/Support/Debug.h"
#include "llvm/Support/raw_ostream.h"
#include <string>

using namespace llvm;

#define DEBUG_TYPE "regalloc-bank-conflict-analysis"

STATISTIC(NumBankConflicts,
          "Number of register-file bank conflicts after register allocation");

namespace {

int getPhysicalRegisterBank(Register Reg, const TargetRegisterInfo &TRI) {
  if (!Reg.isPhysical())
    return -1;
  const TargetRegisterClass *RC = TRI.getMinimalPhysRegClass(Reg);
  if (!RC || !TRI.isBankedVectorRegClass(RC))
    return -1;
  return static_cast<int>(TRI.getRegFileBank(Reg.asMCReg()));
}

void collectBankedOperands(const MachineInstr &MI,
                           const TargetRegisterInfo &TRI,
                           SmallVectorImpl<Register> &Reads,
                           SmallVectorImpl<Register> &Writes) {
  Reads.clear();
  Writes.clear();
  SmallSet<Register, 8> SeenReads;
  SmallSet<Register, 8> SeenWrites;

  for (const MachineOperand &MO : MI.operands()) {
    if (!MO.isReg() || MO.isUndef() || !MO.getReg())
      continue;
    Register Reg = MO.getReg();
    if (getPhysicalRegisterBank(Reg, TRI) < 0)
      continue;

    if (MO.isDef() && SeenWrites.insert(Reg).second)
      Writes.push_back(Reg);
    if (!MO.isUse())
      continue;

    // A tied accumulator is read and written by one operand of the operation;
    // its read does not issue alongside the ordinary source reads.
    unsigned TiedDef = 0;
    if (MI.isRegTiedToDefOperand(MO.getOperandNo(), &TiedDef))
      continue;
    if (SeenReads.insert(Reg).second)
      Reads.push_back(Reg);
  }
}

uint64_t countConflicts(ArrayRef<Register> Regs, StringRef AccessKind,
                        const MachineInstr &MI,
                        const TargetRegisterInfo &TRI) {
  uint64_t Count = 0;
  for (unsigned I = 0, E = Regs.size(); I != E; ++I) {
    unsigned BankI = getPhysicalRegisterBank(Regs[I], TRI);
    for (unsigned J = I + 1; J != E; ++J) {
      unsigned BankJ = getPhysicalRegisterBank(Regs[J], TRI);
      if (BankI != BankJ)
        continue;
      ++Count;
      LLVM_DEBUG(dbgs() << "  bank " << BankI << " " << AccessKind
                        << " conflict: " << printReg(Regs[I], &TRI) << " / "
                        << printReg(Regs[J], &TRI) << " in " << MI);
    }
  }
  return Count;
}

RegAllocBankConflictInfo computeBankConflictInfo(MachineFunction &MF) {
  const TargetRegisterInfo &TRI = *MF.getSubtarget().getRegisterInfo();
  const TargetInstrInfo &TII = *MF.getSubtarget().getInstrInfo();
  RegAllocBankConflictInfo Info;

  LLVM_DEBUG(dbgs() << "Register-file bank conflicts in " << MF.getName()
                    << ":\n");
  for (const MachineBasicBlock &MBB : MF) {
    for (const MachineInstr &MI : MBB) {
      if (MI.isDebugInstr() || MI.isImplicitDef() || MI.isKill())
        continue;
      // A copy is 1R+1W and may legally move a value to another bank.
      if (MI.isCopy() || TII.isCopyInstr(MI))
        continue;

      SmallVector<Register, 8> Reads, Writes;
      collectBankedOperands(MI, TRI, Reads, Writes);
      Info.ConflictCount += countConflicts(Reads, "read", MI, TRI);
      Info.ConflictCount += countConflicts(Writes, "write", MI, TRI);
    }
  }

  NumBankConflicts += Info.ConflictCount;
  LLVM_DEBUG(dbgs() << "  total: " << Info.ConflictCount << '\n');
  return Info;
}

class RegAllocBankConflictAnalysisLegacy : public MachineFunctionPass {
  RegAllocBankConflictInfo Info;
  std::string FunctionName;

public:
  static char ID;
  RegAllocBankConflictAnalysisLegacy() : MachineFunctionPass(ID) {}

  bool runOnMachineFunction(MachineFunction &MF) override {
    FunctionName = MF.getName().str();
    Info = computeBankConflictInfo(MF);
    return false;
  }

  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.setPreservesAll();
    MachineFunctionPass::getAnalysisUsage(AU);
  }

  void print(raw_ostream &OS, const Module * = nullptr) const override {
    OS << "Register-file bank conflict count for " << FunctionName << ": "
       << Info.ConflictCount << '\n';
  }

  StringRef getPassName() const override {
    return "Register-file bank conflict analysis";
  }
};

} // end anonymous namespace

char RegAllocBankConflictAnalysisLegacy::ID = 0;
char &llvm::RegAllocBankConflictAnalysisID =
    RegAllocBankConflictAnalysisLegacy::ID;

INITIALIZE_PASS(RegAllocBankConflictAnalysisLegacy, DEBUG_TYPE,
                "Register-file bank conflict analysis", false, true)

FunctionPass *llvm::createRegAllocBankConflictAnalysisPass() {
  return new RegAllocBankConflictAnalysisLegacy();
}

AnalysisKey RegAllocBankConflictAnalysis::Key;

RegAllocBankConflictInfo
RegAllocBankConflictAnalysis::run(MachineFunction &MF,
                                  MachineFunctionAnalysisManager &MFAM) {
  return computeBankConflictInfo(MF);
}

PreservedAnalyses
RegAllocBankConflictPrinterPass::run(MachineFunction &MF,
                                     MachineFunctionAnalysisManager &MFAM) {
  const auto &Info = MFAM.getResult<RegAllocBankConflictAnalysis>(MF);
  OS << "Register-file bank conflict count for " << MF.getName() << ": "
     << Info.ConflictCount << '\n';
  return PreservedAnalyses::all();
}
