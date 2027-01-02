/** @file
  印出一行 DEBUG 後永遠停住，模擬韌體當掉。這行必須出現在磁碟的 BOOTLOG.TXT。

  SPDX-License-Identifier: MIT
**/

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>

EFI_STATUS
EFIAPI
BootLogTestEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  DEBUG ((DEBUG_ERROR, "BOOT_LOG_TEST: hanging now\n"));
  CpuDeadLoop ();
  return EFI_SUCCESS;
}
