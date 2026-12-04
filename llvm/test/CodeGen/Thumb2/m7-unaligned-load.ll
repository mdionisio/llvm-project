; RUN: llc -mtriple=thumbv7em-none-eabihf -mcpu=cortex-m7 -debug-only=machine-scheduler -o /dev/null %s 2>&1 | FileCheck %s
; REQUIRES: asserts

; On the Cortex-M7, a word load that is not aligned to 4 bytes issues alone and
; its result is available 3 cycles later.

; CHECK-LABEL: Machine code for function unaligned
; CHECK:      t2LDRi12 {{.*}} align 2)
; CHECK:      Data Latency=4
; CHECK:      Single Issue       : true;
define i32 @unaligned(ptr %p, i32 %a) {
  %x = load i32, ptr %p, align 2
  %y = add i32 %x, %a
  ret i32 %y
}

; CHECK-LABEL: Machine code for function aligned
; CHECK:      SU(2): {{.*}} = t2LDRi12
; CHECK:      Data Latency=1
; CHECK:      Single Issue       : false;
define i32 @aligned(ptr %p, i32 %a) {
  %x = load i32, ptr %p, align 4
  %y = add i32 %x, %a
  ret i32 %y
}
