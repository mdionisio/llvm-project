//==- ARMScheduleM33.td - Cortex-M33 Scheduling Definitions -*- tablegen -*-==//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines the SchedRead/Write data for the ARM Cortex-M33 processor.
//
//===----------------------------------------------------------------------===//

def CortexM33Model : SchedMachineModel {
  let IssueWidth        = 1; // Only 16-bit NOPs were seen to dual-issue
  let MicroOpBufferSize = 0; // In-order
  let LoadLatency       = 2;
  let MispredictPenalty = 2; // Best case branch taken cost
  let PostRAScheduler   = 1;

  let CompleteModel = 0;
  let UnsupportedFeatures = [IsARM, HasNEON, HasDotProd, HasZCZ, HasMVEInt,
          IsNotMClass, HasDPVFP, HasFullFP16, HasV8_3a, HasDFB, IsWindows];
}

let SchedModel = CortexM33Model in {

// The Cortex-M33 is in-order and single-issue. Integer instructions execute
// while the FPU is busy.

def M33Unit   : ProcResource<1> { let BufferSize = 0; }
def M33UnitFP : ProcResource<1> { let BufferSize = 0; }

// The results with a latency of 2 retire out of order: the next instruction
// issues in the next cycle if it does not use them.
class M33L1<SchedWrite write> : WriteRes<write, [M33Unit]> { let Latency = 1; }
class M33L2<SchedWrite write> : WriteRes<write, [M33Unit]> {
  let Latency = 2;
  let RetireOOO = 1;
}
def M33L1_wr : SchedWriteRes<[M33Unit]> { let Latency = 1; }
def M33L2_wr : SchedWriteRes<[M33Unit]> { let Latency = 2; let RetireOOO = 1; }
class M33L1I<dag instr> : InstRW<[M33L1_wr], instr>;

// Most integer instructions have a latency of 1.

def : M33L1<WriteALU>;
def : M33L1<WriteALUsi>;
def : M33L1<WriteALUsr>;
def : M33L1<WriteALUSsr>;
def : M33L1<WriteBr>;
def : M33L1<WriteBrL>;
def : M33L1<WriteBrTbl>;
def : M33L1<WriteCMPsi>;
def : M33L1<WriteCMPsr>;
def : M33L1<WriteCMP>;
def : M33L1<WriteNoop>;
def : M33L1I<(instregex "(t|t2)MOV")>;
def : M33L1I<(instrs COPY)>;
def : M33L1I<(instregex "t2IT", "t2MSR", "t2MRS")>;
def : M33L1I<(instregex "t2CLREX", "(t|t2)REV")>;
def : M33L1I<(instregex "t2CDP", "t2LDC", "t2MCR", "t2MRC", "t2MRRC", "t2STC")>;
def : M33L1I<(instregex "tCPS", "t2ISB", "t2DSB", "t2DMB", "t2?HINT$")>;
def : M33L1I<(instregex "t2?UDF$", "tBKPT", "t2DBG")>;
def : M33L1I<(instregex "t?2?Int_eh_sjlj_", "tADDframe", "t?ADJCALL")>;
def : M33L1I<(instregex "CMP_SWAP", "JUMPTABLE", "MEMCPY")>;
def : M33L1I<(instregex "VSETLNi32", "VGETLNi32")>;

// Multiplies, DSP and SIMD instructions have a latency of 2. The accumulator of
// a multiply-accumulate and the value of a store are read a cycle late.

def : M33L2<WriteMUL32>;
def : M33L2<WriteMUL16>;
def : M33L2<WriteMUL64Lo>;
def : M33L2<WriteMAC32>;
def : M33L2<WriteMAC16>;
def : M33L2<WriteMAC64Lo>;
def : WriteRes<WriteMUL64Hi, []> {
  let Latency = 2;
  let NumMicroOps = 0;
  let RetireOOO = 1;
}
def : WriteRes<WriteMAC64Hi, []> {
  let Latency = 2;
  let NumMicroOps = 0;
  let RetireOOO = 1;
}
def : InstRW<[M33L2_wr], (instregex "t2SEL", "t2USAD8",
    "t2(S|Q|SH|U|UQ|UH|QD)(ADD|ASX|SAX|SUB)", "t2PKH", "t2(S|U)XTA",
    "t2(S|U)SAT16")>;
def : InstRW<[WriteMAC32, ReadMUL, ReadMUL, ReadMAC],
    (instregex "t2SML[AS]DX?$", "t2USADA8")>;

def : ReadAdvance<ReadALU, 0>;
def : ReadAdvance<ReadALUsr, 0>;
def : ReadAdvance<ReadMUL, 0>;
def : ReadAdvance<ReadMAC, 1>;

// A division takes 1 cycle if the divisor is zero, 2 if the dividend is,
// otherwise 3 plus one every four bits of the quotient, up to 11. Assume a
// 15-bit quotient, in the middle of the range. Nothing else executes in the
// meantime, so as far as scheduling is concerned the result has a latency of 2.
// The second write is the latency of the whole instruction.

def : WriteRes<WriteDIV, []> { let Latency = 8; let NumMicroOps = 0; }
def M33WriteDIVResult : SchedWriteRes<[M33Unit]> {
  let Latency = 2;
  let ReleaseAtCycles = [7];
}
def : InstRW<[M33WriteDIVResult, WriteDIV], (instregex "t2(S|U)DIV$")>;

// Loads have a latency of 2 and, unlike on the Cortex-M4, do not delay the
// instructions that do not use their result. Addresses are not read early
// either.

def : M33L2<WriteLd>;
def : M33L1<WritePreLd>;
def : M33L1<WriteST>;
def M33BaseUpdate : SchedWriteRes<[]> { let Latency = 1; let NumMicroOps = 0; }
def M33LoadHi     : SchedWriteRes<[]> {
  let Latency = 2;
  let NumMicroOps = 0;
  let RetireOOO = 1;
}
def M33ReadStData : SchedReadAdvance<1>;

// Load and store multiples, and doubleword ones, take one cycle per 32-bit
// word, and nothing else executes in the meantime.

foreach W = 1-32 in {
  def M33WriteLSM#W : SchedWriteRes<[M33Unit]> {
    let Latency = W;
    let ReleaseAtCycles = [W];
  }
}
def M33WriteLdStM : WriteLdStMultiple<"M33WriteLSM">;
def M33WriteVLdStMD : WriteLdStMultiple<"M33WriteLSM", 2>;
def : InstRW<[M33WriteLdStM],
    (instregex "(t|t2)(LD|ST)M(DB|IA)", "V(LD|ST)MS(DB|IA)", "tPUSH", "tPOP")>;
