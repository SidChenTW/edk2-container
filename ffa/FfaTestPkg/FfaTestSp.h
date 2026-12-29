/** @file
  UEFI 測試程式與測試用 Secure Partition 之間的約定，以及 FfaMemShare.efi 與 FfaMultiSp.efi 共用的函式。

  SPDX-License-Identifier: MIT
**/

#pragma once

#include <Uefi.h>

// 放在 direct message 的 x4（Arg1），與 ffa-test-sp.S 相同
#define SP_CMD_MEM_INVERT  0x4D454D31           // 把共享記憶體的內容反相
#define SP_CMD_GET_ID      0x49444731           // 送回自己與傳送端的 partition ID
#define SP_CMD_RELAY       0x524C5931           // 傳送 SP_CMD_GET_ID 給另一個 Secure Partition
#define SP_CMD_HOLD        0x484F4C31           // 停在 Secure Partition 內，直到被放行（回 1）或逾時（回 0）
#define SP_CMD_RELEASE     0x52454C31           // 放行停在 SP_CMD_HOLD 的核心

#define SP_CMD_GET_ADDR    0x41445231           // 送回測試資料的位址
#define SP_CMD_READ        0x52454431           // 不經 FF-A，直接讀取指定的位址
#define SP_CMD_WRITE       0x57524931           // 不經 FF-A，直接寫入指定的位址

// SP_CMD_READ、SP_CMD_WRITE 的結果，與 ffa-test-sp.S 相同
#define SP_ACCESS_DONE     0                    // 存取完成
#define SP_ACCESS_BLOCKED  2                    // Secure Partition 自己的頁表允許，但存取時發生 data abort

// ffa-test-sp.dts 的 uuid
#define FFA_TEST_SP_GUID \
  { 0xa212a92e, 0x212f, 0x44d5, { 0xae, 0x91, 0x1e, 0x17, 0x1d, 0x97, 0xb8, 0xd5 } }

// ffa-test-sp2.dts 的 uuid
#define FFA_TEST_SP2_GUID \
  { 0x5c0b1f0e, 0x8a3d, 0x4b52, { 0x9f, 0x64, 0x2d, 0x7e, 0x6a, 0xc1, 0xb0, 0x93 } }

#define SHARE_PAGES  2

/**
  把記憶體分享給 Secure Partition。

  @param[in]  Buffer  要分享的記憶體，共 SHARE_PAGES 頁
  @param[in]  MyId    自己的 partition ID
  @param[in]  SpId    接收端的 partition ID
  @param[out] Handle  代表這次分享的 handle

  @retval EFI_SUCCESS  成功
  @retval Others       失敗
**/
EFI_STATUS
ShareMemory (
  IN  VOID    *Buffer,
  IN  UINT16  MyId,
  IN  UINT16  SpId,
  OUT UINT64  *Handle
  );

/**
  請 Secure Partition 把 handle 代表的記憶體反相。

  @param[in]  SpId      Secure Partition 的 ID
  @param[in]  Handle    ShareMemory() 取得的 handle
  @param[out] SpStatus  Secure Partition 的處理結果，0 為成功，負值為 FF-A 錯誤碼

  @retval EFI_SUCCESS  訊息已送達並收到回應
  @retval Others       失敗
**/
EFI_STATUS
RequestInvert (
  IN  UINT16  SpId,
  IN  UINT64  Handle,
  OUT INT64   *SpStatus
  );
