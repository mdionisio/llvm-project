# REQUIRES: arm-registered-target, aarch64-registered-target

# In the remote execution mode the argument register of the remote ABI (r0,
# x0) holds the scratch memory address on entry: a snippet may use it without
# LLVM-EXEGESIS-LIVEIN, the machine verifier accepts it.

# RUN: split-file %s %t
# RUN: llvm-exegesis --mtriple=thumbv7em-none-eabi --mcpu=cortex-m7 --mode=latency \
# RUN:   --execution-mode=remote --remote-target=%S/Inputs/thumbv7em.yaml \
# RUN:   --remote-helper=unused --benchmark-phase=assemble-measured-code \
# RUN:   --repetition-mode=duplicate --min-instructions=1 \
# RUN:   --dump-object-to-disk=%t.thumb.o --snippets-file=%t/thumb.s > /dev/null
# RUN: llvm-objdump -d --triple=thumbv7em --mcpu=cortex-m7 %t.thumb.o \
# RUN:   | FileCheck %s --check-prefix=THUMB
# RUN: llvm-exegesis --mtriple=aarch64-none-elf --mcpu=cortex-a53 --mode=latency \
# RUN:   --execution-mode=remote --remote-target=%S/Inputs/aarch64.yaml \
# RUN:   --remote-helper=unused --benchmark-phase=assemble-measured-code \
# RUN:   --repetition-mode=duplicate --min-instructions=1 \
# RUN:   --dump-object-to-disk=%t.a64.o --snippets-file=%t/a64.s > /dev/null
# RUN: llvm-objdump -d --triple=aarch64 %t.a64.o | FileCheck %s --check-prefix=A64

# THUMB: ldr.w r1, [r0, r1]
# A64:   ldr x1, [x0, x1]

#--- thumb.s
# LLVM-EXEGESIS-DEFREG R1 0
ldr.w r1, [r0, r1]
#--- a64.s
# LLVM-EXEGESIS-DEFREG X1 0
ldr x1, [x0, x1]
