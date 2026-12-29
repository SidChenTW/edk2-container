/** @file
  從 UEFI 驗證 FF-A：查版本、找到測試用 Secure Partition、確認不能冒充別人傳訊息、收發 direct message。

  直接用 ArmSmcLib 發 SMC，不經過 ArmFfaLib（用 ArmFfaLib 的版本是 FfaLibTest.c）。
  每個系統只能登記一組 RX/TX buffer，開機後已由韌體內的 ArmFfaLib 登記，所以測試期間先換成自己的，結束前換回。

  SPDX-License-Identifier: MIT
**/

#include <Uefi.h>
#include <IndustryStandard/ArmFfaPartInfo.h>
#include <IndustryStandard/ArmFfaSvc.h>
#include <Library/ArmSmcLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiLib.h>

// a212a92e-212f-44d5-ae91-1e171d97b8d5，與 ffa-test-sp.dts 的 uuid 相同
STATIC CONST UINT32  mSpUuid[4] = { 0x2ea912a2, 0xd5442f21, 0x171e91ae, 0xd5b8971d };

/**
  發出 FF-A 呼叫。

  @param[in,out] Args  輸入與輸出的暫存器

  @retval TRUE   成功
  @retval FALSE  回傳 FFA_ERROR 或 NOT_SUPPORTED
**/
STATIC
BOOLEAN
FfaCall (
  IN OUT ARM_SMC_ARGS  *Args
  )
{
  UINT32  Fid;

  Fid = (UINT32)Args->Arg0;
  ArmCallSmc (Args);

  if (((UINT32)Args->Arg0 == ARM_FID_FFA_ERROR) || ((INT32)Args->Arg0 == ARM_FFA_RET_NOT_SUPPORTED)) {
    Print (L"FF-A call 0x%08x failed: x0=0x%lx x2=%d\n", Fid, Args->Arg0, (INT32)Args->Arg2);
    return FALSE;
  }

  return TRUE;
}

/**
  登記 RX/TX buffer，各一個 4 KB 頁面。

  @param[in] Tx  TX buffer 的位址
  @param[in] Rx  RX buffer 的位址

  @retval TRUE   成功
  @retval FALSE  呼叫失敗
**/
STATIC
BOOLEAN
MapRxTx (
  IN UINT64  Tx,
  IN UINT64  Rx
  )
{
  ARM_SMC_ARGS  Args;

  ZeroMem (&Args, sizeof (Args));
  Args.Arg0 = ARM_FID_FFA_RXTX_MAP;
  Args.Arg1 = Tx;
  Args.Arg2 = Rx;
  Args.Arg3 = 1;
  return FfaCall (&Args);
}

/**
  解除目前登記的 RX/TX buffer。

  @retval TRUE   成功
  @retval FALSE  呼叫失敗
**/
STATIC
BOOLEAN
UnmapRxTx (
  VOID
  )
{
  ARM_SMC_ARGS  Args;

  ZeroMem (&Args, sizeof (Args));
  Args.Arg0 = ARM_FID_FFA_RXTX_UNMAP;
  return FfaCall (&Args);
}

/**
  用 FFA_PARTITION_INFO_GET 以 UUID 找出測試用 Secure Partition。

  @param[in]  RxTx         兩個連續的 4 KB 頁面，第一頁為 RX，第二頁為 TX
  @param[out] PartitionId  找到的 partition ID

  @retval TRUE   剛好找到一個
  @retval FALSE  呼叫失敗或數量不符
**/
STATIC
BOOLEAN
FindPartition (
  IN  UINT8   *RxTx,
  OUT UINT16  *PartitionId
  )
{
  ARM_SMC_ARGS  Args;
  BOOLEAN       Found;

  if (!MapRxTx ((UINTN)(RxTx + SIZE_4KB), (UINTN)RxTx)) {
    return FALSE;
  }

  ZeroMem (&Args, sizeof (Args));
  Args.Arg0 = ARM_FID_FFA_PARTITION_INFO_GET;
  Args.Arg1 = mSpUuid[0];
  Args.Arg2 = mSpUuid[1];
  Args.Arg3 = mSpUuid[2];
  Args.Arg4 = mSpUuid[3];
  Found     = FfaCall (&Args);
  if (Found) {
    Found        = (Args.Arg2 == 1);
    *PartitionId = ((EFI_FFA_PART_INFO_DESC *)RxTx)->PartitionId;

    ZeroMem (&Args, sizeof (Args));
    Args.Arg0 = ARM_FID_FFA_RX_RELEASE;
    Found     = FfaCall (&Args) && Found;
  }

  // 韌體仍持有這兩頁時不能釋放，所以一定要解除對應
  return UnmapRxTx () && Found;
}

