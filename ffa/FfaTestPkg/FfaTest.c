/** @file
  從 UEFI 驗證 FF-A：查版本、找到測試用 Secure Partition、收發 direct message。

  直接用 ArmSmcLib 發 SMC，不經過 ArmFfaLib（用 ArmFfaLib 的版本是 FfaLibTest.c）。
  RX/TX buffer 每個系統只能登記一組，已由韌體內的 ArmFfaLib 使用，所以這裡只用不需要 buffer 的呼叫。

  SPDX-License-Identifier: MIT
**/

#include <Uefi.h>
#include <IndustryStandard/ArmFfaPartInfo.h>
#include <IndustryStandard/ArmFfaSvc.h>
#include <Library/ArmSmcLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiLib.h>

// a212a92e-212f-44d5-ae91-1e171d97b8d5，與 ffa-test-sp.dts 的 uuid 相同
STATIC CONST UINT32  mSpUuid[4] = { 0x2ea912a2, 0xd5442f21, 0x171e91ae, 0xd5b8971d };

// 與 ffa-test-sp.dts 的 id 相同
#define SP_ID  0x8001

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

EFI_STATUS
EFIAPI
UefiMain (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  ARM_SMC_ARGS  Args;
  UINT16        MyId;

  // 本程式不使用 ArmFfaLib，所以能確認它已由韌體內常駐的 driver 初始化。
  // 否則第一個使用它的應用程式卸載後，ExitBootServices callback 會指向已釋放的記憶體
  if (!PcdGetBool (PcdFfaExitBootEventRegistered)) {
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

  // 只查數量，不需要 RX buffer
  ZeroMem (&Args, sizeof (Args));
  Args.Arg0 = ARM_FID_FFA_PARTITION_INFO_GET;
  Args.Arg1 = mSpUuid[0];
  Args.Arg2 = mSpUuid[1];
  Args.Arg3 = mSpUuid[2];
  Args.Arg4 = mSpUuid[3];
  Args.Arg5 = FFA_PART_INFO_FLAG_TYPE_COUNT;
  if (!FfaCall (&Args)) {
    goto Fail;
  }

  Print (L"Secure partitions with the test UUID: %d\n", Args.Arg2);
  if (Args.Arg2 != 1) {
    goto Fail;
  }

  ZeroMem (&Args, sizeof (Args));
  Args.Arg0 = ARM_FID_FFA_MSG_SEND_DIRECT_REQ;
  Args.Arg1 = PACK_PARTITION_ID_INFO (MyId, SP_ID);
  Args.Arg3 = 0x1122334455667788;
  Args.Arg4 = 0xA5A5;
  if (!FfaCall (&Args)) {
    goto Fail;
  }

  // 轉成 UINT32：secure partition ID 的 bit 15 為 1，巨集的結果是負的 int，直接比較會被 sign-extend
  // Secure Partition 會把 x3 反相、x4 原樣送回；只有訊息真的被它處理過才會符合
  Print (L"Direct message reply: x3=0x%lx x4=0x%lx\n", Args.Arg3, Args.Arg4);
  if ((Args.Arg0 != ARM_FID_FFA_MSG_SEND_DIRECT_RESP) ||
      (Args.Arg1 != (UINT32)PACK_PARTITION_ID_INFO (SP_ID, MyId)) ||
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
