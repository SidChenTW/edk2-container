/** @file
  FF-A 記憶體分享範例：把一塊記憶體分享給 Secure Partition，由它直接修改內容，再收回。

  流程：配置記憶體 -> FFA_MEM_SHARE 取得 handle -> 用 direct message 把 handle 交給 Secure Partition
  -> 它取得、修改並歸還 -> FFA_MEM_RECLAIM 收回。分享與請求處理的函式在 FfaTestSp.c。

  SPDX-License-Identifier: MIT
**/

#include <Uefi.h>
#include <IndustryStandard/ArmFfaPartInfo.h>
#include <Library/ArmFfaLib.h>
#include <Library/ArmFfaMemMgmtLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiLib.h>

#include "FfaTestSp.h"

#define PATTERN  0x1122334455667788

STATIC EFI_GUID  mSpGuid = FFA_TEST_SP_GUID;

EFI_STATUS
EFIAPI
FfaMemShareEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS              Status;
  EFI_STATUS              ReclaimStatus;
  EFI_FFA_PART_INFO_DESC  Sp;
  UINT16                  MyId;
  UINT64                  Handle;
  UINT64                  *Buffer;
  UINTN                   Index;
  INT64                   SpStatus;

  Buffer = NULL;
  if (!IsFfaSupported ()) {
    Print (L"FF-A is not supported\n");
    Status = EFI_UNSUPPORTED;
    goto Done;
  }

  Status = ArmFfaLibGetPartitionInfo (&mSpGuid, &Sp);
  if (EFI_ERROR (Status)) {
    Print (L"ArmFfaLibGetPartitionInfo: %r\n", Status);
    goto Done;
  }

  Status = ArmFfaLibPartitionIdGet (&MyId);
  if (EFI_ERROR (Status)) {
    Print (L"ArmFfaLibPartitionIdGet: %r\n", Status);
    goto Done;
  }

  Buffer = AllocatePages (SHARE_PAGES);
  if (Buffer == NULL) {
    Status = EFI_OUT_OF_RESOURCES;
    goto Done;
  }

  SetMem64 (Buffer, EFI_PAGES_TO_SIZE (SHARE_PAGES), PATTERN);

  Status = ShareMemory (Buffer, MyId, Sp.PartitionId, &Handle);
  if (EFI_ERROR (Status)) {
    Print (L"FFA_MEM_SHARE: %r\n", Status);
    goto Done;
  }

  Print (L"Shared %d pages at 0x%lx, handle 0x%lx\n", SHARE_PAGES, (UINT64)(UINTN)Buffer, Handle);
  Print (L"Before: 0x%lx\n", Buffer[0]);

  Status = RequestInvert (Sp.PartitionId, Handle, &SpStatus);

  // 不論結果都要先收回，記憶體才能釋放。收不回時寧可不釋放，因為 Secure Partition 可能還在使用
  ReclaimStatus = ArmFfaMemLibReclaim (Handle, 0);
  if (EFI_ERROR (ReclaimStatus)) {
    Print (L"FFA_MEM_RECLAIM: %r\n", ReclaimStatus);
    Buffer = NULL;
    Status = ReclaimStatus;
    goto Done;
  }

  if (EFI_ERROR (Status) || (SpStatus != 0)) {
    Print (L"Secure partition failed: %r, %ld\n", Status, SpStatus);
    Status = EFI_DEVICE_ERROR;
    goto Done;
  }

  Print (L"After:  0x%lx\n", Buffer[0]);
  for (Index = 0; Index < EFI_PAGES_TO_SIZE (SHARE_PAGES) / sizeof (*Buffer); Index++) {
    if (Buffer[Index] != ~(UINT64)PATTERN) {
      Print (L"Unexpected data at index %d: 0x%lx\n", Index, Buffer[Index]);
      Status = EFI_DEVICE_ERROR;
      goto Done;
    }
  }

  // 收回後 handle 就失效，Secure Partition 不能再取得這塊記憶體
  Status = RequestInvert (Sp.PartitionId, Handle, &SpStatus);
  if (EFI_ERROR (Status) || (SpStatus == 0) || (Buffer[0] != ~(UINT64)PATTERN)) {
    Print (L"Memory is still accessible after reclaim: %r, %ld\n", Status, SpStatus);
    Status = EFI_DEVICE_ERROR;
  }

Done:
  if (Buffer != NULL) {
    FreePages (Buffer, SHARE_PAGES);
  }

  Print (EFI_ERROR (Status) ? L"FFA_MEM_SHARE_FAIL\n" : L"FFA_MEM_SHARE_PASS\n");
  return Status;
}
