//==- ARMScheduleM4.td - Cortex-M4 Scheduling Definitions -*- tablegen -*-====//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines the SchedRead/Write data for the ARM Cortex-M4 processor.
//
//===----------------------------------------------------------------------===//

def CortexM4Model : SchedMachineModel {
  let IssueWidth        = 1; // Only IT can be dual-issued, so assume single-issue
  let MicroOpBufferSize = 0; // In-order
  let LoadLatency       = 2; // Latency when not pipelined, not pc-relative
  let MispredictPenalty = 2; // Best case branch taken cost
  let PostRAScheduler   = 1;

  let CompleteModel = 0;
  let UnsupportedFeatures = [IsARM, HasNEON, HasDotProd, HasZCZ, HasMVEInt,
          IsNotMClass, HasDPVFP, HasFPARMv8, HasFullFP16, Has8MSecExt, HasV8,
          HasV8_3a, HasTrustZone, HasDFB, IsWindows];
}


// The single-precision FPU of the Cortex-M4, also used for the Cortex-M33,
// which has the same timing. Exec are the resources that any instruction needs
// for a cycle, FPU is the one that only FP instructions need.

multiclass CortexM4FPU<list<ProcResourceKind> Exec, ProcResourceKind FPU> {
  defvar Res = !listconcat(Exec, [FPU]);
  defvar ExecCycles = !listsplat(1, !size(Exec));

  // An integer instruction issued after them completes before them.
  let Latency = 2, RetireOOO = 1 in {
    def : WriteRes<WriteFPCVT, Res>;
    def : WriteRes<WriteFPALU32, Res>;
    def : WriteRes<WriteFPALU64, Res>;
    def : WriteRes<WriteFPMUL32, Res>;
    def : WriteRes<WriteFPMUL64, Res>;
  }

  // Multiply-accumulates, divisions and square roots are not pipelined, and the
  // integer instructions issued after them complete before.
  let RetireOOO = 1 in {
    let Latency = 4, ReleaseAtCycles = !listconcat(ExecCycles, [3]) in {
      def : WriteRes<WriteFPMAC32, Res>;
      def : WriteRes<WriteFPMAC64, Res>;
    }
    let Latency = 15, ReleaseAtCycles = !listconcat(ExecCycles, [14]) in {
      def : WriteRes<WriteFPDIV32, Res>;
      def : WriteRes<WriteFPDIV64, Res>;
      def : WriteRes<WriteFPSQRT32, Res>;
      def : WriteRes<WriteFPSQRT64, Res>;
    }
  }

  // The accumulator is read a cycle later than the multiplied operands.
  def : ReadAdvance<ReadFPMUL, 0>;
  def : ReadAdvance<ReadFPMAC, 1>;

  // Instructions without default schedules.
  def L1 : SchedWriteRes<Res> { let Latency = 1; }
  def L2 : SchedWriteRes<Res> { let Latency = 2; }
  def : InstRW<[!cast<SchedWrite>(NAME # "L1")],
      (instregex "VMOVS", "FCONSTS", "VCMP", "VNEG", "VABS", "VMRS", "VMSR",
                 "FMSTAT")>;
  def : InstRW<[!cast<SchedWrite>(NAME # "L2")],
      (instregex "VMOVD", "VFP_V(MAX|MIN)NMS$", "VRINT(A|M|N|P|R|X|Z)S$",
                 "VCVT(A|M|N|P)(S|U)S$", "VSEL(EQ|GE|GT|VS)S$")>;
}

let SchedModel = CortexM4Model in {

// The Cortex-M4 is in-order and single-issue, so every instruction needs M4Unit
// for at least one cycle, with a BufferSize = 0.

def M4Unit : ProcResource<1> { let BufferSize = 0; }

// A load has an address phase and a data phase. The data phase overlaps with
// the address phase of a following load or store, but it delays any other
// instruction by one cycle, whether or not it uses the loaded value: loads and
// stores in a row take one cycle each, plus one if the last one is a load.
//
// To express this, instructions need both halves of M4UnitEx for a cycle when
// they execute, loads occupy either half for two cycles, and stores do not need
// any. These units have a buffer, so that the scheduler only counts their use.
// If it took the data phase of a load as a hazard it would fill it with
// whatever instruction is available, which gains nothing, and increase register
// pressure.

def M4UnitExA : ProcResource<1> { let BufferSize = 1; }
def M4UnitExB : ProcResource<1> { let BufferSize = 1; }
def M4UnitEx  : ProcResGroup<[M4UnitExA, M4UnitExB]> { let BufferSize = 1; }

// The FPU. Integer instructions and loads execute while it is busy.

def M4UnitFP : ProcResource<1> { let BufferSize = 0; }

defvar M4Exec = [M4Unit, M4UnitExA, M4UnitExB];
defvar M4ExecFP = !listconcat(M4Exec, [M4UnitFP]);


// Some definitions of latencies we apply to different instructions

class M4UnitL1<SchedWrite write> : WriteRes<write, M4Exec> { let Latency = 1; }
def M4UnitL1_wr : SchedWriteRes<M4Exec> { let Latency = 1; }
class M4UnitL1I<dag instr> : InstRW<[M4UnitL1_wr], instr>;


// A division takes 2 cycles if the dividend or the divisor is zero, otherwise 4
// plus one every four bits of the quotient, up to 12. Assume a 15-bit quotient,
// in the middle of the range. Nothing else executes in the meantime, so as far
// as scheduling is concerned the result is available to the next instruction.
// The second write is the latency of the whole instruction.

def : WriteRes<WriteDIV, []> { let Latency = 8; let NumMicroOps = 0; }
def M4WriteDIVResult : SchedWriteRes<[M4Unit]> {
  let Latency = 1;
  let ReleaseAtCycles = [8];
}
def : InstRW<[M4WriteDIVResult, WriteDIV], (instregex "t2(S|U)DIV$")>;


// Resources and latencies of loads and stores.

def : WriteRes<WriteLd, [M4Unit, M4UnitEx]> {
  let Latency = 2;
  let ReleaseAtCycles = [1, 2];
}
def M4WriteVLDR : SchedWriteRes<[M4Unit, M4UnitEx, M4UnitFP]> {
  let Latency = 2;
  let ReleaseAtCycles = [1, 2, 1];
}
def M4WriteVSTR : SchedWriteRes<[M4Unit, M4UnitFP]>;
def : WriteRes<WritePreLd, [M4Unit]>;
def : WriteRes<WriteST, [M4Unit]>;

// The base register written back by a pre or post-indexed load or store.

def M4BaseUpdate : SchedWriteRes<[]> { let Latency = 1; let NumMicroOps = 0; }

// Addresses are generated a cycle early: using a register written by the
// previous instruction as a base or as an index stalls the load or store. This
// does not apply to loaded values, which have a latency of 2 already.

def M4ReadAddr : SchedReadAdvance<-1, [
    WriteALU, WriteALUsi, WriteALUsr, WriteALUSsr, WriteMUL16, WriteMUL32,
    WriteMUL64Lo, WriteMUL64Hi, WriteMAC16, WriteMAC32, WriteMAC64Lo,
    WriteMAC64Hi, WriteFPMOV, M4WriteDIVResult, M4UnitL1_wr, M4BaseUpdate]>;


// Load and store multiples take one cycle per 32-bit word plus one, and nothing
// else executes in the meantime. Unlike the single loads and stores, they do
// not overlap with the data phase of a previous load: they need M4UnitEx too.

foreach W = 1-32 in {
  def M4WriteLSM#W : SchedWriteRes<[M4Unit, M4UnitExA, M4UnitExB]> {
    let Latency = !add(W, 1);
    let ReleaseAtCycles = [!add(W, 1), 1, 1];
  }
}
def M4WriteLdStM : WriteLdStMultiple<"M4WriteLSM">;
def M4WriteVLdStMD : WriteLdStMultiple<"M4WriteLSM", 2>;

def : InstRW<[M4WriteLdStM, M4ReadAddr],
    (instregex "(t|t2)(LD|ST)M(DB|IA)", "V(LD|ST)MS(DB|IA)")>;
def : InstRW<[M4WriteLdStM], (instregex "tPUSH", "tPOP")>;
def : InstRW<[M4WriteVLdStMD, M4ReadAddr], (instregex "V(LD|ST)MD(DB|IA)")>;
// Pseudo instructions with a pair of D registers instead of a list.
def : InstRW<[M4WriteLSM4], (instregex "V(LD|ST)MQIA$")>;


// Single loads and stores. The stored value is read late: a loaded value can be
// stored by the next instruction.

def : InstRW<[WriteLd],
    (instregex "t2LDR(B|H|SB|SH)?pci", "tLDRpci", "(t|t2)LDRLIT")>;
def : InstRW<[WriteLd, M4ReadAddr],
    (instregex "t2LDR(B|H|SB|SH)?(i8|i12|T)$", "tLDR(B|H)?i$", "tLDRspi$",
               "t2LDREX(B|H)?$")>;
def : InstRW<[WriteLd, M4ReadAddr, M4ReadAddr],
    (instregex "t2LDR(B|H|SB|SH)?s$", "tLDR(B|H)?r$", "tLDRS(B|H)$")>;
def : InstRW<[WriteLd, M4BaseUpdate, M4ReadAddr],
    (instregex "t2LDR(B|H|SB|SH)?_(PRE|POST)$", "tLDR_postidx$")>;
def : InstRW<[M4WriteVLDR, M4ReadAddr], (instregex "VLDR(S|H)$")>;

def M4ReadStData : SchedReadAdvance<1, [WriteLd, M4WriteVLDR]>;

def : InstRW<[WriteST, M4ReadStData, M4ReadAddr],
    (instregex "t2STR(B|H)?(i8|i12|T)$", "tSTR(B|H)?i$", "tSTRspi$")>;
def : InstRW<[M4WriteVSTR, M4ReadStData, M4ReadAddr], (instregex "VSTR(S|H)$")>;
def : InstRW<[M4BaseUpdate, WriteST, M4ReadStData, M4ReadAddr],
    (instregex "t2STR(B|H)?_(PRE|POST|preidx)$")>;

// Stores with a register offset occupy the pipeline for two cycles.

def M4WriteSTr : SchedWriteRes<[M4Unit]> { let ReleaseAtCycles = [2]; }

def : InstRW<[M4WriteSTr, M4ReadStData, M4ReadAddr, M4ReadAddr],
    (instregex "t2STR(B|H)?s$", "tSTR(B|H)?r$")>;

// Doubleword loads and stores take as long as the multiple ones.

def M4LoadHi : SchedWriteRes<[]> { let Latency = 3; let NumMicroOps = 0; }

def : InstRW<[M4WriteLSM2, M4LoadHi, M4ReadAddr], (instregex "t2LDRDi8$")>;
def : InstRW<[M4WriteLSM2, M4LoadHi, M4BaseUpdate, M4ReadAddr],
    (instregex "t2LDRD_(PRE|POST)$")>;
def : InstRW<[M4WriteLSM2, M4ReadStData, M4ReadStData, M4ReadAddr],
    (instregex "t2STRDi8$")>;
def : InstRW<[M4BaseUpdate, M4WriteLSM2, M4ReadStData, M4ReadStData,
              M4ReadAddr],
    (instregex "t2STRD_(PRE|POST)$")>;
def : InstRW<[M4WriteLSM2, M4ReadAddr], (instregex "VLDRD$")>;
def : InstRW<[M4WriteLSM2, M4ReadStData, M4ReadAddr], (instregex "VSTRD$")>;


// Everything else has a Latency of 1, including all the multiplies and the
// multiply-accumulates, with 64-bit results too

def : M4UnitL1<WriteALU>;
def : M4UnitL1<WriteALUsi>;
def : M4UnitL1<WriteALUsr>;
def : M4UnitL1<WriteALUSsr>;
def : M4UnitL1<WriteBr>;
def : M4UnitL1<WriteBrL>;
def : M4UnitL1<WriteBrTbl>;
def : M4UnitL1<WriteCMPsi>;
def : M4UnitL1<WriteCMPsr>;
def : M4UnitL1<WriteCMP>;
def : M4UnitL1<WriteMUL32>;
def : M4UnitL1<WriteMUL64Lo>;
def : M4UnitL1<WriteMUL16>;
def : M4UnitL1<WriteMAC32>;
def : M4UnitL1<WriteMAC64Lo>;
def : M4UnitL1<WriteMAC16>;
def : WriteRes<WriteMUL64Hi, []> { let NumMicroOps = 0; }
def : WriteRes<WriteMAC64Hi, []> { let NumMicroOps = 0; }
def : M4UnitL1<WriteNoop>;
def : M4UnitL1I<(instregex "(t|t2)MOV")>;
def : M4UnitL1I<(instrs COPY)>;
def : M4UnitL1I<(instregex "t2IT", "t2MSR", "t2MRS")>;
def : M4UnitL1I<(instregex "t2CLREX")>;
def : M4UnitL1I<(instregex "t2SEL", "t2USAD8", "t2SML[AS]DX?$",
    "t2(S|Q|SH|U|UQ|UH|QD)(ADD|ASX|SAX|SUB)", "t2USADA8", "(t|t2)REV")>;

// These instructions are not of much interest to scheduling as they will not
// be generated or it is not very useful to schedule them. They are here to make
// the model more complete.
def : M4UnitL1I<(instregex "t2CDP", "t2LDC", "t2MCR", "t2MRC", "t2MRRC", "t2STC")>;
def : M4UnitL1I<(instregex "tCPS", "t2ISB", "t2DSB", "t2DMB", "t2?HINT$")>;
def : M4UnitL1I<(instregex "t2?UDF$", "tBKPT", "t2DBG")>;
def : M4UnitL1I<(instregex "t?2?Int_eh_sjlj_", "tADDframe", "t?ADJCALL")>;
def : M4UnitL1I<(instregex "CMP_SWAP", "JUMPTABLE", "MEMCPY")>;
def : M4UnitL1I<(instregex "VSETLNi32", "VGETLNi32")>;

def : ReadAdvance<ReadALU, 0>;
def : ReadAdvance<ReadALUsr, 0>;
def : ReadAdvance<ReadMUL, 0>;
def : ReadAdvance<ReadMAC, 0>;

// FP instructions.

defm M4FPU : CortexM4FPU<M4Exec, M4UnitFP>;
def : WriteRes<WriteFPMOV, M4ExecFP>;

// Not available on the Cortex-M4.

def : M4UnitL1<WriteVLD1>;
def : M4UnitL1<WriteVLD2>;
def : M4UnitL1<WriteVLD3>;
def : M4UnitL1<WriteVLD4>;
def : M4UnitL1<WriteVST1>;
def : M4UnitL1<WriteVST2>;
def : M4UnitL1<WriteVST3>;
def : M4UnitL1<WriteVST4>;

}
