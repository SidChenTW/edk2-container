/** @file
  驗證 UEFI 變數由 StandaloneMM 處理，並存放在只有它能存取的 flash。

  1. 重開機後，非揮發變數保留、揮發變數消失。每次執行會把計數加一，所以要開機兩次才能確認。
  2. 用 UEFI 的變數服務寫入、讀取、列舉、刪除。
  3. 不經過 UEFI 的變數服務，直接問 StandaloneMM：能讀到同一個變數；不合法的寫入也會被拒絕。
  4. 寫入的總量超過儲存區的容量，StandaloneMM 要能回收空間，而且其他變數不受影響。
  5. UEFI 直接讀寫 flash 會被硬體擋下。

  SPDX-License-Identifier: MIT
**/

#include <PiDxe.h>
#include <Guid/GlobalVariable.h>
#include <Guid/SmmVariableCommon.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/Cpu.h>
#include <Protocol/DebugSupport.h>
#include <Protocol/MmCommunication2.h>
#include <Protocol/SmmVariable.h>

#define VOLATILE_ATTRIBUTES  EFI_VARIABLE_BOOTSERVICE_ACCESS
#define NV_ATTRIBUTES        (EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS)

// 與 FfaTestStmm.dsc 的 PcdFlashNvStorage* 相同
#define FLASH_BASE        0x03f40000
#define FLASH_SIZE        0xc0000
#define FLASH_STORE_SIZE  0x40000

#define LARGE_SIZE  0x1800                      // 小於 PcdMaxVariableSize

// ESR_EL2 的欄位
#define ESR_EC(Esr)              (((Esr) >> 26) & 0x3F)
#define ESR_EC_DATA_ABORT        0x25           // 發生在目前 EL 的 data abort
#define ESR_WNR                  BIT6           // 1 為寫入，0 為讀取
#define ESR_DFSC(Esr)            ((Esr) & 0x3F)
#define ESR_DFSC_EXTERNAL_ABORT  0x10           // 頁表允許，但匯流排回報錯誤

STATIC EFI_GUID  mTestGuid = {
  0x2b7e4f91, 0x60d3, 0x4c8a, { 0xa5, 0x1e, 0x93, 0x0d, 0x7c, 0x42, 0xb8, 0x6f }
};

STATIC volatile UINT64  mEsr;
STATIC volatile UINT64  mFar;

/**
  讀取變數，並確認內容與屬性。

  @retval EFI_SUCCESS  相同
  @retval Others       失敗
**/
STATIC
EFI_STATUS
CheckVariable (
  IN CHAR16  *Name,
  IN UINT32  Attributes,
  IN UINT64  Expected
  )
{
  EFI_STATUS  Status;
  UINT32      ActualAttributes;
  UINT64      Value;
  UINTN       Size;

  Size   = sizeof (Value);
  Status = gRT->GetVariable (Name, &mTestGuid, &ActualAttributes, &Size, &Value);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return ((Size == sizeof (Value)) && (Value == Expected) && (ActualAttributes == Attributes)) ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}

/**
  確認上次開機留下的狀態，再把計數加一。

  @param[out] Boots  寫入的計數

  @retval EFI_SUCCESS  成功
  @retval Others       失敗
**/
STATIC
EFI_STATUS
CheckPersistence (
  OUT UINT64  *Boots
  )
{
  EFI_STATUS  Status;
  UINTN       Size;

  *Boots = 0;
  Size   = sizeof (*Boots);
  Status = gRT->GetVariable (L"FfaTestBoots", &mTestGuid, NULL, &Size, Boots);
  if (EFI_ERROR (Status) && (Status != EFI_NOT_FOUND)) {
    Print (L"Reading FfaTestBoots: %r\n", Status);
    return Status;
  }

  Print (L"Previous runs recorded in the variable: %ld\n", *Boots);

  Size   = 0;
  Status = gRT->GetVariable (L"FfaTestVolatile", &mTestGuid, NULL, &Size, NULL);
  if (Status != EFI_NOT_FOUND) {
    Print (L"A volatile variable is still there: %r. Reset before running this test again\n", Status);
    return EFI_DEVICE_ERROR;
  }

  *Boots += 1;
  Status  = gRT->SetVariable (L"FfaTestBoots", &mTestGuid, NV_ATTRIBUTES, sizeof (*Boots), Boots);
  if (!EFI_ERROR (Status)) {
    Status = gRT->SetVariable (L"FfaTestVolatile", &mTestGuid, VOLATILE_ATTRIBUTES, sizeof (*Boots), Boots);
  }

  if (EFI_ERROR (Status)) {
    Print (L"Writing the variables: %r\n", Status);
  }

  return Status;
}

