/** @file
  FF-A 記憶體分享範例：把一塊記憶體分享給 Secure Partition，由它直接修改內容，再收回。

  流程：配置記憶體 -> FFA_MEM_SHARE 取得 handle -> 用 direct message 把 handle 交給 Secure Partition
  -> 它取得、修改並歸還 -> FFA_MEM_RECLAIM 收回。接收端在 ffa/sp/ffa-test-sp-mem.c。

  SPDX-License-Identifier: MIT
**/

#include <Uefi.h>
#include <IndustryStandard/ArmFfaMemMgmt.h>
#include <IndustryStandard/ArmFfaPartInfo.h>
#include <Library/ArmFfaLib.h>
#include <Library/ArmFfaMemMgmtLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiLib.h>

// 與 ffa-test-sp.S 相同：請 Secure Partition 把共享記憶體的內容反相
#define SP_CMD_MEM_INVERT  0x4D454D31

#define SHARE_PAGES  2
#define PATTERN      0x1122334455667788

// 與 ffa-test-sp.dts 的 uuid 相同
STATIC EFI_GUID  mSpGuid = {
  0xa212a92e, 0x212f, 0x44d5, { 0xae, 0x91, 0x1e, 0x17, 0x1d, 0x97, 0xb8, 0xd5 }
};

// 分享給一個接收端、一段連續記憶體時的 descriptor
typedef struct {
  FFA_MEMORY_TRANSACTION_DESCRIPTOR        Transaction;
  FFA_ENDPOINT_MEMORY_ACCESS_DESCRIPTOR    Receiver;
  FFA_COMPOSITE_MEMORY_REGION              Region;
  FFA_MEMORY_REGION_CONSTITUENT            Range;
} MEM_SHARE_DESC;

/**
  把記憶體分享給 Secure Partition。

  @param[in]  Buffer  要分享的記憶體，共 SHARE_PAGES 頁
  @param[in]  MyId    自己的 partition ID
  @param[in]  SpId    接收端的 partition ID
  @param[out] Handle  代表這次分享的 handle

  @retval EFI_SUCCESS  成功
  @retval Others       失敗
**/
STATIC
EFI_STATUS
ShareMemory (
  IN  VOID    *Buffer,
  IN  UINT16  MyId,
  IN  UINT16  SpId,
  OUT UINT64  *Handle
  )
{
  EFI_STATUS      Status;
  VOID            *TxBuffer;
  UINT64          TxSize;
  MEM_SHARE_DESC  *Desc;

  // descriptor 要放在 ArmFfaLib 已登記的 TX buffer，SPMC 才讀得到
  Status = ArmFfaLibGetRxTxBuffers (&TxBuffer, &TxSize, NULL, NULL);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Desc = TxBuffer;
  ZeroMem (Desc, sizeof (*Desc));

  Desc->Transaction.SenderId                = MyId;
  Desc->Transaction.Attributes.Type         = FFA_MEMORY_NORMAL_MEM;
  Desc->Transaction.Attributes.Cacheability = FFA_MEMORY_CACHE_WRITE_BACK;
  Desc->Transaction.Attributes.Shareability = FFA_MEMORY_INNER_SHAREABLE;
  Desc->Transaction.MemoryAccessDescSize    = sizeof (Desc->Receiver);
  Desc->Transaction.ReceiverCount           = 1;
  Desc->Transaction.ReceiversOffset         = OFFSET_OF (MEM_SHARE_DESC, Receiver);

  Desc->Receiver.ReceiverPermissions.ReceiverId             = SpId;
  Desc->Receiver.ReceiverPermissions.Permissions.DataAccess = FFA_DATA_ACCESS_RW;
  Desc->Receiver.CompositeMemoryRegionOffset                = OFFSET_OF (MEM_SHARE_DESC, Region);

  Desc->Region.TotalPageCount   = SHARE_PAGES;
  Desc->Region.ConstituentCount = 1;
  Desc->Range.Address           = (UINTN)Buffer;
  Desc->Range.PageCount         = SHARE_PAGES;

  return ArmFfaMemLibShareRxTx (sizeof (*Desc), sizeof (*Desc), Handle);
}

/**
  請 Secure Partition 把 handle 代表的記憶體反相。

  @param[in]  SpId      Secure Partition 的 ID
  @param[in]  Handle    ShareMemory() 取得的 handle
  @param[out] SpStatus  Secure Partition 的處理結果，0 為成功，負值為 FF-A 錯誤碼

  @retval EFI_SUCCESS  訊息已送達並收到回應
  @retval Others       失敗
**/
STATIC
EFI_STATUS
RequestInvert (
  IN  UINT16  SpId,
  IN  UINT64  Handle,
  OUT INT64   *SpStatus
  )
{
  EFI_STATUS       Status;
  DIRECT_MSG_ARGS  Msg;

  ZeroMem (&Msg, sizeof (Msg));
  Msg.Arg0  = Handle;
  Msg.Arg1  = SP_CMD_MEM_INVERT;
  Status    = ArmFfaLibMsgSendDirectReq (SpId, 0, &Msg);
  *SpStatus = (INT64)Msg.Arg0;
  return Status;
}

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
