/** @file
  驗證同時有多個 Secure Partition 時，各自能被找到與定址，而且彼此隔離。

  1. 查詢清單，兩個 Secure Partition 都在，ID 不同。
  2. 分別詢問兩者的 ID，確認訊息沒有送錯。
  3. 記憶體只分享給其中一個時，另一個即使知道 handle 也不能取得。兩個方向都測。
  4. 請第一個傳訊息給第二個，確認 Secure Partition 之間能通訊。
  5. 請其中一個不經 FF-A，直接讀寫另一個的記憶體，確認被 Hafnium 擋下。兩個方向都測。
  6. 請兩者直接讀寫 StandaloneMM 存放 UEFI 變數的 flash，確認被 Hafnium 擋下。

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

// StandaloneMM 存放 UEFI 變數的 flash，與 ffa/sp/stmm.dts 的 variable_flash 相同
#define VARIABLE_FLASH_BASE  0x03f40000

// ESR_EL1 的欄位
#define ESR_EC(Esr)            (((Esr) >> 26) & 0x3F)
#define ESR_EC_DATA_ABORT      0x25              // 發生在 S-EL1 的 data abort
#define ESR_WNR                BIT6              // 1 為寫入，0 為讀取
#define ESR_FAULT_TYPE(Esr)    (((Esr) >> 2) & 0xF)
#define ESR_FAULT_TRANSLATION  1                 // 頁表沒有對應這個位址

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

/**
  請 Secure Partition 不經 FF-A，直接讀寫一個位址。

  @param[in]     SpId     執行存取的 Secure Partition
  @param[in]     Command  SP_CMD_READ 或 SP_CMD_WRITE
  @param[in]     Address  要存取的位址
  @param[in]     Blocked  預期是否被擋下
  @param[in,out] Value    寫入時是要寫的值；讀取時送回讀到的值

  @retval EFI_SUCCESS  符合預期
  @retval Others       失敗
**/
STATIC
EFI_STATUS
CheckAccess (
  IN     UINT16   SpId,
  IN     UINTN    Command,
  IN     UINT64   Address,
  IN     BOOLEAN  Blocked,
  IN OUT UINT64   *Value
  )
{
  EFI_STATUS       Status;
  DIRECT_MSG_ARGS  Msg;
  UINT64           Esr;

  ZeroMem (&Msg, sizeof (Msg));
  Msg.Arg0 = Address;
  Msg.Arg1 = Command;
  Msg.Arg2 = *Value;
  Status   = ArmFfaLibMsgSendDirectReq (SpId, 0, &Msg);
  Esr      = Msg.Arg2;
  Print (
    L"  0x%04x %s 0x%lx: %r, result %ld, data 0x%lx, ESR 0x%lx, FAR 0x%lx\n",
    SpId,
    (Command == SP_CMD_WRITE) ? L"write" : L"read",
    Address,
    Status,
    Msg.Arg1,
    Msg.Arg0,
    Esr,
    Msg.Arg3
    );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (Command == SP_CMD_READ) {
    *Value = Msg.Arg0;
  }

  if (!Blocked) {
    return (Msg.Arg1 == SP_ACCESS_DONE) ? EFI_SUCCESS : EFI_DEVICE_ERROR;
  }

  // 不只看有沒有失敗，還要確認原因：是這個位址、這種存取，因為沒有對應而失敗，而且沒有讀到資料
  if ((Msg.Arg1 != SP_ACCESS_BLOCKED) ||
      (Msg.Arg0 != 0) ||
      (ESR_EC (Esr) != ESR_EC_DATA_ABORT) ||
      (ESR_FAULT_TYPE (Esr) != ESR_FAULT_TRANSLATION) ||
      (((Esr & ESR_WNR) != 0) != (Command == SP_CMD_WRITE)) ||
      (Msg.Arg3 != Address))
  {
    return EFI_SECURITY_VIOLATION;
  }

  return EFI_SUCCESS;
}

/**
  確認 Other 不能直接讀寫 Owner 的記憶體。

  @param[in] Owner  記憶體的擁有者
  @param[in] Other  另一個 Secure Partition

  @retval EFI_SUCCESS  讀寫都被擋下，資料沒有改變
  @retval Others       失敗
**/
STATIC
EFI_STATUS
CheckDirectAccess (
  IN UINT16  Owner,
  IN UINT16  Other
  )
{
  EFI_STATUS       Status;
  DIRECT_MSG_ARGS  Msg;
  UINT64           Address;
  UINT64           Value;

  ZeroMem (&Msg, sizeof (Msg));
  Msg.Arg1 = SP_CMD_GET_ADDR;
  Status   = ArmFfaLibMsgSendDirectReq (Owner, 0, &Msg);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Address = Msg.Arg0;
  Print (L"Direct access to memory of 0x%04x\n", Owner);

  // 擁有者用相同的程式碼與位址可以讀寫，證明下面被擋下是因為身分，不是位址或測試本身有問題
  Value  = PATTERN;
  Status = CheckAccess (Owner, SP_CMD_WRITE, Address, FALSE, &Value);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Value  = 0;
  Status = CheckAccess (Other, SP_CMD_READ, Address, TRUE, &Value);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Value  = ~(UINT64)PATTERN;
  Status = CheckAccess (Other, SP_CMD_WRITE, Address, TRUE, &Value);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Value  = 0;
  Status = CheckAccess (Owner, SP_CMD_READ, Address, FALSE, &Value);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return (Value == PATTERN) ? EFI_SUCCESS : EFI_SECURITY_VIOLATION;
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
  UINT64      Value;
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
  if (EFI_ERROR (Status)) {
    goto Done;
  }

  for (Index = 0; Index < SP_COUNT; Index++) {
    Status = CheckDirectAccess (SpId[Index], SpId[1 - Index]);
    if (EFI_ERROR (Status)) {
      goto Done;
    }
  }

  // 只測被擋下的一方；StandaloneMM 自己能存取，由 FfaVariableTest 證明
  Print (L"Direct access to the UEFI variable flash\n");
  for (Index = 0; Index < SP_COUNT; Index++) {
    Value  = 0;
    Status = CheckAccess (SpId[Index], SP_CMD_READ, VARIABLE_FLASH_BASE, TRUE, &Value);
    if (!EFI_ERROR (Status)) {
      Status = CheckAccess (SpId[Index], SP_CMD_WRITE, VARIABLE_FLASH_BASE, TRUE, &Value);
    }

    if (EFI_ERROR (Status)) {
      goto Done;
    }
  }

Done:
  if (Buffer != NULL) {
    FreePages (Buffer, SHARE_PAGES);
  }

  Print (EFI_ERROR (Status) ? L"FFA_MULTI_SP_FAIL\n" : L"FFA_MULTI_SP_PASS\n");
  return Status;
}