def : InstRW<[M33WriteVLdStMD], (instregex "V(LD|ST)MD(DB|IA)")>;
// Pseudo instructions with a pair of D registers instead of a list.
def : InstRW<[M33WriteLSM4], (instregex "V(LD|ST)MQIA$")>;

def : InstRW<[WriteLd], (instregex "t2LDR(B|H|SB|SH)?pci", "tLDRpci",
    "(t|t2)LDRLIT", "t2LDR(B|H|SB|SH)?(i8|i12|T)$", "tLDR(B|H)?i$", "tLDRspi$",
    "t2LDREX(B|H)?$", "t2LDR(B|H|SB|SH)?s$", "tLDR(B|H)?r$", "tLDRS(B|H)$")>;
def : InstRW<[WriteLd, M33BaseUpdate],
    (instregex "t2LDR(B|H|SB|SH)?_(PRE|POST)$", "tLDR_postidx$")>;
def : InstRW<[M33WriteLSM2, M33LoadHi], (instregex "t2LDRDi8$")>;
def : InstRW<[M33WriteLSM2, M33LoadHi, M33BaseUpdate],
    (instregex "t2LDRD_(PRE|POST)$")>;
def : InstRW<[WriteST, M33ReadStData],
    (instregex "t2STR(B|H)?(i8|i12|T|s)$", "tSTR(B|H)?(i|r)$", "tSTRspi$")>;
def : InstRW<[M33BaseUpdate, WriteST, M33ReadStData],
    (instregex "t2STR(B|H)?_(PRE|POST|preidx)$")>;
def : InstRW<[M33WriteLSM2, M33ReadStData, M33ReadStData],
    (instregex "t2STRDi8$")>;
def : InstRW<[M33BaseUpdate, M33WriteLSM2, M33ReadStData, M33ReadStData],
    (instregex "t2STRD_(PRE|POST)$")>;

// FP instructions. The FPU has the same timing as the one of the Cortex-M4, but
// moving a value to a core register takes 2 cycles and loading one takes 1.

defm M33FPU : CortexM4FPU<[M33Unit], M33UnitFP>;
def : WriteRes<WriteFPMOV, [M33Unit, M33UnitFP]> { let Latency = 2; }

def : InstRW<[M33FPUL1], (instregex "V(LD|ST)R(S|H)$")>;
def : InstRW<[M33WriteLSM2], (instregex "V(LD|ST)RD$")>;

// Not available on the Cortex-M33.

def : M33L1<WriteVLD1>;
def : M33L1<WriteVLD2>;
def : M33L1<WriteVLD3>;
def : M33L1<WriteVLD4>;
def : M33L1<WriteVST1>;
def : M33L1<WriteVST2>;
def : M33L1<WriteVST3>;
def : M33L1<WriteVST4>;

}
