/** @file
  把 UEFI 與 StandaloneMM 的共用緩衝區從系統記憶體分出來，標示為保留。

  MmCommunicationDxe 要求緩衝區不是一般的系統記憶體，否則 UEFI 可能把它配置給別的用途，與 StandaloneMM 互相覆蓋。
  EDK2 的 ArmVirtMemoryInitPeiLib 把整個 RAM 登記成系統記憶體，也沒有保留一段的設定，所以用這個 library 取代它；
  除了分段登記，以及保留 DEBUG log 的緩衝區，其餘行為相同。

  Copyright (c) 2011-2014, ARM Limited. All rights reserved.
  Copyright (c) 2014, Linaro Limited. All rights reserved.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <PiPei.h>

#include <Library/ArmMmuLib.h>
#include <Library/ArmVirtMemInfoLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/DebugLib.h>
#include <Library/HobLib.h>
#include <Library/MemDebugLogLib.h>
#include <Library/PcdLib.h>

#define MEMORY_ATTRIBUTES  (EFI_RESOURCE_ATTRIBUTE_PRESENT | \
                            EFI_RESOURCE_ATTRIBUTE_INITIALIZED | \
                            EFI_RESOURCE_ATTRIBUTE_WRITE_BACK_CACHEABLE | \
                            EFI_RESOURCE_ATTRIBUTE_TESTED)

VOID
BuildMemoryTypeInformationHob (
  VOID
  );

/**
  準備 DEBUG log 的緩衝區。MemDebugLogLib 從 SEC 起寫在這裡，DXE 的模組由 HOB 得知位址並接著使用。

  重新啟動而沒有斷電時，記憶體內容會保留。所以初始化之前，先把上一次開機的 log 複製到前面同樣大小的區域，
  由 BootLogLib 存到磁碟；即使上次在找到磁碟之前就停住，也不會遺失。
**/
STATIC
VOID
InitializeLogBuffer (
  IN UINT64  RamBase,
  IN UINT64  RamTop,
  IN UINT64  UefiMemoryBase,
  IN UINT64  UefiMemorySize
  )
{
  MEM_DEBUG_LOG_HDR       *Log;
  MEM_DEBUG_LOG_HOB_DATA  LogHob;
  MEM_DEBUG_LOG_HOB_DATA  OldLogHob;
  UINT64                  Size;
  BOOLEAN                 Recovered;

  Size                         = EFI_PAGES_TO_SIZE (FixedPcdGet32 (PcdMemDebugLogPages));
  LogHob.MemDebugLogBufAddr    = FixedPcdGet32 (PcdOvmfEarlyMemDebugLogBase);
  OldLogHob.MemDebugLogBufAddr = LogHob.MemDebugLogBufAddr - Size;

  if ((OldLogHob.MemDebugLogBufAddr <= RamBase) || (LogHob.MemDebugLogBufAddr + Size > RamTop) ||
      ((OldLogHob.MemDebugLogBufAddr < UefiMemoryBase + UefiMemorySize) && (UefiMemoryBase < LogHob.MemDebugLogBufAddr + Size)))
  {
    DEBUG ((DEBUG_ERROR, "Log buffer 0x%lx does not fit in RAM\n", LogHob.MemDebugLogBufAddr));
    CpuDeadLoop ();
  }

  // 剛通電時的記憶體內容不固定，所以每個之後會用到的欄位都要檢查
  Log       = (MEM_DEBUG_LOG_HDR *)(UINTN)LogHob.MemDebugLogBufAddr;
  Recovered = (Log->Magic1 == MEM_DEBUG_LOG_MAGIC1) && (Log->Magic2 == MEM_DEBUG_LOG_MAGIC2) &&
              (Log->HeaderSize == sizeof (*Log)) && (Log->DebugLogSize == Size - sizeof (*Log)) &&
              (Log->DebugLogHeadOffset < Log->DebugLogSize) && (Log->DebugLogTailOffset < Log->DebugLogSize);
  if (Recovered) {
    CopyMem ((VOID *)(UINTN)OldLogHob.MemDebugLogBufAddr, Log, Size);
  }

  MemDebugLogInit (LogHob.MemDebugLogBufAddr, (UINT32)Size);

  // 型別與 EDK2 的 MemDebugLogPei 相同：runtime driver 在作業系統接手後仍可能寫入
  BuildMemoryAllocationHob (LogHob.MemDebugLogBufAddr, Size, EfiRuntimeServicesData);
  BuildGuidDataHob (&gMemDebugLogHobGuid, &LogHob, sizeof (LogHob));

  // MemDebugLogLib 只使用第一個 HOB；BootLogLib 從第二個得知有上一次的 log
  if (Recovered) {
    BuildMemoryAllocationHob (OldLogHob.MemDebugLogBufAddr, Size, EfiBootServicesData);
    BuildGuidDataHob (&gMemDebugLogHobGuid, &OldLogHob, sizeof (OldLogHob));
  }

  // 到目前為止是在 MMU 與快取關閉時寫入的；清掉快取的舊資料，開啟後才讀得到
  InvalidateDataCacheRange ((VOID *)(UINTN)OldLogHob.MemDebugLogBufAddr, 2 * Size);
}

