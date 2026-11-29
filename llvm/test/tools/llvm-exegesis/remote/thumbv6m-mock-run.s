# REQUIRES: arm-registered-target

# Check the remote execution mode on ARMv6-M (Cortex-M0+) against the mock
# helper, with SysTick as the counter: a 24-bit down counter that the mock
# starts close to zero, so it wraps. All the instructions of the snippet
# are 16-bit.

# RUN: rm -f %t.log
# RUN: llvm-exegesis --mtriple=thumbv6m-none-eabi --mcpu=cortex-m0plus --mode=latency \
# RUN:   --execution-mode=remote --remote-target=%S/Inputs/thumbv6m-systick.yaml \
# RUN:   --remote-helper='%exegesis_mock_helper --function 0x20001000 --results 0x20002A00 --insn-size 2 --down --start 5 --width 24 --log %t.log' \
# RUN:   --repetition-mode=middle-half-duplicate --min-instructions=1000 \
# RUN:   --snippets-file=%s | FileCheck %s
# RUN: FileCheck %s --check-prefix=LOG < %t.log

# LLVM-EXEGESIS-DEFREG R1 0
# LLVM-EXEGESIS-DEFREG R2 0
adds r1, r1, r2

# CHECK:      mode: latency
# CHECK:      llvm_triple: thumbv6m-unknown-none-eabi
# CHECK:      measurements:
# CHECK-NEXT:   - { key: latency, value: 1, per_snippet_value: 1
# CHECK:      error: ''

# LOG:      hello 1
# LOG-NEXT: write 0x20002400 <1536 bytes>
# LOG-NEXT: write 0x20000000 <2 bytes>
# LOG-NEXT: write 0x20001000 <{{[0-9]+}} bytes>
# LOG-NEXT: write 0x20002a00 <16 bytes>
# LOG-NEXT: run 0x20001000 0x20000000 2000 r0=0x20002400 sp=0x20002f00 lr=0x20000001 xpsr=0x1000000
# LOG-NEXT: read 0x20002a00 0x10
# LOG:      quit