/**
  確認非安全世界不能冒充 Secure Partition 傳送 direct message。

  Secure Partition 靠傳送端 ID 判斷是誰在要求服務。若 UEFI 或作業系統能填別人的 ID，就能取得只給那個 partition 的服務。
  ArmFfaLib 會自動填入正確的 ID，所以只有直接發 SMC 才能測。

  @param[in] SpId  收件的 Secure Partition

  @retval TRUE   被拒絕
  @retval FALSE  沒有被拒絕，或失敗的原因不符
**/
STATIC
BOOLEAN
CheckSpoofedSender (
  IN UINT16  SpId
  )
{
  ARM_SMC_ARGS  Args;
  UINT16        FakeId;

  // Hafnium 依序編號，下一個是另一個實際存在的 Secure Partition（ffa-test-sp2）
  FakeId = SpId + 1;

  ZeroMem (&Args, sizeof (Args));
  Args.Arg0 = ARM_FID_FFA_MSG_SEND_DIRECT_REQ;
  Args.Arg1 = (UINT32)PACK_PARTITION_ID_INFO (FakeId, SpId);
  Args.Arg3 = 0x1122334455667788;
  Args.Arg4 = 0xA5A5;
  ArmCallSmc (&Args);

  Print (L"Message pretending to be 0x%04x: x0=0x%lx x2=%d\n", FakeId, Args.Arg0, (INT32)Args.Arg2);
  return ((UINT32)Args.Arg0 == ARM_FID_FFA_ERROR) && ((INT32)Args.Arg2 == ARM_FFA_RET_INVALID_PARAMETERS);
}

EFI_STATUS
EFIAPI
UefiMain (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  ARM_SMC_ARGS  Args;
  UINT8         *RxTx;
  UINT16        MyId;
  UINT16        SpId;
  UINT64        FwTx;
  UINT64        FwRx;
  BOOLEAN       Found;

  // 本程式不使用 ArmFfaLib，所以能確認它已由韌體內常駐的 driver 初始化。
  // 否則第一個使用它的應用程式卸載後，ExitBootServices callback 會指向已釋放的記憶體
  FwTx = PcdGet64 (PcdFfaTxBuffer);
  FwRx = PcdGet64 (PcdFfaRxBuffer);
  if ((FwTx == 0) || (FwRx == 0)) {
    Print (L"ArmFfaLib is not initialized by the firmware\n");
    goto Fail;
  }

  ZeroMem (&Args, sizeof (Args));
  Args.Arg0 = ARM_FID_FFA_VERSION;
  Args.Arg1 = ARM_FFA_CREATE_VERSION (1, 1);
  if (!FfaCall (&Args)) {
    goto Fail;
  }

  Print (
    L"FF-A version: %d.%d\n",
    ARM_FFA_MAJOR_VERSION_GET (Args.Arg0),
    ARM_FFA_MINOR_VERSION_GET (Args.Arg0)
    );

  ZeroMem (&Args, sizeof (Args));
  Args.Arg0 = ARM_FID_FFA_ID_GET;
  if (!FfaCall (&Args)) {
    goto Fail;
  }

  MyId = (UINT16)Args.Arg2;

  RxTx = AllocatePages (2);
  if (RxTx == NULL) {
    Print (L"Out of memory\n");
    goto Fail;
  }

  // 換成自己的 buffer 來測試，再換回韌體的，讓 ArmFfaLib 之後仍能使用
  Found = UnmapRxTx ();
  if (Found) {
    Found = FindPartition (RxTx, &SpId);
    Found = MapRxTx (FwTx, FwRx) && Found;
  }

  FreePages (RxTx, 2);
  if (!Found) {
    Print (L"Test secure partition not found\n");
    goto Fail;
  }

  Print (L"Secure partition: 0x%04x\n", SpId);

  // 接著用正確的 ID 傳相同的內容會成功，證明這裡被拒絕是因為傳送端 ID
  if (!CheckSpoofedSender (SpId)) {
    Print (L"Spoofed sender was not refused\n");
    goto Fail;
  }

  ZeroMem (&Args, sizeof (Args));
  Args.Arg0 = ARM_FID_FFA_MSG_SEND_DIRECT_REQ;
  Args.Arg1 = PACK_PARTITION_ID_INFO (MyId, SpId);
  Args.Arg3 = 0x1122334455667788;
  Args.Arg4 = 0xA5A5;
  if (!FfaCall (&Args)) {
    goto Fail;
  }

  // 轉成 UINT32：secure partition ID 的 bit 15 為 1，巨集的結果是負的 int，直接比較會被 sign-extend
  // Secure Partition 會把 x3 反相、x4 原樣送回；只有訊息真的被它處理過才會符合
  Print (L"Direct message reply: x3=0x%lx x4=0x%lx\n", Args.Arg3, Args.Arg4);
  if ((Args.Arg0 != ARM_FID_FFA_MSG_SEND_DIRECT_RESP) ||
      (Args.Arg1 != (UINT32)PACK_PARTITION_ID_INFO (SpId, MyId)) ||
      (Args.Arg3 != ~(UINTN)0x1122334455667788) ||
      (Args.Arg4 != 0xA5A5))
  {
    goto Fail;
  }

  Print (L"FFA_TEST_PASS\n");
  return EFI_SUCCESS;

Fail:
  Print (L"FFA_TEST_FAIL\n");
  return EFI_DEVICE_ERROR;
}
