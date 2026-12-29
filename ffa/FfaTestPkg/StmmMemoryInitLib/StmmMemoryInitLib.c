/** @file
  把 UEFI 與 StandaloneMM 的共用緩衝區從系統記憶體分出來，標示為保留。

  MmCommunicationDxe 要求緩衝區不是一般的系統記憶體，否則 UEFI 可能把它配置給別的用途，與 StandaloneMM 互相覆蓋。
  EDK2 的 ArmVirtMemoryInitPeiLib 把整個 RAM 登記成系統記憶體，也沒有保留一段的設定，所以用這個 library 取代它；
  除了分段登記，其餘行為相同。

  Copyright (c) 2011-2014, ARM Limited. All rights reserved.
  Copyright (c) 2014, Linaro Limited. All rights reserved.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <PiPei.h>

#include <Library/ArmMmuLib.h>
#include <Library/ArmVirtMemInfoLib.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/HobLib.h>
#include <Library/PcdLib.h>

#define MEMORY_ATTRIBUTES  (EFI_RESOURCE_ATTRIBUTE_PRESENT | \
                            EFI_RESOURCE_ATTRIBUTE_INITIALIZED | \
                            EFI_RESOURCE_ATTRIBUTE_WRITE_BACK_CACHEABLE | \
                            EFI_RESOURCE_ATTRIBUTE_TESTED)

VOID
BuildMemoryTypeInformationHob (
  VOID
  );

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
