/** @file
  只給 ArmPsciMpServicesDxe 使用的 HobLib：從 device tree 取得 CPU 清單。

  這個 EDK2 driver 提供 MP Services，並從 gArmMpCoreInfoGuid 的 HOB 得知有哪些 CPU，
  但 ArmVirtQemuKernel 的韌體不會建立這個 HOB。這裡在 driver 查詢時才產生內容，所以不用修改 EDK2。
  只實作 driver 連結時需要的函式；其他 HOB 照常從韌體的清單尋找。

  SPDX-License-Identifier: MIT
**/

#include <PiDxe.h>
#include <Guid/ArmMpCoreInfo.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/FdtLib.h>
#include <Library/HobLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiLib.h>

/**
  從韌體的 HOB 清單尋找指定的 GUID HOB。

  @param[in] Guid  要找的 GUID

  @return 找到的 HOB，沒有時為 NULL
**/
STATIC
VOID *
FindGuidHob (
  IN CONST EFI_GUID  *Guid
  )
{
  EFI_STATUS            Status;
  EFI_PEI_HOB_POINTERS  Hob;

  Status = EfiGetSystemConfigurationTable (&gEfiHobListGuid, (VOID **)&Hob.Raw);
  if (EFI_ERROR (Status)) {
    return NULL;
  }

  for ( ; !END_OF_HOB_LIST (Hob); Hob.Raw = GET_NEXT_HOB (Hob)) {
    if ((GET_HOB_TYPE (Hob) == EFI_HOB_TYPE_GUID_EXTENSION) && CompareGuid (Guid, &Hob.Guid->Name)) {
      return Hob.Raw;
    }
  }

  return NULL;
}

/**
  依 device tree 的 /cpus 產生 gArmMpCoreInfoGuid 的 HOB。

  @return 配置的 HOB，失敗時為 NULL
**/
STATIC
VOID *
BuildCoreInfoHob (
  VOID
  )
{
  VOID               *FdtHob;
  VOID               *Fdt;
  EFI_HOB_GUID_TYPE  *Hob;
  ARM_CORE_INFO      *CoreInfo;
  CONST CHAR8        *Type;
  CONST UINT32       *Reg;
  INT32              Cpus;
  INT32              Node;
  INT32              Length;
  UINTN              Count;
  UINTN              Size;

  FdtHob = FindGuidHob (&gFdtHobGuid);
  if (FdtHob == NULL) {
    return NULL;
  }

  Fdt  = (VOID *)(UINTN)*(UINT64 *)GET_GUID_HOB_DATA (FdtHob);
  Cpus = FdtPathOffset (Fdt, "/cpus");
  if (Cpus < 0) {
    return NULL;
  }

  // 先以子節點數配置；其中的 cpu-map 不是 CPU，所以實際數量可能較少
  Count = 0;
  for (Node = FdtFirstSubnode (Fdt, Cpus); Node >= 0; Node = FdtNextSubnode (Fdt, Node)) {
    Count++;
  }

  Hob = AllocateZeroPool (sizeof (*Hob) + Count * sizeof (*CoreInfo));
  if (Hob == NULL) {
    return NULL;
  }

  CoreInfo = (ARM_CORE_INFO *)(Hob + 1);
  Count    = 0;
  for (Node = FdtFirstSubnode (Fdt, Cpus); Node >= 0; Node = FdtNextSubnode (Fdt, Node)) {
    Type = FdtGetProp (Fdt, Node, "device_type", &Length);
    if ((Type == NULL) || (AsciiStrCmp (Type, "cpu") != 0)) {
      continue;
    }

    // reg 是 MPIDR，依 #address-cells 為一或兩個 32 位元；QEMU 的 CPU 編號只用到最後一個
    Reg = FdtGetProp (Fdt, Node, "reg", &Length);
    if ((Reg == NULL) || (Length < (INT32)sizeof (*Reg))) {
      continue;
    }

    CoreInfo[Count++].Mpidr = SwapBytes32 (Reg[Length / sizeof (*Reg) - 1]);
  }

  Size                  = sizeof (*Hob) + Count * sizeof (*CoreInfo);
  Hob->Header.HobType   = EFI_HOB_TYPE_GUID_EXTENSION;
  Hob->Header.HobLength = (UINT16)Size;
  CopyGuid (&Hob->Name, &gArmMpCoreInfoGuid);
  return Hob;
}

VOID *
EFIAPI
GetFirstGuidHob (
  IN CONST EFI_GUID  *Guid
  )
{
  if (CompareGuid (Guid, &gArmMpCoreInfoGuid)) {
    return BuildCoreInfoHob ();
  }

  return FindGuidHob (Guid);
}
