/** @file
  測試用 MM driver，在 StandaloneMM（S-EL0 的 Secure Partition）內執行：把收到的資料反相後送回。

  SPDX-License-Identifier: MIT
**/

#include <PiMm.h>
#include <Library/MmServicesTableLib.h>

#include "FfaStmmTest.h"

STATIC EFI_GUID  mTestGuid = FFA_STMM_TEST_GUID;
STATIC UINT64    mCount;

/**
  處理 HeaderGuid 為 FFA_STMM_TEST_GUID 的請求。

  CommBuffer 是 StandaloneMmCpu 複製到安全世界的副本，處理期間 UEFI 改不到；處理完才複製回共用緩衝區。
**/
STATIC
EFI_STATUS
EFIAPI
TestHandler (
  IN     EFI_HANDLE  DispatchHandle,
  IN     CONST VOID  *Context         OPTIONAL,
  IN OUT VOID        *CommBuffer      OPTIONAL,
  IN OUT UINTN       *CommBufferSize  OPTIONAL
  )
{
  FFA_STMM_TEST_MESSAGE  *Message;
  UINTN                  Index;

  // 長度由非安全世界提供，使用前要先檢查
  if ((CommBuffer == NULL) || (CommBufferSize == NULL) || (*CommBufferSize < sizeof (*Message))) {
    return EFI_SUCCESS;
  }

  Message        = CommBuffer;
  Message->Count = ++mCount;
  for (Index = 0; Index < *CommBufferSize - sizeof (*Message); Index++) {
    Message->Data[Index] = (UINT8) ~Message->Data[Index];
  }

  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
FfaStmmTestMmEntry (
  IN EFI_HANDLE           ImageHandle,
  IN EFI_MM_SYSTEM_TABLE  *MmSystemTable
  )
{
  EFI_HANDLE  Handle;

  Handle = NULL;
  return gMmst->MmiHandlerRegister (TestHandler, &mTestGuid, &Handle);
}