/**
  確認變數服務的基本行為。

  @retval EFI_SUCCESS  成功
  @retval Others       失敗
**/
STATIC
EFI_STATUS
CheckServices (
  VOID
  )
{
  EFI_STATUS  Status;
  UINT64      Value;
  CHAR16      Name[128];
  EFI_GUID    Guid;
  UINTN       Size;
  UINTN       Found;

  // 寫入兩次，確認讀到的是新值
  for (Value = 1; Value <= 2; Value++) {
    Status = gRT->SetVariable (L"FfaTestValue", &mTestGuid, NV_ATTRIBUTES, sizeof (Value), &Value);
    if (!EFI_ERROR (Status)) {
      Status = CheckVariable (L"FfaTestValue", NV_ATTRIBUTES, Value);
    }

    if (EFI_ERROR (Status)) {
      Print (L"Write %ld and read back: %r\n", Value, Status);
      return Status;
    }
  }

  // 列舉時每個變數只能出現一次，舊值不能再出現
  Found   = 0;
  Name[0] = L'\0';
  while (TRUE) {
    Size   = sizeof (Name);
    Status = gRT->GetNextVariableName (&Size, Name, &Guid);
    if (EFI_ERROR (Status)) {
      break;
    }

    if (CompareGuid (&Guid, &mTestGuid) && (StrCmp (Name, L"FfaTestValue") == 0)) {
      Found++;
    }
  }

  if ((Status != EFI_NOT_FOUND) || (Found != 1)) {
    Print (L"Enumeration ended with %r and found the variable %d times\n", Status, Found);
    return EFI_DEVICE_ERROR;
  }

  Status = gRT->SetVariable (L"FfaTestValue", &mTestGuid, 0, 0, NULL);
  if (EFI_ERROR (Status) || (CheckVariable (L"FfaTestValue", NV_ATTRIBUTES, Value) != EFI_NOT_FOUND)) {
    Print (L"Delete: %r\n", Status);
    return EFI_DEVICE_ERROR;
  }

  return EFI_SUCCESS;
}

