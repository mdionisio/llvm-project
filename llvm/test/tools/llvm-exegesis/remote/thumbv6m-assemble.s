# REQUIRES: arm-registered-target

# Check the generated code on ARMv6-M (Thumb-1 only): constants built with
# movs/lsls/adds/mvns in low registers, SysTick read with 16-bit loads and
# stores behind dsb/isb, no FPU enable. The register setup preserves the
# flags whatever the order of the registers; high registers and the flags
# are set through r2, saved on the stack.

# RUN: llvm-exegesis --mtriple=thumbv6m-none-eabi --mcpu=cortex-m0plus --mode=latency \
# RUN:   --execution-mode=remote --remote-target=%S/Inputs/thumbv6m-systick.yaml \
# RUN:   --remote-helper=unused --benchmark-phase=assemble-measured-code \
# RUN:   --repetition-mode=duplicate --min-instructions=2 \
# RUN:   --dump-object-to-disk=%t.o --snippets-file=%s > /dev/null
# RUN: llvm-objdump -d --triple=thumbv6m --mcpu=cortex-m0plus %t.o | FileCheck %s

# The loop repetition mode: r11 is decremented through r2, then beq to the
# exit block and b back, which reaches 2 KiB.
# RUN: llvm-exegesis --mtriple=thumbv6m-none-eabi --mcpu=cortex-m0plus --mode=latency \
# RUN:   --execution-mode=remote --remote-target=%S/Inputs/thumbv6m-systick.yaml \
# RUN:   --remote-helper=unused --benchmark-phase=assemble-measured-code \
# RUN:   --repetition-mode=loop --min-instructions=4 \
# RUN:   --dump-object-to-disk=%t.loop.o --snippets-file=%s > /dev/null
# RUN: llvm-objdump -d --triple=thumbv6m --mcpu=cortex-m0plus %t.loop.o \
# RUN:   | FileCheck %s --check-prefix=LOOP

# ARMv6-M has no DWT CYCCNT: the description must give a counter.
# RUN: not llvm-exegesis --mtriple=thumbv6m-none-eabi --mcpu=cortex-m0plus --mode=latency \
# RUN:   --execution-mode=remote --remote-target=%S/Inputs/thumbv7em.yaml \
# RUN:   --remote-helper=unused --benchmark-phase=assemble-measured-code \
# RUN:   --snippets-file=%s 2>&1 | FileCheck %s --check-prefix=NO-COUNTER
# NO-COUNTER: the target has no default cycle counter for the remote execution mode on this CPU: describe one with 'counter:'

# The snippet generator sets the flag-setting operand of 16-bit encodings,
# which always set the flags out of an IT block.
# RUN: llvm-exegesis --mtriple=thumbv6m-none-eabi --mcpu=cortex-m0plus --mode=latency \
# RUN:   --execution-mode=remote --remote-target=%S/Inputs/thumbv6m-systick.yaml \
# RUN:   --remote-helper=unused --benchmark-phase=assemble-measured-code \
# RUN:   --opcode-name=tADDrr | FileCheck %s --check-prefix=GEN
# GEN: - 'tADDrr {{R[0-7]}} CPSR {{R[0-7]}} {{R[0-7]}} i_0xe %noreg'

# LLVM-EXEGESIS-DEFREG CPSR 20000000
# LLVM-EXEGESIS-DEFREG R8 12345678
# LLVM-EXEGESIS-DEFREG R1 ffffff00
adcs r1, r1
add r1, r8

