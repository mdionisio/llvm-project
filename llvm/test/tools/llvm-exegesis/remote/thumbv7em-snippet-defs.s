# REQUIRES: arm-registered-target

# The registers that a snippet instruction defines through an optional
# definition (the flag-setting operand of adds, in the definitions of 16-bit
# Thumb encodings, among the uses of 32-bit ones) or a register list (ldm,
# pop) are definitions: the snippet needs no LLVM-EXEGESIS-DEFREG for CPSR,
# r4-r7 to pass the machine verifier.

# RUN: llvm-exegesis --mtriple=thumbv7em-none-eabi --mcpu=cortex-m7 --mode=latency \
# RUN:   --execution-mode=remote --remote-target=%S/Inputs/thumbv7em.yaml \
# RUN:   --remote-helper=unused --benchmark-phase=assemble-measured-code \
# RUN:   --repetition-mode=duplicate --min-instructions=7 \
# RUN:   --dump-object-to-disk=%t.o --snippets-file=%s > /dev/null
# RUN: llvm-objdump -d --triple=thumbv7em --mcpu=cortex-m7 %t.o | FileCheck %s

# LLVM-EXEGESIS-DEFREG R1 0
# LLVM-EXEGESIS-DEFREG R2 0
adds r1, r1, r2
adcs.w r1, r1, r2
adds.w r1, r1, r2
adcs r1, r2
pop {r4, r5}
ldm r0!, {r6, r7}
add.w r1, r4, r7

# CHECK:      adds r1, r1, r2
# CHECK-NEXT: adcs.w r1, r1, r2
# CHECK-NEXT: adds.w r1, r1, r2
# CHECK-NEXT: adcs r1, r2
# CHECK-NEXT: pop {r4, r5}
# CHECK-NEXT: ldm r0!, {r6, r7}
# CHECK-NEXT: add.w r1, r4, r7
