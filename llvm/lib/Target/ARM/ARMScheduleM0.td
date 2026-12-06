//==- ARMScheduleM0.td - Cortex-M0+ Scheduling Definitions -*- tablegen -*-==//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines the SchedRead/Write data for the ARM Cortex-M0+ processor,
// measured on a STM32C031C6 (Cortex-M0+ r0p1, single-cycle multiplier) with
// the code and the data in SRAM.
//
//===----------------------------------------------------------------------===//

def CortexM0PlusModel : SchedMachineModel {
  let IssueWidth        = 1; // One instruction at a time
  let MicroOpBufferSize = 0; // In-order
  let LoadLatency       = 2;
  let MispredictPenalty = 1; // A taken branch costs one more cycle
  let PostRAScheduler   = 0; // Not measured on code yet

  let CompleteModel = 0;
  let UnsupportedFeatures = [IsARM, IsThumb2, HasNEON, HasVFP2, HasDotProd,
          HasZCZ, HasMVEInt, IsNotMClass, HasDPVFP, HasFullFP16, HasV8_3a,
          HasDFB, IsWindows];
}

let SchedModel = CortexM0PlusModel in {

// The Cortex-M0+ executes one instruction at a time. Data processing
// instructions, including the multiply, take a cycle; loads and stores take
// two and nothing overlaps with them; load and store multiples, push and pop
// take a cycle more than the number of registers.

def M0Unit : ProcResource<1> { let BufferSize = 0; }

class M0L1<SchedWrite write> : WriteRes<write, [M0Unit]> { let Latency = 1; }
def M0L1_wr : SchedWriteRes<[M0Unit]> { let Latency = 1; }

def : M0L1<WriteALU>;
def : M0L1<WriteALUsi>;
def : M0L1<WriteALUsr>;
def : M0L1<WriteALUSsr>;
def : M0L1<WriteCMP>;
def : M0L1<WriteCMPsi>;
def : M0L1<WriteCMPsr>;
def : M0L1<WriteNoop>;
def : M0L1<WriteMUL32>;
def : M0L1<WriteMUL16>;
def : M0L1<WriteMAC32>;
def : M0L1<WriteMAC16>;
def : M0L1<WriteMUL64Lo>;
def : M0L1<WriteMAC64Lo>;
def : WriteRes<WriteMUL64Hi, []> { let Latency = 1; let NumMicroOps = 0; }
def : WriteRes<WriteMAC64Hi, []> { let Latency = 1; let NumMicroOps = 0; }
def : WriteRes<WriteDIV, [M0Unit]> { let Latency = 1; }
def : M0L1<WritePreLd>;

def : ReadAdvance<ReadALU, 0>;
def : ReadAdvance<ReadALUsr, 0>;
def : ReadAdvance<ReadMUL, 0>;
def : ReadAdvance<ReadMAC, 0>;

// Not available on the Cortex-M0+.

foreach W = [WriteFPCVT, WriteFPMOV, WriteFPALU32, WriteFPALU64, WriteFPMUL32,
             WriteFPMUL64, WriteFPMAC32, WriteFPMAC64, WriteFPDIV32,
             WriteFPDIV64, WriteFPSQRT32, WriteFPSQRT64, WriteVLD1, WriteVLD2,
             WriteVLD3, WriteVLD4, WriteVST1, WriteVST2, WriteVST3,
             WriteVST4] in
  def : M0L1<W>;
def : ReadAdvance<ReadFPMUL, 0>;
def : ReadAdvance<ReadFPMAC, 0>;

// Hints (NOP, WFI, ...), breakpoints, UDF and CPS have no other schedule
// information.
def : InstRW<[M0L1_wr], (instregex "tHINT$", "tBKPT$", "tUDF$", "tCPS$")>;

// A taken branch costs 2 cycles, a branch with link 3.
def : WriteRes<WriteBr, [M0Unit]> { let ReleaseAtCycles = [2]; }
def : WriteRes<WriteBrL, [M0Unit]> { let ReleaseAtCycles = [3]; }
def : WriteRes<WriteBrTbl, [M0Unit]> { let ReleaseAtCycles = [2]; }

// Loads have a latency of 2 and stores take 2 cycles.

def : WriteRes<WriteLd, [M0Unit]> {
  let Latency = 2;
  let ReleaseAtCycles = [2];
}
def : WriteRes<WriteST, [M0Unit]> { let ReleaseAtCycles = [2]; }

def : InstRW<[WriteLd], (instregex "tLDR(B|H|SB|SH)?(i|r)$", "tLDRspi$",
    "tLDRpci$", "tLDR_postidx$")>;
def : InstRW<[WriteST], (instregex "tSTR(B|H)?(i|r)$", "tSTRspi$")>;

// Load and store multiples, push and pop of N registers take N + 1 cycles.

foreach N = 1-32 in {
  def M0WriteLSM#N : SchedWriteRes<[M0Unit]> {
    let Latency = !add(N, 1);
    let ReleaseAtCycles = [!add(N, 1)];
  }
}
def M0WriteLdStM : WriteLdStMultiple<"M0WriteLSM">;
def : InstRW<[M0WriteLdStM], (instregex "tLDMIA", "tSTMIA_UPD", "tPUSH",
    "tPOP")>;

// Barriers and the moves from and to the special registers take 3 cycles.

def M0WriteSys : SchedWriteRes<[M0Unit]> {
  let Latency = 3;
  let ReleaseAtCycles = [3];
}
def : InstRW<[M0WriteSys], (instregex "t2DMB", "t2DSB", "t2ISB", "t2MRS",
    "t2MSR")>;

}
