/** @file
  StmmRawSvc (ARM_SVC_ARGS *Args)：用結構內的 x0–x17 執行 SVC，再把傳回的 x0–x17 存回去。

  SPDX-License-Identifier: MIT
**/

#include <AsmMacroLib.h>

ASM_FUNC(StmmRawSvc)
  // x0 會被參數蓋掉；x19 在 SVC 前後不變，用來保存結構的位址
  stp   x19, x30, [sp, #-16]!
  mov   x19, x0

  ldp   x2, x3, [x19, #16]
  ldp   x4, x5, [x19, #32]
  ldp   x6, x7, [x19, #48]
  ldp   x8, x9, [x19, #64]
  ldp   x10, x11, [x19, #80]
  ldp   x12, x13, [x19, #96]
  ldp   x14, x15, [x19, #112]
  ldp   x16, x17, [x19, #128]
  ldp   x0, x1, [x19]

  svc   #0
  // 避免推測執行 SVC 之後的指令，與 EDK2 的 ArmCallSvc() 相同
  dsb   nsh
  isb

  stp   x0, x1, [x19]
  stp   x2, x3, [x19, #16]
  stp   x4, x5, [x19, #32]
  stp   x6, x7, [x19, #48]
  stp   x8, x9, [x19, #64]
  stp   x10, x11, [x19, #80]
  stp   x12, x13, [x19, #96]
  stp   x14, x15, [x19, #112]
  stp   x16, x17, [x19, #128]

  ldp   x19, x30, [sp], #16
  ret
