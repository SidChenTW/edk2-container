/** @file
  用 EDK2 的 ArmFfaLib 驗證 FF-A：查版本、用 UUID 找到測試用 Secure Partition、收發 direct message。

  同一份原始碼編成應用程式（FfaLibTest.efi）與 DXE driver（FfaLibTestDxe.efi）。

  SPDX-License-Identifier: MIT
**/

#include <Uefi.h>
#include <IndustryStandard/ArmFfaPartInfo.h>
#include <IndustryStandard/ArmFfaSvc.h>
#include <Library/ArmFfaLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiLib.h>

// 與 ffa-test-sp.dts 的 uuid 相同
STATIC EFI_GUID  mSpGuid = {
  0xa212a92e, 0x212f, 0x44d5, { 0xae, 0x91, 0x1e, 0x17, 0x1d, 0x97, 0xb8, 0xd5 }
};

EFI_STATUS
EFIAPI
FfaLibTestEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS              Status;
  UINT32                  Version;
  EFI_FFA_PART_INFO_DESC  Sp;
  DIRECT_MSG_ARGS         Msg;

  // 沒有 FF-A 時 ArmFfaLib 仍會載入成功，所以要先確認
  if (!IsFfaSupported ()) {
    Print (L"ArmFfaLib: FF-A is not supported\n");
    Status = EFI_UNSUPPORTED;
    goto Done;
  }

  Status = ArmFfaLibGetVersion (ARM_FFA_CREATE_VERSION (1, 1), &Version);
  if (EFI_ERROR (Status)) {
    Print (L"ArmFfaLibGetVersion: %r\n", Status);
    goto Done;
  }

  Print (
    L"FF-A version: %d.%d\n",
    ARM_FFA_MAJOR_VERSION_GET (Version),
    ARM_FFA_MINOR_VERSION_GET (Version)
    );

  // EL3 SPMC 不支援 FFA_PARTITION_INFO_GET_REGS，所以結果來自共用的 RX buffer
  Status = ArmFfaLibGetPartitionInfo (&mSpGuid, &Sp);
  if (EFI_ERROR (Status)) {
    Print (L"ArmFfaLibGetPartitionInfo: %r\n", Status);
    goto Done;
  }

  Print (L"Secure partition: 0x%04x\n", Sp.PartitionId);

  ZeroMem (&Msg, sizeof (Msg));
  Msg.Arg0 = 0x1122334455667788;
  Msg.Arg1 = 0xA5A5;
  Status   = ArmFfaLibMsgSendDirectReq (Sp.PartitionId, 0, &Msg);
  if (EFI_ERROR (Status)) {
    Print (L"ArmFfaLibMsgSendDirectReq: %r\n", Status);
    goto Done;
  }

  // Secure Partition 會把 x3（Arg0）反相、x4（Arg1）原樣送回；只有訊息真的被它處理過才會符合
  Print (L"Direct message reply: x3=0x%lx x4=0x%lx\n", Msg.Arg0, Msg.Arg1);
  if ((Msg.Arg0 != ~(UINTN)0x1122334455667788) || (Msg.Arg1 != 0xA5A5)) {
    Status = EFI_DEVICE_ERROR;
  }

Done:
  Print (L"%a: %a\n", gEfiCallerBaseName, EFI_ERROR (Status) ? "FFA_LIB_TEST_FAIL" : "FFA_LIB_TEST_PASS");
  return Status;
}
