## @file
#  StandaloneMM：執行在 S-EL0 的 Secure Partition，由 Hafnium 管理，UEFI 用 MM Communicate 呼叫。
#  自己的 MM driver 加在這裡的 [Components] 與 FfaTestStmm.fdf。
#
#  設定參考 edk2-platforms 的 Platform/StandaloneMm/PlatformStandaloneMmPkg。
#
#  SPDX-License-Identifier: MIT
##

[Defines]
  PLATFORM_NAME                  = FfaTestStmm
  PLATFORM_GUID                  = 2f0c7a51-3a0e-4b7c-8f0b-61b1d1f3c9a7
  PLATFORM_VERSION               = 1.0
  DSC_SPECIFICATION              = 0x0001001C
  OUTPUT_DIRECTORY               = Build/FfaTestStmm
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = DEBUG|RELEASE|NOOPT
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = FfaTestPkg/FfaTestStmm.fdf

!include MdePkg/MdeLibs.dsc.inc

[LibraryClasses]
  ArmLib|MdePkg/Library/ArmLib/ArmBaseLib.inf
  ArmSmcLib|MdePkg/Library/ArmSmcLib/ArmSmcLib.inf
  ArmSvcLib|MdePkg/Library/ArmSvcLib/ArmSvcLib.inf
  BaseLib|MdePkg/Library/BaseLib/BaseLib.inf
  BaseMemoryLib|MdePkg/Library/BaseMemoryLib/BaseMemoryLib.inf
  # S-EL0 不能執行快取維護指令
  CacheMaintenanceLib|MdePkg/Library/BaseCacheMaintenanceLibNull/BaseCacheMaintenanceLibNull.inf
  DebugPrintErrorLevelLib|MdePkg/Library/BaseDebugPrintErrorLevelLib/BaseDebugPrintErrorLevelLib.inf
!if $(TARGET) == RELEASE
  DebugLib|MdePkg/Library/BaseDebugLibNull/BaseDebugLibNull.inf
!else
  # Secure Partition 沒有自己的 UART，透過 Hafnium 的 FFA_CONSOLE_LOG 輸出
  DebugLib|MdeModulePkg/Library/ArmFfaConsoleDebugLib/ArmFfaConsoleDebugStandaloneMmLib.inf
!endif
  ExtractGuidedSectionLib|StandaloneMmPkg/Library/StandaloneMmExtractGuidedSectionLib/StandaloneMmExtractGuidedSectionLib.inf
  HobPrintLib|MdeModulePkg/Library/HobPrintLib/HobPrintLib.inf
  ImagePropertiesRecordLib|MdeModulePkg/Library/ImagePropertiesRecordLib/ImagePropertiesRecordLib.inf
  IoLib|MdePkg/Library/BaseIoLibIntrinsic/BaseIoLibIntrinsic.inf
  MemLib|StandaloneMmPkg/Library/StandaloneMmMemLib/StandaloneMmMemLib.inf
  MmServicesTableLib|MdePkg/Library/StandaloneMmServicesTableLib/StandaloneMmServicesTableLib.inf
  PcdLib|MdePkg/Library/BasePcdLibNull/BasePcdLibNull.inf
  PeCoffExtraActionLib|StandaloneMmPkg/Library/StandaloneMmPeCoffExtraActionLib/StandaloneMmPeCoffExtraActionLib.inf
  PeCoffGetEntryPointLib|MdePkg/Library/BasePeCoffGetEntryPointLib/BasePeCoffGetEntryPointLib.inf
  PeCoffLib|MdePkg/Library/BasePeCoffLib/BasePeCoffLib.inf
  PerformanceLib|MdePkg/Library/BasePerformanceLibNull/BasePerformanceLibNull.inf
  PrintLib|MdePkg/Library/BasePrintLib/BasePrintLib.inf
  ReportStatusCodeLib|MdePkg/Library/BaseReportStatusCodeLibNull/BaseReportStatusCodeLibNull.inf
  SafeIntLib|MdePkg/Library/BaseSafeIntLib/BaseSafeIntLib.inf
  SerialPortLib|MdePkg/Library/BaseSerialPortLibNull/BaseSerialPortLibNull.inf
  StandaloneMmDriverEntryPoint|MdePkg/Library/StandaloneMmDriverEntryPoint/StandaloneMmDriverEntryPoint.inf
  StandaloneMmMmuLib|ArmPkg/Library/StandaloneMmMmuLib/ArmMmuStandaloneMmLib.inf

[LibraryClasses.common.MM_CORE_STANDALONE]
  ArmFfaLib|MdeModulePkg/Library/ArmFfaLib/ArmFfaStandaloneMmCoreLib.inf
  # 請求被拒絕時，讓呼叫端收到錯誤，而不是停在 StandaloneMM 裡
  ArmSvcLib|FfaTestPkg/StmmSvcLib/StmmSvcLib.inf
  ArmTransferListLib|ArmPkg/Library/ArmTransferListLib/ArmTransferListLib.inf
  HobLib|StandaloneMmPkg/Library/StandaloneMmCoreHobLib/StandaloneMmCoreHobLib.inf
  MemoryAllocationLib|StandaloneMmPkg/Library/StandaloneMmCoreMemoryAllocationLib/StandaloneMmCoreMemoryAllocationLib.inf
  StandaloneMmCoreEntryPoint|ArmPkg/Library/ArmStandaloneMmCoreEntryPoint/ArmStandaloneMmCoreEntryPoint.inf

[LibraryClasses.common.MM_STANDALONE]
  ArmFfaLib|MdeModulePkg/Library/ArmFfaLib/ArmFfaStandaloneMmLib.inf
  HobLib|StandaloneMmPkg/Library/StandaloneMmHobLib/StandaloneMmHobLib.inf
  MemoryAllocationLib|StandaloneMmPkg/Library/StandaloneMmMemoryAllocationLib/StandaloneMmMemoryAllocationLib.inf

[PcdsFixedAtBuild]
  # 在 S-EL0 要用 SVC 呼叫 Hafnium，不能用 SMC
  gEfiMdeModulePkgTokenSpaceGuid.PcdFfaLibConduitSmc|FALSE
  gEfiMdePkgTokenSpaceGuid.PcdDebugPrintErrorLevel|0x8000004F
  gEfiMdePkgTokenSpaceGuid.PcdFixedDebugPrintErrorLevel|0x8000004F
  gEfiMdePkgTokenSpaceGuid.PcdDebugPropertyMask|0x2f
  gEfiMdePkgTokenSpaceGuid.PcdMaximumGuidedExtractHandler|0x2

[Components]
  StandaloneMmPkg/Core/StandaloneMmCore.inf
  ArmPkg/Drivers/StandaloneMmCpu/StandaloneMmCpu.inf
  FfaTestPkg/FfaStmmTestMm.inf

[BuildOptions]
  # Hafnium 會把 S-EL0 的程式碼頁標成 BTI guarded，沒有 BTI 指令的跳躍目標會當掉。standard 是 BTI 加 PAuth
  GCC:*_*_AARCH64_PLATFORM_FLAGS = -mbranch-protection=standard
  # 區段對齊 4 KB，StandaloneMM 才能把程式碼設為唯讀、資料設為不可執行。不使用浮點暫存器
  GCC:*_*_AARCH64_DLINK_FLAGS    = -z common-page-size=0x1000
  GCC:*_*_AARCH64_CC_FLAGS       = -mstrict-align -mgeneral-regs-only