# SysTick setup: SYST_RVR = 0xffffff, SYST_CSR = 5.
# CHECK:      movs r3, #0xe0
# CHECK-NEXT: lsls r3, r3, #0x10
# CHECK-NEXT: adds r3, #0xe0
# CHECK-NEXT: lsls r3, r3, #0x8
# CHECK-NEXT: adds r3, #0x14
# CHECK-NEXT: movs r2, #0xff
# CHECK-NEXT: lsls r2, r2, #0x8
# CHECK-NEXT: adds r2, #0xff
# CHECK-NEXT: lsls r2, r2, #0x8
# CHECK-NEXT: adds r2, #0xff
# CHECK-NEXT: str r2, [r3]
# CHECK-NEXT: movs r3, #0xe0
# CHECK-NEXT: lsls r3, r3, #0x10
# CHECK-NEXT: adds r3, #0xe0
# CHECK-NEXT: lsls r3, r3, #0x8
# CHECK-NEXT: adds r3, #0x10
# CHECK-NEXT: movs r2, #0x5
# CHECK-NEXT: str r2, [r3]
# Start read: SYST_CVR (0xe000e018) -> results[0] (0x20002a00).
# CHECK-NEXT: movs r3, #0xe0
# CHECK-NEXT: lsls r3, r3, #0x10
# CHECK-NEXT: adds r3, #0xe0
# CHECK-NEXT: lsls r3, r3, #0x8
# CHECK-NEXT: adds r3, #0x18
# CHECK-NEXT: dsb sy
# CHECK-NEXT: isb sy
# CHECK-NEXT: ldr r2, [r3]
# CHECK-NEXT: movs r3, #0x80
# CHECK-NEXT: lsls r3, r3, #0x10
# CHECK-NEXT: adds r3, #0xa8
# CHECK-NEXT: lsls r3, r3, #0x6
# CHECK-NEXT: str r2, [r3]
# CHECK-NEXT: movs r2, #0x0
# CHECK-NEXT: str r2, [r3, #0x4]
# Flags = 0x20000000 (C) through r2.
# CHECK-NEXT: push {r2}
# CHECK-NEXT: movs r2, #0x80
# CHECK-NEXT: lsls r2, r2, #0x16
# CHECK-NEXT: msr apsr, r2
# CHECK-NEXT: pop {r2}
# r8 = 0x12345678 through r2, keeping the flags.
# CHECK-NEXT: push {r2}
# CHECK-NEXT: mrs r2, apsr
# CHECK-NEXT: push {r2}
# CHECK-NEXT: movs r2, #0x91
# CHECK-NEXT: lsls r2, r2, #0x8
# CHECK-NEXT: adds r2, #0xa2
# CHECK-NEXT: lsls r2, r2, #0x8
# CHECK-NEXT: adds r2, #0xb3
# CHECK-NEXT: lsls r2, r2, #0x5
# CHECK-NEXT: adds r2, #0x18
# CHECK-NEXT: mov r8, r2
# CHECK-NEXT: pop {r2}
# CHECK-NEXT: msr apsr, r2
# CHECK-NEXT: pop {r2}
# r1 = 0xffffff00, keeping the flags with r1 alone.
# CHECK-NEXT: mrs r1, apsr
# CHECK-NEXT: push {r1}
# CHECK-NEXT: movs r1, #0xff
# CHECK-NEXT: mvns r1, r1
# CHECK-NEXT: push {r1}
# CHECK-NEXT: ldr r1, [sp, #0x4]
# CHECK-NEXT: msr apsr, r1
# CHECK-NEXT: pop {r1}
# CHECK-NEXT: add sp, #0x4
# The snippet.
# CHECK-NEXT: adcs r1, r1
# CHECK-NEXT: add r1, r8
# End read -> results[1] (0x20002a08).
# CHECK-NEXT: movs r3, #0xe0
# CHECK-NEXT: lsls r3, r3, #0x10
# CHECK-NEXT: adds r3, #0xe0
# CHECK-NEXT: lsls r3, r3, #0x8
# CHECK-NEXT: adds r3, #0x18
# CHECK-NEXT: dsb sy
# CHECK-NEXT: isb sy
# CHECK-NEXT: ldr r2, [r3]
# CHECK-NEXT: movs r3, #0x80
# CHECK-NEXT: lsls r3, r3, #0x10
# CHECK-NEXT: adds r3, #0xa8
# CHECK-NEXT: lsls r3, r3, #0x6
# CHECK-NEXT: adds r3, #0x8
# CHECK-NEXT: str r2, [r3]
# CHECK-NEXT: movs r2, #0x0
# CHECK-NEXT: str r2, [r3, #0x4]
# CHECK-NEXT: bx lr

# The loop counter r11 = 2 (4 instructions, 2 per copy), set up last.
# LOOP:      add sp, #0x4
# LOOP-NEXT: push {r2}
# LOOP-NEXT: mrs r2, apsr
# LOOP-NEXT: push {r2}
# LOOP-NEXT: movs r2, #0x2
# LOOP-NEXT: mov r11, r2
# LOOP-NEXT: pop {r2}
# LOOP-NEXT: msr apsr, r2
# LOOP-NEXT: pop {r2}
# LOOP-NEXT: [[LOOP:[0-9a-f]+]]: {{.*}} adcs r1, r1
# LOOP-NEXT: add r1, r8
# LOOP-NEXT: push {r2}
# LOOP-NEXT: mov r2, r11
# LOOP-NEXT: subs r2, #0x1
# LOOP-NEXT: mov r11, r2
# LOOP-NEXT: pop {r2}
# LOOP-NEXT: beq 0x[[EXIT:[0-9a-f]+]]
# LOOP-NEXT: b 0x[[LOOP]]
# LOOP-NEXT: [[EXIT]]: {{.*}} movs r3, #0xe0
