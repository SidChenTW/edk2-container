/** @file
  把記憶體分享給測試用 Secure Partition，並請它處理。接收端在 ffa/sp/ffa-test-sp-mem.c。

  SPDX-License-Identifier: MIT
**/

#include <IndustryStandard/ArmFfaMemMgmt.h>
#include <Library/ArmFfaLib.h>
#include <Library/ArmFfaMemMgmtLib.h>
#include <Library/BaseMemoryLib.h>

#include "FfaTestSp.h"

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
