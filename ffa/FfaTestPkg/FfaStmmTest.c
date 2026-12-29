/** @file
  StandaloneMM 範例：用 MM Communicate 送出請求，由 StandaloneMM 內的 FfaStmmTestMm 處理後回覆。

  執行前要先在 Shell 載入 ArmMmCommunication.efi，它提供 EFI_MM_COMMUNICATION2_PROTOCOL，並用 FF-A 通知 StandaloneMM。

  SPDX-License-Identifier: MIT
**/

#include <Uefi.h>
#include <PiDxe.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/MmCommunication2.h>

#include "FfaStmmTest.h"

#define HEADER_SIZE  OFFSET_OF (EFI_MM_COMMUNICATE_HEADER, Data)

STATIC EFI_GUID  mTestGuid = FFA_STMM_TEST_GUID;

// 沒有 MM driver 登記的服務，只有最後一個 byte 不同
#ifdef MDEPKG_NDEBUG
STATIC EFI_GUID  mUnknownGuid = {
  0x7d3a1c0e, 0x52b4, 0x4f0a, { 0x9b, 0x66, 0x0c, 0x4e, 0x8a, 0x21, 0xd7, 0x36 }
};
#endif

STATIC EFI_MM_COMMUNICATION2_PROTOCOL  *mMmCommunication;

/**
  送出 DataSize 個 byte，並確認回覆。

  @param[in]  Guid      服務的 GUID
  @param[in]  DataSize  資料長度
  @param[in]  Handled   TRUE：資料應該被反相；FALSE：沒有 driver 處理，資料應該不變
  @param[out] Count     driver 處理過的請求數，沒有被處理時為 0

  @retval EFI_SUCCESS  回覆符合預期
  @retval Others       失敗
**/
STATIC
EFI_STATUS
Request (
  IN  EFI_GUID  *Guid,
  IN  UINTN     DataSize,
  IN  BOOLEAN   Handled,
  OUT UINT64    *Count
  )
{
  EFI_STATUS                 Status;
  EFI_MM_COMMUNICATE_HEADER  *Header;
  FFA_STMM_TEST_MESSAGE      *Message;
  UINTN                      Size;
  UINTN                      Index;
  UINT8                      Expected;

  Size   = HEADER_SIZE + sizeof (*Message) + DataSize;
  Header = AllocateZeroPool (Size);
  if (Header == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  CopyGuid (&Header->HeaderGuid, Guid);
  Header->MessageLength = Size - HEADER_SIZE;
  Message               = (FFA_STMM_TEST_MESSAGE *)Header->Data;
  // 每個位置放不同的值，才能發現順序錯誤或遺失；乘 7 再加上高位，讓每一頁的內容也不同
  for (Index = 0; Index < DataSize; Index++) {
    Message->Data[Index] = (UINT8)(Index * 7 + (Index >> 8));
  }

  Status = mMmCommunication->Communicate (mMmCommunication, Header, Header, &Size);
  if (EFI_ERROR (Status)) {
    Print (L"Communicate (%d bytes): %r\n", DataSize, Status);
    goto Done;
  }

  for (Index = 0; Index < DataSize; Index++) {
    Expected = (UINT8)(Index * 7 + (Index >> 8));
    if (Handled) {
      Expected = (UINT8) ~Expected;
    }

    if (Message->Data[Index] != Expected) {
      Print (L"Unexpected data at %d: 0x%02x, expected 0x%02x\n", Index, Message->Data[Index], Expected);
      Status = EFI_DEVICE_ERROR;
      goto Done;
    }
  }

  *Count = Message->Count;

Done:
  FreePool (Header);
  return Status;
}

EFI_STATUS
EFIAPI
FfaStmmTestEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS                 Status;
  EFI_MM_COMMUNICATE_HEADER  Header;
  UINTN                      MaxSize;
  UINT64                     First;
  UINT64                     Second;

#ifdef MDEPKG_NDEBUG
  UINT64  Unknown;
#endif

  Status = gBS->LocateProtocol (&gEfiMmCommunication2ProtocolGuid, NULL, (VOID **)&mMmCommunication);
  if (EFI_ERROR (Status)) {
    Print (L"MM Communication protocol: %r. Run \"load fs0:ArmMmCommunication.efi\" first\n", Status);
    goto Done;
  }

  // 查詢共用緩衝區的大小：長度傳 0 會得到 EFI_BAD_BUFFER_SIZE 與可用的大小
  ZeroMem (&Header, sizeof (Header));
  CopyGuid (&Header.HeaderGuid, &mTestGuid);
  MaxSize = 0;
  Status  = mMmCommunication->Communicate (mMmCommunication, &Header, &Header, &MaxSize);
  if (Status != EFI_BAD_BUFFER_SIZE) {
    Print (L"Buffer size query: %r\n", Status);
    Status = EFI_DEVICE_ERROR;
    goto Done;
  }

  Print (L"MM buffer size: %d bytes\n", MaxSize);

  // 1. 少量資料
  Status = Request (&mTestGuid, 16, TRUE, &First);
  if (EFI_ERROR (Status)) {
    goto Done;
  }

  // 2. 用滿整個共用緩衝區，確認每一頁都是兩邊共用的同一塊記憶體
  Status = Request (&mTestGuid, MaxSize - HEADER_SIZE - sizeof (FFA_STMM_TEST_MESSAGE), TRUE, &Second);
  if (EFI_ERROR (Status)) {
    goto Done;
  }

  // 計數存在 StandaloneMM 自己的記憶體，兩次請求之間要保留
  Print (L"MM driver request count: %ld, %ld\n", First, Second);
  if ((First == 0) || (Second != First + 1)) {
    Print (L"The MM driver did not keep its state\n");
    Status = EFI_DEVICE_ERROR;
    goto Done;
  }

  // 3. 沒有 driver 登記的 GUID：資料不應該被處理。
  //    DEBUG 版的 StandaloneMM 遇到這種請求會 ASSERT 並停住（EDK2 的 Mmi.c），之後的呼叫都不會回來，所以只在 RELEASE 測
#ifdef MDEPKG_NDEBUG
  Status = Request (&mUnknownGuid, 16, FALSE, &Unknown);
  if (!EFI_ERROR (Status) && (Unknown != 0)) {
    Print (L"An unknown service was handled\n");
    Status = EFI_DEVICE_ERROR;
  }

#else
  Print (L"Unknown service: not tested in DEBUG builds, StandaloneMM would ASSERT\n");
#endif

Done:
  Print (EFI_ERROR (Status) ? L"FFA_STMM_FAIL\n" : L"FFA_STMM_PASS\n");
  return Status;
}
