/** @file
  驗證多個核心都能使用 FF-A，而且同時呼叫時互不干擾。

  1. 每個核心輪流傳訊息給兩個 Secure Partition。
  2. 所有核心同時傳送不同的資料給第一個 Secure Partition，重複多次，確認回覆沒有混到。
  3. 一個核心停在 Secure Partition 內等待，由另一個核心傳訊息放行：
     - 第一個 Secure Partition 每個核心各有一個執行環境，所以能放行。等待的核心能返回，
       就證明兩個核心同時在裡面執行，不需要靠時間判斷。
     - 第二個只有一個執行環境，被佔用時其他核心會收到 BUSY，等待的核心只能等到逾時。

  其他核心由 MP Services 啟動，做完就關機，所以每次啟動也重新驗證了 Secure Partition 在該核心的初始化。
  在其他核心執行的函式不能使用 Print 等 UEFI 服務，結果都交給開機核心檢查與顯示。

  SPDX-License-Identifier: MIT
**/

#include <PiDxe.h>
#include <IndustryStandard/ArmFfaPartInfo.h>
#include <Library/ArmFfaLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/SynchronizationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/MpService.h>

#include "FfaTestSp.h"

#define SP_COUNT       2
#define MAX_CPUS       8                        // Hafnium 的 QEMU 版上限
#define PAYLOAD_COUNT  14                       // direct message 2 的 x4-x17
#define ITERATIONS     2000

STATIC EFI_GUID  mSpGuid[SP_COUNT] = { FFA_TEST_SP_GUID, FFA_TEST_SP2_GUID };

STATIC EFI_MP_SERVICES_PROTOCOL  *mMp;
STATIC UINT16                    mSpId[SP_COUNT];

// 由各核心寫入、開機核心讀取
typedef struct {
  UINT32    Good;                               // 回覆正確
  UINT32    Busy;                               // 收到 FFA_BUSY
  UINT32    Bad;                                // 其他錯誤，或回覆的內容不對
} CPU_RESULT;

STATIC volatile CPU_RESULT  mResult[MAX_CPUS];
STATIC volatile UINT32      mReady;             // 已到達起跑點的核心數
STATIC UINT32               mCpuCount;

STATIC volatile BOOLEAN  mHoldDone;
STATIC EFI_STATUS        mHoldStatus;
STATIC UINTN             mHoldReleased;

/**
  傳送 direct message 2 並核對回覆。每個暫存器的值都包含核心編號、次數與暫存器編號，混到就會發現。

  @param[in] Cpu    目前核心的編號
  @param[in] Sp     Secure Partition 的索引
  @param[in] Round  第幾次
**/
STATIC
VOID
Exchange (
  IN UINTN  Cpu,
  IN UINTN  Sp,
  IN UINTN  Round
  )
{
  EFI_STATUS       Status;
  DIRECT_MSG_ARGS  Msg;
  UINTN            *Payload;
  UINTN            Base;
  UINTN            Index;

  ZeroMem (&Msg, sizeof (Msg));
  Payload = (UINTN *)((UINT8 *)&Msg + OFFSET_OF (DIRECT_MSG_ARGS, Arg0));
  Base    = LShiftU64 (Cpu + 1, 48) | LShiftU64 (Round, 8);
  for (Index = 0; Index < PAYLOAD_COUNT; Index++) {
    Payload[Index] = Base + Index;
  }

  Status = ArmFfaLibMsgSendDirectReq2 (mSpId[Sp], &mSpGuid[Sp], &Msg);
  if (Status == EFI_NO_RESPONSE) {              // ArmFfaLib 對 FFA_BUSY 的轉換
    mResult[Cpu].Busy++;
    return;
  }

  for (Index = 0; !EFI_ERROR (Status) && (Index < PAYLOAD_COUNT); Index++) {
    if (Payload[Index] != ~(Base + Index)) {
      Status = EFI_DEVICE_ERROR;
    }
  }

  if (EFI_ERROR (Status)) {
    mResult[Cpu].Bad++;
  } else {
    mResult[Cpu].Good++;
  }
}

