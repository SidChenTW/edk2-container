/** @file
  FF-A direct message 2（FFA_MSG_SEND_DIRECT_REQ2，FF-A 1.2）範例：用 UUID 指定服務，一次傳送 14 個暫存器。

  接收端是 ffa/sp/ffa-test-sp.S 的 message2。

  SPDX-License-Identifier: MIT
**/

#include <Uefi.h>
#include <IndustryStandard/ArmFfaPartInfo.h>
#include <IndustryStandard/ArmFfaSvc.h>
#include <Library/ArmFfaLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiLib.h>

#define PAYLOAD_COUNT  14                       // x4-x17，即 DIRECT_MSG_ARGS 的 Arg0-Arg13
#define PATTERN        0x1122334455667700

// 與 ffa-test-sp.dts 的 uuid 相同
STATIC EFI_GUID  mSpGuid = {
  0xa212a92e, 0x212f, 0x44d5, { 0xae, 0x91, 0x1e, 0x17, 0x1d, 0x97, 0xb8, 0xd5 }
};

// Secure Partition 沒有提供的服務，只有最後一個 byte 不同
STATIC EFI_GUID  mUnknownGuid = {
  0xa212a92e, 0x212f, 0x44d5, { 0xae, 0x91, 0x1e, 0x17, 0x1d, 0x97, 0xb8, 0xd6 }
};

EFI_STATUS
EFIAPI
FfaDirectMsg2Entry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS              Status;
  EFI_FFA_PART_INFO_DESC  Sp;
  DIRECT_MSG_ARGS         Msg;
  UINTN                   *Payload;
  UINTN                   Index;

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

  // Secure Partition 可以只支援原本的 direct message，所以先確認
  if ((Sp.PartitionProps & FFA_PART_PROP_RECV_DIRECT_REQ2) == 0) {
    Print (L"Partition 0x%04x does not receive direct message 2\n", Sp.PartitionId);
    Status = EFI_UNSUPPORTED;
    goto Done;
  }

  // 每個暫存器放不同的值，才能發現順序錯誤或遺失
  ZeroMem (&Msg, sizeof (Msg));
  Payload = (UINTN *)((UINT8 *)&Msg + OFFSET_OF (DIRECT_MSG_ARGS, Arg0));
  for (Index = 0; Index < PAYLOAD_COUNT; Index++) {
    Payload[Index] = PATTERN + Index;
  }

  Status = ArmFfaLibMsgSendDirectReq2 (Sp.PartitionId, &mSpGuid, &Msg);
  if (EFI_ERROR (Status)) {
    Print (L"ArmFfaLibMsgSendDirectReq2: %r\n", Status);
    goto Done;
  }

  Print (L"Direct message 2 reply: x4=0x%lx ... x17=0x%lx\n", Msg.Arg0, Msg.Arg13);
  for (Index = 0; Index < PAYLOAD_COUNT; Index++) {
    if (Payload[Index] != ~(UINTN)(PATTERN + Index)) {
      Print (L"Unexpected data in x%d: 0x%lx\n", Index + 4, Payload[Index]);
      Status = EFI_DEVICE_ERROR;
      goto Done;
    }
  }

  // 訊息仍會送達，由 Secure Partition 比對 UUID 後在 x4 回報不支援
  // Arg0 不能是 0：反相後等於 NOT_SUPPORTED（-1），會分不出 UUID 有沒有被檢查
  ZeroMem (&Msg, sizeof (Msg));
  Msg.Arg0 = PATTERN;
  Status   = ArmFfaLibMsgSendDirectReq2 (Sp.PartitionId, &mUnknownGuid, &Msg);
  if (EFI_ERROR (Status)) {
    Print (L"ArmFfaLibMsgSendDirectReq2: %r\n", Status);
    goto Done;
  }

  Print (L"Unknown service reply: x4=%ld\n", (INT64)Msg.Arg0);
  if ((INT64)Msg.Arg0 != ARM_FFA_RET_NOT_SUPPORTED) {
    Status = EFI_DEVICE_ERROR;
  }

Done:
  Print (EFI_ERROR (Status) ? L"FFA_DIRECT_MSG2_FAIL\n" : L"FFA_DIRECT_MSG2_PASS\n");
  return Status;
}
