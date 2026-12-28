/** @file
  驗證同時有多個 Secure Partition 時，各自能被找到與定址，而且彼此隔離。

  1. 查詢清單，兩個 Secure Partition 都在，ID 不同。
  2. 分別詢問兩者的 ID，確認訊息沒有送錯。
  3. 記憶體只分享給其中一個時，另一個即使知道 handle 也不能取得。兩個方向都測。
  4. 請第一個傳訊息給第二個，確認 Secure Partition 之間能通訊。

  SPDX-License-Identifier: MIT
**/

#include <Uefi.h>
#include <IndustryStandard/ArmFfaPartInfo.h>
#include <IndustryStandard/ArmFfaSvc.h>
#include <Library/ArmFfaLib.h>
#include <Library/ArmFfaMemMgmtLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiLib.h>

#include "FfaTestSp.h"

#define SP_COUNT  2
#define PATTERN   0x1122334455667788

STATIC EFI_GUID  mSpGuid[SP_COUNT] = { FFA_TEST_SP_GUID, FFA_TEST_SP2_GUID };

/**
  用 UUID 找出兩個 Secure Partition，並確認不指定 UUID 的清單也有它們。

  @param[out] SpId  兩個 Secure Partition 的 ID

  @retval EFI_SUCCESS  都找到，ID 不同，且與清單一致
  @retval Others       失敗
**/
STATIC
EFI_STATUS
FindPartitions (
  OUT UINT16  SpId[SP_COUNT]
  )
{
  EFI_STATUS              Status;
  EFI_FFA_PART_INFO_DESC  Sp;
  VOID                    *RxBuffer;
  UINT64                  RxSize;
  UINT32                  Count;
  UINT32                  Size;
  UINT32                  Index;
  UINT16                  Id;
  UINTN                   Listed[SP_COUNT];

  for (Index = 0; Index < SP_COUNT; Index++) {
    Status = ArmFfaLibGetPartitionInfo (&mSpGuid[Index], &Sp);
    if (EFI_ERROR (Status)) {
      Print (L"ArmFfaLibGetPartitionInfo %g: %r\n", &mSpGuid[Index], Status);
      return Status;
    }

    SpId[Index]   = Sp.PartitionId;
    Listed[Index] = 0;
  }

  Status = ArmFfaLibGetRxTxBuffers (NULL, NULL, &RxBuffer, &RxSize);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  // 不指定 UUID：列出全部
  Status = ArmFfaLibPartitionInfoGet (NULL, FFA_PART_INFO_FLAG_TYPE_DESC, &Count, &Size);
  if (EFI_ERROR (Status)) {
    Print (L"ArmFfaLibPartitionInfoGet: %r\n", Status);
    return Status;
  }

  for (Index = 0; Index < Count; Index++) {
    Id = ((EFI_FFA_PART_INFO_DESC *)((UINT8 *)RxBuffer + (UINTN)Index * Size))->PartitionId;
    Print (L"Listed partition: 0x%04x\n", Id);
    Listed[0] += (Id == SpId[0]);
    Listed[1] += (Id == SpId[1]);
  }

  ArmFfaLibRxRelease (0);

  if ((SpId[0] == SpId[1]) || (Listed[0] != 1) || (Listed[1] != 1)) {
    Print (L"Partition list does not match: 0x%04x, 0x%04x\n", SpId[0], SpId[1]);
    return EFI_DEVICE_ERROR;
  }

  return EFI_SUCCESS;
}

/**
  詢問 partition ID，核對回答的是誰、它看到的傳送端是誰。

  @param[in] SpId      訊息的接收端
  @param[in] Command   SP_CMD_GET_ID 或 SP_CMD_RELAY
  @param[in] Target    SP_CMD_RELAY 時，由接收端轉而詢問的對象
  @param[in] Answerer  預期由誰回答
  @param[in] Sender    預期回答者看到的傳送端

  @retval EFI_SUCCESS  符合預期
  @retval Others       失敗
**/
STATIC
EFI_STATUS
CheckId (
  IN UINT16  SpId,
  IN UINTN   Command,
  IN UINT16  Target,
  IN UINT16  Answerer,
  IN UINT16  Sender
  )
{
  EFI_STATUS       Status;
  DIRECT_MSG_ARGS  Msg;

  ZeroMem (&Msg, sizeof (Msg));
  Msg.Arg0 = Target;
  Msg.Arg1 = Command;
  Status   = ArmFfaLibMsgSendDirectReq (SpId, 0, &Msg);
  Print (L"Message to 0x%04x: %r, answered by 0x%lx, sent by 0x%lx\n", SpId, Status, Msg.Arg0, Msg.Arg1);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return ((Msg.Arg0 == Answerer) && (Msg.Arg1 == Sender)) ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}