EFI_STATUS
EFIAPI
MemoryPeim (
  IN EFI_PHYSICAL_ADDRESS  UefiMemoryBase,
  IN UINT64                UefiMemorySize
  )
{
  ARM_MEMORY_REGION_DESCRIPTOR  *MemoryTable;
  EFI_STATUS                    Status;
  VOID                          *Hob;
  UINT64                        Base;
  UINT64                        Top;
  UINT64                        BufferBase;
  UINT64                        BufferTop;

  Hob = GetFirstGuidHob (&gArmVirtSystemMemorySizeGuid);
  ASSERT (Hob != NULL);

  Base       = PcdGet64 (PcdSystemMemoryBase);
  Top        = Base + *(UINT64 *)GET_GUID_HOB_DATA (Hob);
  BufferBase = FixedPcdGet64 (PcdMmBufferBase);
  BufferTop  = BufferBase + FixedPcdGet64 (PcdMmBufferSize);

  // 緩衝區的位址是固定的，而且不能落在 UEFI 已經在使用的記憶體
  if ((BufferBase <= Base) || (BufferTop >= Top) ||
      ((BufferBase < UefiMemoryBase + UefiMemorySize) && (UefiMemoryBase < BufferTop)))
  {
    DEBUG ((DEBUG_ERROR, "MM buffer 0x%lx-0x%lx does not fit in RAM 0x%lx-0x%lx\n", BufferBase, BufferTop, Base, Top));
    CpuDeadLoop ();
  }

  BuildResourceDescriptorHob (EFI_RESOURCE_SYSTEM_MEMORY, MEMORY_ATTRIBUTES, Base, BufferBase - Base);
  BuildResourceDescriptorHob (EFI_RESOURCE_MEMORY_RESERVED, MEMORY_ATTRIBUTES, BufferBase, BufferTop - BufferBase);
  BuildResourceDescriptorHob (EFI_RESOURCE_SYSTEM_MEMORY, MEMORY_ATTRIBUTES, BufferTop, Top - BufferTop);

  if (FixedPcdGet32 (PcdOvmfEarlyMemDebugLogBase) != 0) {
    InitializeLogBuffer (Base, BufferBase, UefiMemoryBase, UefiMemorySize);
  }

  ArmVirtGetMemoryMap (&MemoryTable);
  Status = ArmConfigureMmu (MemoryTable, NULL, NULL);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "Error: Failed to enable MMU\n"));
  }

  if (FeaturePcdGet (PcdPrePiProduceMemoryTypeInformationHob)) {
    BuildMemoryTypeInformationHob ();
  }

  return EFI_SUCCESS;
}