/**
  不經過 UEFI 的變數服務，直接請 StandaloneMM 讀寫變數。

  @param[in]     Function    SMM_VARIABLE_FUNCTION_GET_VARIABLE 或 SMM_VARIABLE_FUNCTION_SET_VARIABLE
  @param[in]     Name        變數名稱
  @param[in]     Guid        變數的 GUID
  @param[in]     Attributes  寫入時的屬性
  @param[in]     DataSize    資料長度
  @param[in,out] Data        資料

  @return StandaloneMM 的結果
**/
STATIC
EFI_STATUS
AccessDirectly (
  IN     UINTN     Function,
  IN     CHAR16    *Name,
  IN     EFI_GUID  *Guid,
  IN     UINT32    Attributes,
  IN     UINTN     DataSize,
  IN OUT VOID      *Data
  )
{
  EFI_STATUS                                Status;
  EFI_MM_COMMUNICATION2_PROTOCOL            *MmCommunication;
  EFI_MM_COMMUNICATE_HEADER                 *Header;
  SMM_VARIABLE_COMMUNICATE_HEADER           *Request;
  SMM_VARIABLE_COMMUNICATE_ACCESS_VARIABLE  *Access;
  UINTN                                     Size;

  Status = gBS->LocateProtocol (&gEfiMmCommunication2ProtocolGuid, NULL, (VOID **)&MmCommunication);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Size   = SMM_COMMUNICATE_HEADER_SIZE + SMM_VARIABLE_COMMUNICATE_HEADER_SIZE + OFFSET_OF (SMM_VARIABLE_COMMUNICATE_ACCESS_VARIABLE, Name) + StrSize (Name) + DataSize;
  Header = AllocateZeroPool (Size);
  if (Header == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  CopyGuid (&Header->HeaderGuid, &gEfiSmmVariableProtocolGuid);
  Header->MessageLength = Size - SMM_COMMUNICATE_HEADER_SIZE;
  Request               = (SMM_VARIABLE_COMMUNICATE_HEADER *)Header->Data;
  Request->Function     = Function;
  Access                = (SMM_VARIABLE_COMMUNICATE_ACCESS_VARIABLE *)Request->Data;
  CopyGuid (&Access->Guid, Guid);
  Access->Attributes = Attributes;
  Access->DataSize   = DataSize;
  Access->NameSize   = StrSize (Name);
  CopyMem (Access->Name, Name, Access->NameSize);
  if (Function == SMM_VARIABLE_FUNCTION_SET_VARIABLE) {
    CopyMem ((UINT8 *)Access->Name + Access->NameSize, Data, DataSize);
  }

  Status = MmCommunication->Communicate (MmCommunication, Header, Header, &Size);
  if (!EFI_ERROR (Status)) {
    Status = Request->ReturnStatus;
  }

  if (!EFI_ERROR (Status) && (Function == SMM_VARIABLE_FUNCTION_GET_VARIABLE)) {
    if (Access->DataSize == DataSize) {
      CopyMem (Data, (UINT8 *)Access->Name + Access->NameSize, DataSize);
    } else {
      Status = EFI_BAD_BUFFER_SIZE;
    }
  }

  FreePool (Header);
  return Status;
}

/**
  確認變數真的在 StandaloneMM，而且由它檢查請求。

  @param[in] Boots  FfaTestBoots 的值

  @retval EFI_SUCCESS  成功
  @retval Others       失敗
**/
STATIC
EFI_STATUS
CheckStandaloneMm (
  IN UINT64  Boots
  )
{
  EFI_STATUS  Status;
  UINT64      Value;
  UINT8       Bad[3];
  UINTN       Size;

  Value  = 0;
  Status = AccessDirectly (SMM_VARIABLE_FUNCTION_GET_VARIABLE, L"FfaTestBoots", &mTestGuid, 0, sizeof (Value), &Value);
  Print (L"StandaloneMM returns FfaTestBoots: %r, %ld\n", Status, Value);
  if (EFI_ERROR (Status) || (Value != Boots)) {
    return EFI_DEVICE_ERROR;
  }

  // UEFI 規格規定 Timeout 是 2 個 byte。非安全世界的程式能略過 UEFI 直接發請求，所以檢查必須在 StandaloneMM 進行
  SetMem (Bad, sizeof (Bad), 0xff);
  Status = AccessDirectly (
             SMM_VARIABLE_FUNCTION_SET_VARIABLE,
             EFI_TIME_OUT_VARIABLE_NAME,
             &gEfiGlobalVariableGuid,
             NV_ATTRIBUTES | EFI_VARIABLE_RUNTIME_ACCESS,
             sizeof (Bad),
             Bad
             );
  Print (L"StandaloneMM rejects a malformed Timeout: %r\n", Status);
  if (Status != EFI_INVALID_PARAMETER) {
    return EFI_SECURITY_VIOLATION;
  }

  Size   = sizeof (Bad);
  Status = gRT->GetVariable (EFI_TIME_OUT_VARIABLE_NAME, &gEfiGlobalVariableGuid, NULL, &Size, Bad);
  return (!EFI_ERROR (Status) && (Size == sizeof (Bad))) ? EFI_SECURITY_VIOLATION : EFI_SUCCESS;
}

/**
  重複改寫一個變數，直到寫入量超過儲存區，確認 StandaloneMM 會回收舊資料佔用的空間。

  為什麼重要：回收時會抹除整個儲存區再寫回，其他變數也在裡面；而且需要的記憶體最多。

  @param[in] Boots  FfaTestBoots 的值

  @retval EFI_SUCCESS  成功
  @retval Others       失敗
**/
STATIC
EFI_STATUS
CheckReclaim (
  IN UINT64  Boots
  )
{
  EFI_STATUS  Status;
  UINT8       *Data;
  UINTN       Size;
  UINTN       Index;

  Data = AllocatePool (LARGE_SIZE);
  if (Data == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  for (Index = 0; Index <= FLASH_STORE_SIZE / LARGE_SIZE; Index++) {
    SetMem (Data, LARGE_SIZE, (UINT8)Index);
    Status = gRT->SetVariable (L"FfaTestLarge", &mTestGuid, NV_ATTRIBUTES, LARGE_SIZE, Data);
    if (EFI_ERROR (Status)) {
      Print (L"Write %d of a %d-byte variable: %r\n", Index, LARGE_SIZE, Status);
      goto Done;
    }
  }

  Size   = LARGE_SIZE;
  Status = gRT->GetVariable (L"FfaTestLarge", &mTestGuid, NULL, &Size, Data);
  if (!EFI_ERROR (Status) && ((Size != LARGE_SIZE) || (Data[0] != (UINT8)(Index - 1)) || (Data[LARGE_SIZE - 1] != (UINT8)(Index - 1)))) {
    Status = EFI_DEVICE_ERROR;
  }

  if (!EFI_ERROR (Status)) {
    Status = CheckVariable (L"FfaTestBoots", NV_ATTRIBUTES, Boots);
  }

  Print (L"Rewrote a %d-byte variable %d times: %r\n", LARGE_SIZE, Index, Status);

Done:
  gRT->SetVariable (L"FfaTestLarge", &mTestGuid, 0, 0, NULL);
  FreePool (Data);
  return Status;
}

/**
  記錄 data abort 的原因，並跳過造成它的指令。
**/
STATIC
VOID
EFIAPI
AbortHandler (
  IN CONST EFI_EXCEPTION_TYPE  InterruptType,
  IN CONST EFI_SYSTEM_CONTEXT  SystemContext
  )
{
  mEsr                                    = SystemContext.SystemContextAArch64->ESR;
  mFar                                    = SystemContext.SystemContextAArch64->FAR;
  SystemContext.SystemContextAArch64->ELR += 4;
}

/**
  確認 UEFI 不能直接讀寫存放變數的 flash。

  @retval EFI_SUCCESS  讀寫都被擋下
  @retval Others       失敗
**/
STATIC
EFI_STATUS
CheckFlashIsolation (
  VOID
  )
{
  EFI_STATUS             Status;
  EFI_CPU_ARCH_PROTOCOL  *Cpu;
  UINTN                  Write;

  Status = gBS->LocateProtocol (&gEfiCpuArchProtocolGuid, NULL, (VOID **)&Cpu);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  // 先在 UEFI 自己的頁表對應這段位址，被擋下時才能確定是硬體，而不是頁表沒有對應
  Status = gDS->AddMemorySpace (EfiGcdMemoryTypeMemoryMappedIo, FLASH_BASE, FLASH_SIZE, EFI_MEMORY_UC);
  if (!EFI_ERROR (Status)) {
    Status = gDS->SetMemorySpaceAttributes (FLASH_BASE, FLASH_SIZE, EFI_MEMORY_UC);
  }

  if (!EFI_ERROR (Status)) {
    Status = Cpu->RegisterInterruptHandler (Cpu, EXCEPT_AARCH64_SYNCHRONOUS_EXCEPTIONS, AbortHandler);
  }

  if (EFI_ERROR (Status)) {
    Print (L"Preparing to access the flash: %r\n", Status);
    return Status;
  }

  for (Write = 0; (Write < 2) && !EFI_ERROR (Status); Write++) {
    mEsr = 0;
    mFar = 0;
    if (Write != 0) {
      MmioWrite32 (FLASH_BASE, 0);
    } else {
      MmioRead32 (FLASH_BASE);
    }

    Print (L"UEFI %s flash 0x%x: ESR 0x%lx, FAR 0x%lx\n", (Write != 0) ? L"writes" : L"reads", FLASH_BASE, mEsr, mFar);
    if ((ESR_EC (mEsr) != ESR_EC_DATA_ABORT) ||
        (ESR_DFSC (mEsr) != ESR_DFSC_EXTERNAL_ABORT) ||
        (((mEsr & ESR_WNR) != 0) != (Write != 0)) ||
        (mFar != FLASH_BASE))
    {
      Status = EFI_SECURITY_VIOLATION;
    }
  }

  Cpu->RegisterInterruptHandler (Cpu, EXCEPT_AARCH64_SYNCHRONOUS_EXCEPTIONS, NULL);
  gDS->RemoveMemorySpace (FLASH_BASE, FLASH_SIZE);
  return Status;
}

EFI_STATUS
EFIAPI
FfaVariableTestEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  UINT64      Boots;

  Status = CheckPersistence (&Boots);
  if (!EFI_ERROR (Status)) {
    Status = CheckServices ();
  }

  if (!EFI_ERROR (Status)) {
    Status = CheckStandaloneMm (Boots);
  }

  if (!EFI_ERROR (Status)) {
    Status = CheckReclaim (Boots);
  }

  if (!EFI_ERROR (Status)) {
    Status = CheckFlashIsolation ();
  }

  // 前面的步驟都不能影響變數
  if (!EFI_ERROR (Status)) {
    Status = CheckVariable (L"FfaTestBoots", NV_ATTRIBUTES, Boots);
  }

  Print (EFI_ERROR (Status) ? L"FFA_VARIABLE_FAIL\n" : L"FFA_VARIABLE_PASS\n");
  return Status;
}