/**
  確認 Secure Partition 不能取得沒有分享給它的記憶體。

  @param[in] Buffer    分享給別人的記憶體
  @param[in] Expected  記憶體目前的內容
  @param[in] SpId      不該有存取權的 Secure Partition
  @param[in] Handle    這次分享的 handle

  @retval EFI_SUCCESS  被拒絕，內容也沒有改變
  @retval Others       失敗
**/
STATIC
EFI_STATUS
CheckDenied (
  IN UINT64  *Buffer,
  IN UINT64  Expected,
  IN UINT16  SpId,
  IN UINT64  Handle
  )
{
  EFI_STATUS  Status;
  INT64       SpStatus;

  Status = RequestInvert (SpId, Handle, &SpStatus);
  Print (L"  0x%04x (not shared with it): %r, %ld\n", SpId, Status, SpStatus);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return ((SpStatus != 0) && (Buffer[0] == Expected)) ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}

/**
  把記憶體只分享給 Receiver，確認 Receiver 能使用而 Other 不能。

  @param[in,out] Buffer    SHARE_PAGES 頁。收不回時設為 NULL，因為 Secure Partition 可能還在使用
  @param[in]     MyId      自己的 partition ID
  @param[in]     Receiver  分享的對象
  @param[in]     Other     另一個 Secure Partition

  @retval EFI_SUCCESS  符合預期
  @retval Others       失敗
**/
STATIC
EFI_STATUS
CheckIsolation (
  IN OUT UINT64  **Buffer,
  IN     UINT16  MyId,
  IN     UINT16  Receiver,
  IN     UINT16  Other
  )
{
  EFI_STATUS  Status;
  EFI_STATUS  ReclaimStatus;
  UINT64      Handle;
  INT64       SpStatus;

  SetMem64 (*Buffer, EFI_PAGES_TO_SIZE (SHARE_PAGES), PATTERN);

  Status = ShareMemory (*Buffer, MyId, Receiver, &Handle);
  if (EFI_ERROR (Status)) {
    Print (L"FFA_MEM_SHARE: %r\n", Status);
    return Status;
  }

  Print (L"Shared with 0x%04x, handle 0x%lx\n", Receiver, Handle);

  Status = CheckDenied (*Buffer, PATTERN, Other, Handle);
  if (!EFI_ERROR (Status)) {
    // 同一個 handle 給對的接收端就能用，證明上面被拒絕是因為身分，不是 handle 或要求本身有問題
    Status = RequestInvert (Receiver, Handle, &SpStatus);
    Print (L"  0x%04x (receiver): %r, %ld\n", Receiver, Status, SpStatus);
    if (!EFI_ERROR (Status) && ((SpStatus != 0) || ((*Buffer)[0] != ~(UINT64)PATTERN))) {
      Status = EFI_DEVICE_ERROR;
    }
  }

  ReclaimStatus = ArmFfaMemLibReclaim (Handle, 0);
  if (EFI_ERROR (ReclaimStatus)) {
    Print (L"FFA_MEM_RECLAIM: %r\n", ReclaimStatus);
    *Buffer = NULL;
    return ReclaimStatus;
  }

  return Status;
}

EFI_STATUS
EFIAPI
FfaMultiSpEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  UINT16      MyId;
  UINT16      SpId[SP_COUNT];
  UINT64      *Buffer;
  UINTN       Index;

  Buffer = NULL;
  if (!IsFfaSupported ()) {
    Print (L"FF-A is not supported\n");
    Status = EFI_UNSUPPORTED;
    goto Done;
  }

  Status = ArmFfaLibPartitionIdGet (&MyId);
  if (EFI_ERROR (Status)) {
    Print (L"ArmFfaLibPartitionIdGet: %r\n", Status);
    goto Done;
  }

  Status = FindPartitions (SpId);
  if (EFI_ERROR (Status)) {
    goto Done;
  }

  for (Index = 0; Index < SP_COUNT; Index++) {
    Status = CheckId (SpId[Index], SP_CMD_GET_ID, 0, SpId[Index], MyId);
    if (EFI_ERROR (Status)) {
      goto Done;
    }
  }

  Buffer = AllocatePages (SHARE_PAGES);
  if (Buffer == NULL) {
    Status = EFI_OUT_OF_RESOURCES;
    goto Done;
  }

  for (Index = 0; Index < SP_COUNT; Index++) {
    Status = CheckIsolation (&Buffer, MyId, SpId[Index], SpId[1 - Index]);
    if (EFI_ERROR (Status)) {
      goto Done;
    }
  }

  // 由第一個 Secure Partition 詢問第二個，所以第二個看到的傳送端是第一個，不是 UEFI
  Status = CheckId (SpId[0], SP_CMD_RELAY, SpId[1], SpId[1], SpId[0]);

Done:
  if (Buffer != NULL) {
    FreePages (Buffer, SHARE_PAGES);
  }

  Print (EFI_ERROR (Status) ? L"FFA_MULTI_SP_FAIL\n" : L"FFA_MULTI_SP_PASS\n");
  return Status;
}
