/** @file
  StandaloneMM 內的 flash driver：讓 EDK2 的 FaultTolerantWrite 與 Variable driver 能讀寫存放 UEFI 變數的 flash。

  這段 flash 只有安全世界能存取，而且只對應給 StandaloneMM，見 ffa/sp/stmm.dts。
  EDK2 有這種 flash 的 DXE driver（OvmfPkg/VirtNorFlashDxe），但沒有能在 StandaloneMM 執行的；
  實際操作 flash 的部分直接使用 EDK2 的 VirtNorFlashDeviceLib。

  SPDX-License-Identifier: MIT
**/

#include <PiMm.h>
#include <Guid/SystemNvDataGuid.h>
#include <Guid/VariableFormat.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MmServicesTableLib.h>
#include <Library/PcdLib.h>
#include <Library/VirtNorFlashDeviceLib.h>
#include <Protocol/SmmFirmwareVolumeBlock.h>

#define BLOCK_SIZE    SIZE_256KB                // QEMU virt 的 flash
#define FLASH_BASE    ((UINTN)FixedPcdGet32 (PcdFlashNvStorageVariableBase))
#define WORKING_BASE  ((UINTN)FixedPcdGet32 (PcdFlashNvStorageFtwWorkingBase))
#define STORE_SIZE    FixedPcdGet32 (PcdFlashNvStorageVariableSize)
#define WORKING_SIZE  FixedPcdGet32 (PcdFlashNvStorageFtwWorkingSize)
#define FLASH_SIZE    (STORE_SIZE + WORKING_SIZE + FixedPcdGet32 (PcdFlashNvStorageFtwSpareSize))
#define BLOCK_COUNT   (FLASH_SIZE / BLOCK_SIZE)
#define LINE_SIZE     128                       // 一次能寫入的上限，不可跨越這個大小的邊界

#define FVB_ATTRIBUTES  (EFI_FVB2_READ_ENABLED_CAP | EFI_FVB2_READ_STATUS | \
                         EFI_FVB2_WRITE_ENABLED_CAP | EFI_FVB2_WRITE_STATUS | \
                         EFI_FVB2_STICKY_WRITE | EFI_FVB2_MEMORY_MAPPED | EFI_FVB2_ERASE_POLARITY)

// flash 開頭的內容。EFI_FIRMWARE_VOLUME_HEADER 已包含 BlockMap 的第一項，End 是結尾的空項
#pragma pack (1)
typedef struct {
  EFI_FIRMWARE_VOLUME_HEADER    Fv;
  EFI_FV_BLOCK_MAP_ENTRY        End;
  VARIABLE_STORE_HEADER         Store;
} STORE_HEADERS;
#pragma pack ()