/**
  在其他核心執行：傳一則訊息給每個 Secure Partition。

  @param[in] Context  未使用
**/
STATIC
VOID
EFIAPI
ExchangeOnce (
  IN OUT VOID  *Context
  )
{
  UINTN  Cpu;
  UINTN  Sp;

  mMp->WhoAmI (mMp, &Cpu);
  for (Sp = 0; Sp < SP_COUNT; Sp++) {
    Exchange (Cpu, Sp, 0);
  }
}

/**
  在所有核心執行：等大家到齊後，同時傳送訊息給第一個 Secure Partition。

  @param[in] Context  未使用
**/
STATIC
VOID
EFIAPI
ExchangeMany (
  IN OUT VOID  *Context
  )
{
  UINTN  Cpu;
  UINTN  Round;

  mMp->WhoAmI (mMp, &Cpu);
  InterlockedIncrement (&mReady);
  while (mReady < mCpuCount) {
  }

  for (Round = 0; Round < ITERATIONS; Round++) {
    Exchange (Cpu, 0, Round);
  }
}

/**
  在另一個核心執行：停在 Secure Partition 內，直到被放行或逾時。

  @param[in] Context  Secure Partition 的 ID
**/
STATIC
VOID
EFIAPI
Hold (
  IN OUT VOID  *Context
  )
{
  DIRECT_MSG_ARGS  Msg;

  // 只有一個執行環境時，可能正好被開機核心的 SP_CMD_RELEASE 佔用，所以收到 BUSY 要重試
  do {
    ZeroMem (&Msg, sizeof (Msg));
    Msg.Arg1    = SP_CMD_HOLD;
    mHoldStatus = ArmFfaLibMsgSendDirectReq ((UINT16)(UINTN)Context, 0, &Msg);
  } while (mHoldStatus == EFI_NO_RESPONSE);

  mHoldReleased = Msg.Arg0;
  MemoryFence ();
  mHoldDone = TRUE;
}

/**
  核對每個核心的結果，並清除以供下一項測試使用。

  @param[in] FirstCpu  從哪個核心開始；開機核心沒有參與時為 1
  @param[in] Expected  每個核心應有的正確回覆數

  @retval EFI_SUCCESS  全部正確
  @retval Others       有核心出錯或沒有執行
**/
STATIC
EFI_STATUS
CheckResults (
  IN UINTN   FirstCpu,
  IN UINT32  Expected
  )
{
  EFI_STATUS  Status;
  UINTN       Cpu;

  Status = EFI_SUCCESS;
  for (Cpu = FirstCpu; Cpu < mCpuCount; Cpu++) {
    Print (L"  CPU %d: %d good, %d busy, %d bad\n", Cpu, mResult[Cpu].Good, mResult[Cpu].Busy, mResult[Cpu].Bad);
    if ((mResult[Cpu].Good != Expected) || (mResult[Cpu].Busy != 0) || (mResult[Cpu].Bad != 0)) {
      Status = EFI_DEVICE_ERROR;
    }
  }

  ZeroMem ((VOID *)mResult, sizeof (mResult));
  return Status;
}

/**
  一個核心停在 Secure Partition 內時，從開機核心傳訊息放行。

  @param[in] Event      供 MP Services 通知完成的 event
  @param[in] SpId       Secure Partition 的 ID
  @param[in] PerCpu     TRUE：每個核心各有執行環境，應該能放行；FALSE：只有一個，應該收到 BUSY

  @retval EFI_SUCCESS  符合預期
  @retval Others       失敗
**/
STATIC
EFI_STATUS
CheckHold (
  IN EFI_EVENT  Event,
  IN UINT16     SpId,
  IN BOOLEAN    PerCpu
  )
{
  EFI_STATUS       Status;
  DIRECT_MSG_ARGS  Msg;
  UINTN            Busy;
  UINTN            Bad;
  UINTN            Index;

  mHoldDone = FALSE;
  Status    = mMp->StartupThisAP (mMp, Hold, 1, Event, 0, (VOID *)(UINTN)SpId, NULL);
  if (EFI_ERROR (Status)) {
    Print (L"StartupThisAP: %r\n", Status);
    return Status;
  }

  // 不知道對方何時進入 Secure Partition，所以重複放行，直到它返回
  Busy = 0;
  Bad  = 0;
  while (!mHoldDone) {
    ZeroMem (&Msg, sizeof (Msg));
    Msg.Arg1 = SP_CMD_RELEASE;
    Status   = ArmFfaLibMsgSendDirectReq (SpId, 0, &Msg);
    if (Status == EFI_NO_RESPONSE) {
      Busy++;
    } else if (EFI_ERROR (Status)) {
      Bad++;
    }
  }

  gBS->WaitForEvent (1, &Event, &Index);

  Print (L"  0x%04x: hold %r, released %d; %d busy, %d bad\n", SpId, mHoldStatus, mHoldReleased, Busy, Bad);
  if (EFI_ERROR (mHoldStatus) || (Bad != 0)) {
    return EFI_DEVICE_ERROR;
  }

  if (PerCpu) {
    return ((mHoldReleased == 1) && (Busy == 0)) ? EFI_SUCCESS : EFI_DEVICE_ERROR;
  }

  return ((mHoldReleased == 0) && (Busy != 0)) ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}

