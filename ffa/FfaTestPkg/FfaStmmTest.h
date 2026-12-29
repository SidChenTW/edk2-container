/** @file
  FfaStmmTest.efi（UEFI）與 FfaStmmTestMm（MM driver）之間的約定。

  SPDX-License-Identifier: MIT
**/

#pragma once

#include <Uefi.h>

// 放在 MM Communicate 的 HeaderGuid，MM Core 用它找到處理的 driver
#define FFA_STMM_TEST_GUID \
  { 0x7d3a1c0e, 0x52b4, 0x4f0a, { 0x9b, 0x66, 0x0c, 0x4e, 0x8a, 0x21, 0xd7, 0x35 } }

typedef struct {
  UINT64    Count;                              // 回覆時填入 driver 載入後處理過的請求數
  UINT8     Data[];                             // driver 把每個 byte 反相，長度由 MessageLength 決定
} FFA_STMM_TEST_MESSAGE;