STATIC
EFI_STATUS
EFIAPI
FvbGetAttributes (
  IN CONST EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL  *This,
  OUT      EFI_FVB_ATTRIBUTES_2                 *Attributes
  )
{
  *Attributes = FVB_ATTRIBUTES;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
FvbSetAttributes (
  IN CONST EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL  *This,
  IN OUT   EFI_FVB_ATTRIBUTES_2                 *Attributes
  )
{
  return EFI_UNSUPPORTED;
}

STATIC
EFI_STATUS
EFIAPI
FvbGetPhysicalAddress (
  IN CONST EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL  *This,
  OUT      EFI_PHYSICAL_ADDRESS                 *Address
  )
{
  *Address = FLASH_BASE;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
FvbGetBlockSize (
  IN CONST EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL  *This,
  IN       EFI_LBA                              Lba,
  OUT      UINTN                                *BlockSize,
  OUT      UINTN                                *NumberOfBlocks
  )
{
  if (Lba >= BLOCK_COUNT) {
    return EFI_INVALID_PARAMETER;
  }

  *BlockSize      = BLOCK_SIZE;
  *NumberOfBlocks = BLOCK_COUNT - (UINTN)Lba;
  return EFI_SUCCESS;
}

/**
  檢查讀寫範圍。超出區塊結尾時，依 PI 規格只處理到結尾。

  @param[in]     Lba       區塊
  @param[in]     Offset    區塊內的位置
  @param[in,out] NumBytes  長度，超出時會縮短

  @retval EFI_SUCCESS            整段都在區塊內
  @retval EFI_BAD_BUFFER_SIZE    超出區塊，NumBytes 已縮短；為 0 時沒有可處理的資料
  @retval EFI_INVALID_PARAMETER  沒有這個區塊
**/
STATIC
EFI_STATUS
CheckRange (
  IN     EFI_LBA  Lba,
  IN     UINTN    Offset,
  IN OUT UINTN    *NumBytes
  )
{
  if (Lba >= BLOCK_COUNT) {
    return EFI_INVALID_PARAMETER;
  }

  if (Offset >= BLOCK_SIZE) {
    *NumBytes = 0;
    return EFI_BAD_BUFFER_SIZE;
  }

  if (*NumBytes > BLOCK_SIZE - Offset) {
    *NumBytes = BLOCK_SIZE - Offset;
    return EFI_BAD_BUFFER_SIZE;
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
FvbRead (
  IN CONST EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL  *This,
  IN       EFI_LBA                              Lba,
  IN       UINTN                                Offset,
  IN OUT   UINTN                                *NumBytes,
  IN OUT   UINT8                                *Buffer
  )
{
  EFI_STATUS  Status;
  EFI_STATUS  RangeStatus;

  RangeStatus = CheckRange (Lba, Offset, NumBytes);
  if ((RangeStatus == EFI_INVALID_PARAMETER) || (*NumBytes == 0)) {
    return RangeStatus;
  }

  Status = NorFlashRead (FLASH_BASE, FLASH_BASE, Lba, BLOCK_SIZE, FLASH_SIZE, Offset, *NumBytes, Buffer);
  return EFI_ERROR (Status) ? EFI_DEVICE_ERROR : RangeStatus;
}

/**
  寫入 flash。只會把位元從 1 改成 0；需要改成 1 時回報錯誤，呼叫者要先抹除。

  VirtNorFlashDeviceLib 的 NorFlashWriteSingleBlock() 遇到超過 512 byte 的寫入時，會抹除整個區塊再寫回。
  變數都在同一個區塊，這段期間斷電就會全部遺失，而且沒有備份，所以這裡自己分段寫入，不抹除。
**/
STATIC
EFI_STATUS
EFIAPI
FvbWrite (
  IN CONST EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL  *This,
  IN       EFI_LBA                              Lba,
  IN       UINTN                                Offset,
  IN OUT   UINTN                                *NumBytes,
  IN       UINT8                                *Buffer
  )
{
  EFI_STATUS  Status;
  EFI_STATUS  RangeStatus;
  UINTN       Block;
  UINTN       Done;
  UINTN       Start;
  UINTN       Length;
  UINTN       Index;
  UINT32      Line[LINE_SIZE / sizeof (UINT32)];
  UINT8       *Target;

  RangeStatus = CheckRange (Lba, Offset, NumBytes);
  if ((RangeStatus == EFI_INVALID_PARAMETER) || (*NumBytes == 0)) {
    return RangeStatus;
  }

  Block  = GET_NOR_BLOCK_ADDRESS (FLASH_BASE, Lba, BLOCK_SIZE);
  Status = NorFlashUnlockSingleBlockIfNecessary (FLASH_BASE, Block);
  NorFlashReset (FLASH_BASE);

  for (Done = 0; (Done < *NumBytes) && !EFI_ERROR (Status); Done += Length) {
    Start  = (Offset + Done) % LINE_SIZE;
    Length = MIN (LINE_SIZE - Start, *NumBytes - Done);
    Target = (UINT8 *)Line + Start;
    CopyMem (Line, (VOID *)(Block + Offset + Done - Start), LINE_SIZE);
    for (Index = 0; Index < Length; Index++) {
      if ((Buffer[Done + Index] & ~Target[Index]) != 0) {
        DEBUG ((DEBUG_ERROR, "%a: block %ld offset 0x%x is not erased\n", __func__, Lba, Offset + Done + Index));
        *NumBytes = Done;
        return EFI_DEVICE_ERROR;
      }

      Target[Index] = Buffer[Done + Index];
    }

    Status = NorFlashWriteBuffer (FLASH_BASE, Block + Offset + Done - Start, LINE_SIZE, Line);
    NorFlashReset (FLASH_BASE);
  }

  return EFI_ERROR (Status) ? EFI_DEVICE_ERROR : RangeStatus;
}

STATIC
EFI_STATUS
EFIAPI
FvbEraseBlocks (
  IN CONST EFI_FIRMWARE_VOLUME_BLOCK2_PROTOCOL  *This,
  ...
  )
{
  VA_LIST     Args;
  EFI_LBA     Lba;
  UINTN       Count;
  EFI_STATUS  Status;

  // 規格要求先檢查全部的範圍，有任何一個不合法就完全不抹除
  VA_START (Args, This);
  for (Lba = VA_ARG (Args, EFI_LBA); Lba != EFI_LBA_LIST_TERMINATOR; Lba = VA_ARG (Args, EFI_LBA)) {
    Count = VA_ARG (Args, UINTN);
    if ((Count == 0) || (Lba >= BLOCK_COUNT) || (Count > BLOCK_COUNT - Lba)) {
      VA_END (Args);
      return EFI_INVALID_PARAMETER;
    }
  }

  VA_END (Args);

  Status = EFI_SUCCESS;
  VA_START (Args, This);
  for (Lba = VA_ARG (Args, EFI_LBA); Lba != EFI_LBA_LIST_TERMINATOR; Lba = VA_ARG (Args, EFI_LBA)) {
    for (Count = VA_ARG (Args, UINTN); (Count > 0) && !EFI_ERROR (Status); Count--, Lba++) {
      Status = NorFlashUnlockAndEraseSingleBlock (FLASH_BASE, GET_NOR_BLOCK_ADDRESS (FLASH_BASE, Lba, BLOCK_SIZE));
    }

    if (EFI_ERROR (Status)) {
      break;
    }
  }

  VA_END (Args);
  return EFI_ERROR (Status) ? EFI_DEVICE_ERROR : EFI_SUCCESS;
}

STATIC EFI_SMM_FIRMWARE_VOLUME_BLOCK_PROTOCOL  mFvb = {
  FvbGetAttributes,
  FvbSetAttributes,
  FvbGetPhysicalAddress,
  FvbGetBlockSize,
  FvbRead,
  FvbWrite,
  FvbEraseBlocks,
  NULL
};

/**
  flash 是新的（從未使用過）時，寫入 EDK2 的 Variable driver 需要的標頭。

  標頭不正確但 flash 曾經使用過時，不可以清除：可能是上次寫入到一半時斷電，之後執行的 FaultTolerantWrite
  會從備份區塊復原。無法復原時 Variable driver 會拒絕啟動，而不是默默遺失所有變數。

  @retval EFI_SUCCESS  不需要處理，或已寫入標頭
  @retval Others       flash 不能寫入
**/
STATIC
EFI_STATUS
FormatNewFlash (
  VOID
  )
{
  EFI_STATUS     Status;
  STORE_HEADERS  Headers;
  UINTN          Size;

  if (  (((EFI_FIRMWARE_VOLUME_HEADER *)FLASH_BASE)->Signature == EFI_FVH_SIGNATURE)
     || CompareGuid ((EFI_GUID *)WORKING_BASE, &gEdkiiWorkingBlockSignatureGuid))
  {
    return EFI_SUCCESS;
  }

  DEBUG ((DEBUG_INFO, "%a: new flash, creating an empty variable store\n", __func__));

  ZeroMem (&Headers, sizeof (Headers));
  CopyGuid (&Headers.Fv.FileSystemGuid, &gEfiSystemNvDataFvGuid);
  Headers.Fv.FvLength              = FLASH_SIZE;
  Headers.Fv.Signature             = EFI_FVH_SIGNATURE;
  Headers.Fv.Attributes            = FVB_ATTRIBUTES;
  Headers.Fv.HeaderLength          = OFFSET_OF (STORE_HEADERS, Store);
  Headers.Fv.Revision              = EFI_FVH_REVISION;
  Headers.Fv.BlockMap[0].NumBlocks = BLOCK_COUNT;
  Headers.Fv.BlockMap[0].Length    = BLOCK_SIZE;
  Headers.Fv.Checksum              = CalculateCheckSum16 ((UINT16 *)&Headers.Fv, Headers.Fv.HeaderLength);

  CopyGuid (&Headers.Store.Signature, &gEfiAuthenticatedVariableGuid);
  Headers.Store.Size   = STORE_SIZE - Headers.Fv.HeaderLength;
  Headers.Store.Format = VARIABLE_STORE_FORMATTED;
  Headers.Store.State  = VARIABLE_STORE_HEALTHY;

  Status = FvbEraseBlocks (&mFvb, (EFI_LBA)0, (UINTN)BLOCK_COUNT, EFI_LBA_LIST_TERMINATOR);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Size = sizeof (Headers);
  return FvbWrite (&mFvb, 0, 0, &Size, (UINT8 *)&Headers);
}

EFI_STATUS
EFIAPI
StmmFlashFvbEntry (
  IN EFI_HANDLE           ImageHandle,
  IN EFI_MM_SYSTEM_TABLE  *MmSystemTable
  )
{
  EFI_STATUS  Status;
  EFI_HANDLE  Handle;

  // 三個區域要相連，而且各佔整數個區塊，才能當成一個 firmware volume
  STATIC_ASSERT (
    (FixedPcdGet32 (PcdFlashNvStorageVariableBase) + STORE_SIZE == FixedPcdGet32 (PcdFlashNvStorageFtwWorkingBase)) &&
    (FixedPcdGet32 (PcdFlashNvStorageFtwWorkingBase) + WORKING_SIZE == FixedPcdGet32 (PcdFlashNvStorageFtwSpareBase)) &&
    (((FixedPcdGet32 (PcdFlashNvStorageVariableBase) | STORE_SIZE | WORKING_SIZE | FLASH_SIZE) % BLOCK_SIZE) == 0),
    "Variable flash regions must be contiguous and block aligned"
    );

  Status = FormatNewFlash ();
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: cannot initialize the variable flash: %r\n", __func__, Status));
    return Status;
  }

  Handle = NULL;
  return gMmst->MmInstallProtocolInterface (
                  &Handle,
                  &gEfiSmmFirmwareVolumeBlockProtocolGuid,
                  EFI_NATIVE_INTERFACE,
                  &mFvb
                  );
}
