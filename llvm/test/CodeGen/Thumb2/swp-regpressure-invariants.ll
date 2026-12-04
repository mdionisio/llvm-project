; RUN: llc -mtriple=thumbv7em-none-eabihf -mcpu=cortex-m7 -O3 -stats -o /dev/null %s 2>&1 | FileCheck %s
; REQUIRES: asserts

; The registers that are only read in the loop are live throughout it. Do not
; pipeline the second loop: with 8 base addresses and the loop bound there are
; not enough registers.

; CHECK: 1 pipeliner {{.*}} Number of loops software pipelined

define i32 @low_pressure(ptr %t, i32 %n) {
entry:
  %g0 = getelementptr inbounds ptr, ptr %t, i32 0
  %p0 = load ptr, ptr %g0
  %g1 = getelementptr inbounds ptr, ptr %t, i32 1
  %p1 = load ptr, ptr %g1
  %g2 = getelementptr inbounds ptr, ptr %t, i32 2
  %p2 = load ptr, ptr %g2
  %g3 = getelementptr inbounds ptr, ptr %t, i32 3
  %p3 = load ptr, ptr %g3
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %s = phi i32 [ 0, %entry ], [ %s.next, %loop ]
  %a0 = getelementptr inbounds i32, ptr %p0, i32 %i
  %x0 = load i32, ptr %a0
  %a1 = getelementptr inbounds i32, ptr %p1, i32 %i
  %x1 = load i32, ptr %a1
  %m0 = mul i32 %x0, %x1
  %s0 = add i32 %m0, %s
  %a2 = getelementptr inbounds i32, ptr %p2, i32 %i
  %x2 = load i32, ptr %a2
  %a3 = getelementptr inbounds i32, ptr %p3, i32 %i
  %x3 = load i32, ptr %a3
  %m2 = mul i32 %x2, %x3
  %s.next = add i32 %m2, %s0
  %i.next = add nuw i32 %i, 1
  %c = icmp eq i32 %i.next, %n
  br i1 %c, label %exit, label %loop

exit:
  ret i32 %s.next
}

define i32 @high_pressure(ptr %t, i32 %n) {
entry:
  %g0 = getelementptr inbounds ptr, ptr %t, i32 0
  %p0 = load ptr, ptr %g0
  %g1 = getelementptr inbounds ptr, ptr %t, i32 1
  %p1 = load ptr, ptr %g1
  %g2 = getelementptr inbounds ptr, ptr %t, i32 2
  %p2 = load ptr, ptr %g2
  %g3 = getelementptr inbounds ptr, ptr %t, i32 3
  %p3 = load ptr, ptr %g3
  %g4 = getelementptr inbounds ptr, ptr %t, i32 4
  %p4 = load ptr, ptr %g4
  %g5 = getelementptr inbounds ptr, ptr %t, i32 5
  %p5 = load ptr, ptr %g5
  %g6 = getelementptr inbounds ptr, ptr %t, i32 6
  %p6 = load ptr, ptr %g6
  %g7 = getelementptr inbounds ptr, ptr %t, i32 7
  %p7 = load ptr, ptr %g7
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %s = phi i32 [ 0, %entry ], [ %s.next, %loop ]
  %a0 = getelementptr inbounds i32, ptr %p0, i32 %i
  %x0 = load i32, ptr %a0
  %a1 = getelementptr inbounds i32, ptr %p1, i32 %i
  %x1 = load i32, ptr %a1
  %m0 = mul i32 %x0, %x1
  %s0 = add i32 %m0, %s
  %a2 = getelementptr inbounds i32, ptr %p2, i32 %i
  %x2 = load i32, ptr %a2
  %a3 = getelementptr inbounds i32, ptr %p3, i32 %i
  %x3 = load i32, ptr %a3
  %m2 = mul i32 %x2, %x3
  %s2 = add i32 %m2, %s0
  %a4 = getelementptr inbounds i32, ptr %p4, i32 %i
  %x4 = load i32, ptr %a4
  %a5 = getelementptr inbounds i32, ptr %p5, i32 %i
  %x5 = load i32, ptr %a5
  %m4 = mul i32 %x4, %x5
  %s4 = add i32 %m4, %s2
  %a6 = getelementptr inbounds i32, ptr %p6, i32 %i
  %x6 = load i32, ptr %a6
  %a7 = getelementptr inbounds i32, ptr %p7, i32 %i
  %x7 = load i32, ptr %a7
  %m6 = mul i32 %x6, %x7
  %s.next = add i32 %m6, %s4
  %i.next = add nuw i32 %i, 1
  %c = icmp eq i32 %i.next, %n
  br i1 %c, label %exit, label %loop

exit:
  ret i32 %s.next
}
