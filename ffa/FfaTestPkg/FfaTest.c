/** @file
  從 UEFI 驗證 FF-A：查版本、找到測試用 Secure Partition、收發 direct message。

  直接用 ArmSmcLib 發 SMC，而不用 EDK2 的 ArmFfaLib：ArmFfaLib 需要韌體內的 dynamic PCD，
  並會登記 ExitBootServices callback，不適合執行完就卸載的獨立應用程式。

  SPDX-License-Identifier: MIT
**/

#include <Uefi.h>
#include <IndustryStandard/ArmFfaPartInfo.h>
#include <IndustryStandard/ArmFfaSvc.h>
#include <Library/ArmSmcLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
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

  ZeroMem (&Args, sizeof (Args));
  Args.Arg0 = ARM_FID_FFA_RXTX_MAP;
  Args.Arg1 = (UINTN)(RxTx + SIZE_4KB);
  Args.Arg2 = (UINTN)RxTx;
  Args.Arg3 = 1;
  if (!FfaCall (&Args)) {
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
  ZeroMem (&Args, sizeof (Args));
  Args.Arg0 = ARM_FID_FFA_RXTX_UNMAP;
  return FfaCall (&Args) && Found;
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
  BOOLEAN       Found;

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

  Found = FindPartition (RxTx, &SpId);
  FreePages (RxTx, 2);
  if (!Found) {
    Print (L"Test secure partition not found\n");
    goto Fail;
  }

  Print (L"Secure partition: 0x%04x\n", SpId);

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