EFI_STATUS
EFIAPI
FfaMultiCoreEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS              Status;
  EFI_FFA_PART_INFO_DESC  Sp;
  EFI_EVENT               Event;
  UINTN                   Count;
  UINTN                   Enabled;
  UINTN                   Index;

  Event = NULL;
  if (!IsFfaSupported ()) {
    Print (L"FF-A is not supported\n");
    Status = EFI_UNSUPPORTED;
    goto Done;
  }

  Status = gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&mMp);
  if (EFI_ERROR (Status)) {
    Print (L"MP Services: %r. Load ArmPsciMpServicesDxe.efi first\n", Status);
    goto Done;
  }

  // 下面以編號 0 為開機核心，1 以後為其他核心
  Status = mMp->GetNumberOfProcessors (mMp, &Count, &Enabled);
  if (!EFI_ERROR (Status)) {
    Status = mMp->WhoAmI (mMp, &Index);
  }

  if (EFI_ERROR (Status) || (Index != 0) || (Count != Enabled) || (Count < 2) || (Count > MAX_CPUS)) {
    Print (L"Unexpected CPUs: %r, %d of %d enabled, running on %d\n", Status, Enabled, Count, Index);
    Status = EFI_UNSUPPORTED;
    goto Done;
  }

  mCpuCount = (UINT32)Count;
  for (Index = 0; Index < SP_COUNT; Index++) {
    Status = ArmFfaLibGetPartitionInfo (&mSpGuid[Index], &Sp);
    if (EFI_ERROR (Status)) {
      Print (L"ArmFfaLibGetPartitionInfo: %r\n", Status);
      goto Done;
    }

    mSpId[Index] = Sp.PartitionId;
  }

  Status = gBS->CreateEvent (0, TPL_CALLBACK, NULL, NULL, &Event);
  if (EFI_ERROR (Status)) {
    goto Done;
  }

  Print (L"One CPU at a time, both partitions:\n");
  Status = mMp->StartupAllAPs (mMp, ExchangeOnce, TRUE, NULL, 0, NULL, NULL);
  if (!EFI_ERROR (Status)) {
    Status = CheckResults (1, SP_COUNT);
  }

  if (EFI_ERROR (Status)) {
    Print (L"One CPU at a time: %r\n", Status);
    goto Done;
  }

  Print (L"All %d CPUs at once, partition 0x%04x:\n", Count, mSpId[0]);
  Status = mMp->StartupAllAPs (mMp, ExchangeMany, FALSE, Event, 0, NULL, NULL);
  if (!EFI_ERROR (Status)) {
    ExchangeMany (NULL);
    gBS->WaitForEvent (1, &Event, &Index);
    Status = CheckResults (0, ITERATIONS);
  }

  if (EFI_ERROR (Status)) {
    Print (L"All CPUs at once: %r\n", Status);
    goto Done;
  }

  Print (L"One CPU held inside a partition, released from another:\n");
  Status = CheckHold (Event, mSpId[0], TRUE);
  if (!EFI_ERROR (Status)) {
    Status = CheckHold (Event, mSpId[1], FALSE);
  }

Done:
  if (Event != NULL) {
    gBS->CloseEvent (Event);
  }

  Print (EFI_ERROR (Status) ? L"FFA_MULTI_CORE_FAIL\n" : L"FFA_MULTI_CORE_PASS\n");
  return Status;
}
