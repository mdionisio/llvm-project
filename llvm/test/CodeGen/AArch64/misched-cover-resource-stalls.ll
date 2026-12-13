; RUN: llc < %s -mtriple=aarch64 -mcpu=cortex-a53 | FileCheck %s
; RUN: llc < %s -mtriple=aarch64 -mcpu=cortex-a53 -misched-cover-resource-stalls=false | FileCheck %s --check-prefix=STARVED

; Bottom-up, the Cortex-A53 Q-register loads hold the unbuffered load/store unit
; for two cycles and the stores for one. When a store is available in every
; cycle, a load never finds two free cycles below the reserved ones and stays
; in the pending queue until all the stores are scheduled, so all the loaded
; values are live at once and spill. The stall is covered by the load's own
; occupancy, so it must not be a hazard.

; CHECK-LABEL: move_and_clear:
; CHECK-NOT: Spill
; CHECK-NOT: Reload
; CHECK: ret
; STARVED-LABEL: move_and_clear:
; STARVED: Spill

define void @move_and_clear(ptr noalias %a, ptr noalias %b) {
  %pa0 = getelementptr inbounds <2 x double>, ptr %a, i64 0
  %pb0 = getelementptr inbounds <2 x double>, ptr %b, i64 0
  %v0 = load <2 x double>, ptr %pa0, align 16
  store <2 x double> %v0, ptr %pb0, align 16
  store <2 x double> zeroinitializer, ptr %pa0, align 16
  %pa1 = getelementptr inbounds <2 x double>, ptr %a, i64 1
  %pb1 = getelementptr inbounds <2 x double>, ptr %b, i64 1
  %v1 = load <2 x double>, ptr %pa1, align 16
  store <2 x double> %v1, ptr %pb1, align 16
  store <2 x double> zeroinitializer, ptr %pa1, align 16
  %pa2 = getelementptr inbounds <2 x double>, ptr %a, i64 2
  %pb2 = getelementptr inbounds <2 x double>, ptr %b, i64 2
  %v2 = load <2 x double>, ptr %pa2, align 16
  store <2 x double> %v2, ptr %pb2, align 16
  store <2 x double> zeroinitializer, ptr %pa2, align 16
  %pa3 = getelementptr inbounds <2 x double>, ptr %a, i64 3
  %pb3 = getelementptr inbounds <2 x double>, ptr %b, i64 3
  %v3 = load <2 x double>, ptr %pa3, align 16
  store <2 x double> %v3, ptr %pb3, align 16
  store <2 x double> zeroinitializer, ptr %pa3, align 16
  %pa4 = getelementptr inbounds <2 x double>, ptr %a, i64 4
  %pb4 = getelementptr inbounds <2 x double>, ptr %b, i64 4
  %v4 = load <2 x double>, ptr %pa4, align 16
  store <2 x double> %v4, ptr %pb4, align 16
  store <2 x double> zeroinitializer, ptr %pa4, align 16
  %pa5 = getelementptr inbounds <2 x double>, ptr %a, i64 5
  %pb5 = getelementptr inbounds <2 x double>, ptr %b, i64 5
  %v5 = load <2 x double>, ptr %pa5, align 16
  store <2 x double> %v5, ptr %pb5, align 16
  store <2 x double> zeroinitializer, ptr %pa5, align 16
  %pa6 = getelementptr inbounds <2 x double>, ptr %a, i64 6
  %pb6 = getelementptr inbounds <2 x double>, ptr %b, i64 6
  %v6 = load <2 x double>, ptr %pa6, align 16
  store <2 x double> %v6, ptr %pb6, align 16
  store <2 x double> zeroinitializer, ptr %pa6, align 16
  %pa7 = getelementptr inbounds <2 x double>, ptr %a, i64 7
  %pb7 = getelementptr inbounds <2 x double>, ptr %b, i64 7
  %v7 = load <2 x double>, ptr %pa7, align 16
  store <2 x double> %v7, ptr %pb7, align 16
  store <2 x double> zeroinitializer, ptr %pa7, align 16
  %pa8 = getelementptr inbounds <2 x double>, ptr %a, i64 8
  %pb8 = getelementptr inbounds <2 x double>, ptr %b, i64 8
  %v8 = load <2 x double>, ptr %pa8, align 16
  store <2 x double> %v8, ptr %pb8, align 16
  store <2 x double> zeroinitializer, ptr %pa8, align 16
  %pa9 = getelementptr inbounds <2 x double>, ptr %a, i64 9
  %pb9 = getelementptr inbounds <2 x double>, ptr %b, i64 9
  %v9 = load <2 x double>, ptr %pa9, align 16
  store <2 x double> %v9, ptr %pb9, align 16
  store <2 x double> zeroinitializer, ptr %pa9, align 16
  %pa10 = getelementptr inbounds <2 x double>, ptr %a, i64 10
  %pb10 = getelementptr inbounds <2 x double>, ptr %b, i64 10
  %v10 = load <2 x double>, ptr %pa10, align 16
  store <2 x double> %v10, ptr %pb10, align 16
  store <2 x double> zeroinitializer, ptr %pa10, align 16
  %pa11 = getelementptr inbounds <2 x double>, ptr %a, i64 11
  %pb11 = getelementptr inbounds <2 x double>, ptr %b, i64 11
  %v11 = load <2 x double>, ptr %pa11, align 16
  store <2 x double> %v11, ptr %pb11, align 16
  store <2 x double> zeroinitializer, ptr %pa11, align 16
  %pa12 = getelementptr inbounds <2 x double>, ptr %a, i64 12
  %pb12 = getelementptr inbounds <2 x double>, ptr %b, i64 12
  %v12 = load <2 x double>, ptr %pa12, align 16
  store <2 x double> %v12, ptr %pb12, align 16
  store <2 x double> zeroinitializer, ptr %pa12, align 16
  %pa13 = getelementptr inbounds <2 x double>, ptr %a, i64 13
  %pb13 = getelementptr inbounds <2 x double>, ptr %b, i64 13
  %v13 = load <2 x double>, ptr %pa13, align 16
  store <2 x double> %v13, ptr %pb13, align 16
  store <2 x double> zeroinitializer, ptr %pa13, align 16
  %pa14 = getelementptr inbounds <2 x double>, ptr %a, i64 14
  %pb14 = getelementptr inbounds <2 x double>, ptr %b, i64 14
  %v14 = load <2 x double>, ptr %pa14, align 16
  store <2 x double> %v14, ptr %pb14, align 16
  store <2 x double> zeroinitializer, ptr %pa14, align 16
  %pa15 = getelementptr inbounds <2 x double>, ptr %a, i64 15
  %pb15 = getelementptr inbounds <2 x double>, ptr %b, i64 15
  %v15 = load <2 x double>, ptr %pa15, align 16
  store <2 x double> %v15, ptr %pb15, align 16
  store <2 x double> zeroinitializer, ptr %pa15, align 16
  %pa16 = getelementptr inbounds <2 x double>, ptr %a, i64 16
  %pb16 = getelementptr inbounds <2 x double>, ptr %b, i64 16
  %v16 = load <2 x double>, ptr %pa16, align 16
  store <2 x double> %v16, ptr %pb16, align 16
  store <2 x double> zeroinitializer, ptr %pa16, align 16
  %pa17 = getelementptr inbounds <2 x double>, ptr %a, i64 17
  %pb17 = getelementptr inbounds <2 x double>, ptr %b, i64 17
  %v17 = load <2 x double>, ptr %pa17, align 16
  store <2 x double> %v17, ptr %pb17, align 16
  store <2 x double> zeroinitializer, ptr %pa17, align 16
  %pa18 = getelementptr inbounds <2 x double>, ptr %a, i64 18
  %pb18 = getelementptr inbounds <2 x double>, ptr %b, i64 18
  %v18 = load <2 x double>, ptr %pa18, align 16
  store <2 x double> %v18, ptr %pb18, align 16
  store <2 x double> zeroinitializer, ptr %pa18, align 16
  %pa19 = getelementptr inbounds <2 x double>, ptr %a, i64 19
  %pb19 = getelementptr inbounds <2 x double>, ptr %b, i64 19
  %v19 = load <2 x double>, ptr %pa19, align 16
  store <2 x double> %v19, ptr %pb19, align 16
  store <2 x double> zeroinitializer, ptr %pa19, align 16
  %pa20 = getelementptr inbounds <2 x double>, ptr %a, i64 20
  %pb20 = getelementptr inbounds <2 x double>, ptr %b, i64 20
  %v20 = load <2 x double>, ptr %pa20, align 16
  store <2 x double> %v20, ptr %pb20, align 16
  store <2 x double> zeroinitializer, ptr %pa20, align 16
  %pa21 = getelementptr inbounds <2 x double>, ptr %a, i64 21
  %pb21 = getelementptr inbounds <2 x double>, ptr %b, i64 21
  %v21 = load <2 x double>, ptr %pa21, align 16
  store <2 x double> %v21, ptr %pb21, align 16
  store <2 x double> zeroinitializer, ptr %pa21, align 16
  %pa22 = getelementptr inbounds <2 x double>, ptr %a, i64 22
  %pb22 = getelementptr inbounds <2 x double>, ptr %b, i64 22
  %v22 = load <2 x double>, ptr %pa22, align 16
  store <2 x double> %v22, ptr %pb22, align 16
  store <2 x double> zeroinitializer, ptr %pa22, align 16
  %pa23 = getelementptr inbounds <2 x double>, ptr %a, i64 23
  %pb23 = getelementptr inbounds <2 x double>, ptr %b, i64 23
  %v23 = load <2 x double>, ptr %pa23, align 16
  store <2 x double> %v23, ptr %pb23, align 16
  store <2 x double> zeroinitializer, ptr %pa23, align 16
  %pa24 = getelementptr inbounds <2 x double>, ptr %a, i64 24
  %pb24 = getelementptr inbounds <2 x double>, ptr %b, i64 24
  %v24 = load <2 x double>, ptr %pa24, align 16
  store <2 x double> %v24, ptr %pb24, align 16
  store <2 x double> zeroinitializer, ptr %pa24, align 16
  %pa25 = getelementptr inbounds <2 x double>, ptr %a, i64 25
  %pb25 = getelementptr inbounds <2 x double>, ptr %b, i64 25
  %v25 = load <2 x double>, ptr %pa25, align 16
  store <2 x double> %v25, ptr %pb25, align 16
  store <2 x double> zeroinitializer, ptr %pa25, align 16
  %pa26 = getelementptr inbounds <2 x double>, ptr %a, i64 26
  %pb26 = getelementptr inbounds <2 x double>, ptr %b, i64 26
  %v26 = load <2 x double>, ptr %pa26, align 16
  store <2 x double> %v26, ptr %pb26, align 16
  store <2 x double> zeroinitializer, ptr %pa26, align 16
  %pa27 = getelementptr inbounds <2 x double>, ptr %a, i64 27
  %pb27 = getelementptr inbounds <2 x double>, ptr %b, i64 27
  %v27 = load <2 x double>, ptr %pa27, align 16
  store <2 x double> %v27, ptr %pb27, align 16
  store <2 x double> zeroinitializer, ptr %pa27, align 16
  %pa28 = getelementptr inbounds <2 x double>, ptr %a, i64 28
  %pb28 = getelementptr inbounds <2 x double>, ptr %b, i64 28
  %v28 = load <2 x double>, ptr %pa28, align 16
  store <2 x double> %v28, ptr %pb28, align 16
  store <2 x double> zeroinitializer, ptr %pa28, align 16
  %pa29 = getelementptr inbounds <2 x double>, ptr %a, i64 29
  %pb29 = getelementptr inbounds <2 x double>, ptr %b, i64 29
  %v29 = load <2 x double>, ptr %pa29, align 16
  store <2 x double> %v29, ptr %pb29, align 16
  store <2 x double> zeroinitializer, ptr %pa29, align 16
  %pa30 = getelementptr inbounds <2 x double>, ptr %a, i64 30
  %pb30 = getelementptr inbounds <2 x double>, ptr %b, i64 30
  %v30 = load <2 x double>, ptr %pa30, align 16
  store <2 x double> %v30, ptr %pb30, align 16
  store <2 x double> zeroinitializer, ptr %pa30, align 16
  %pa31 = getelementptr inbounds <2 x double>, ptr %a, i64 31
  %pb31 = getelementptr inbounds <2 x double>, ptr %b, i64 31
  %v31 = load <2 x double>, ptr %pa31, align 16
  store <2 x double> %v31, ptr %pb31, align 16
  store <2 x double> zeroinitializer, ptr %pa31, align 16
  %pa32 = getelementptr inbounds <2 x double>, ptr %a, i64 32
  %pb32 = getelementptr inbounds <2 x double>, ptr %b, i64 32
  %v32 = load <2 x double>, ptr %pa32, align 16
  store <2 x double> %v32, ptr %pb32, align 16
  store <2 x double> zeroinitializer, ptr %pa32, align 16
  %pa33 = getelementptr inbounds <2 x double>, ptr %a, i64 33
  %pb33 = getelementptr inbounds <2 x double>, ptr %b, i64 33
  %v33 = load <2 x double>, ptr %pa33, align 16
  store <2 x double> %v33, ptr %pb33, align 16
  store <2 x double> zeroinitializer, ptr %pa33, align 16
  ret void
}
