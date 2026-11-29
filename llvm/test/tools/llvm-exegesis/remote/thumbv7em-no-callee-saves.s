# REQUIRES: arm-registered-target

# In the remote execution mode the caller is the debugger: the benchmark
# function saves no callee-saved register. On M-profile a prologue saving
# d8-d15 would run before the counter code enables the FPU (CPACR) and fault.
# The snippet uses r4 and s20 (callee-saved), r11 is the loop counter.

# RUN: llvm-exegesis --mtriple=thumbv7em-none-eabi --mcpu=cortex-m7 --mode=latency \
# RUN:   --execution-mode=remote --remote-target=%S/Inputs/thumbv7em.yaml \
# RUN:   --remote-helper=unused --benchmark-phase=assemble-measured-code \
# RUN:   --repetition-mode=loop --min-instructions=4 \
# RUN:   --dump-object-to-disk=%t.o --snippets-file=%s > /dev/null
# RUN: llvm-objdump -d --triple=thumbv7em --mcpu=cortex-m7 %t.o | FileCheck %s

# LLVM-EXEGESIS-DEFREG R4 1
# LLVM-EXEGESIS-DEFREG S20 3f800000
# LLVM-EXEGESIS-DEFREG S21 3f800000
add.w r4, r4, r4
vadd.f32 s20, s20, s21

# The first instruction is the FPU enable, the last one the return.
# CHECK-LABEL: <foo>:
# CHECK-NEXT:  movw r3, #0xed88
# CHECK-NOT:   push
# CHECK-NOT:   vpush
# CHECK-NOT:   pop
# CHECK:       bx lr
