## @file
#  aarch64-ffa 的平台：引用 EDK2 的 ArmVirtQemuKernel，加上 ArmFfaLib 需要的設定與 FF-A 測試程式。
#  自己的模組可以加在 [Components]，和韌體一起編譯。
#
#  SPDX-License-Identifier: MIT
##

# build 工具會忽略第一個 section 之前的 !include，所以需要這個 [Defines]；內容全部來自引用的檔案
[Defines]
!include ArmVirtPkg/ArmVirtQemuKernel.dsc

[Defines]
  FLASH_DEFINITION               = FfaTestPkg/FfaTestPkg.fdf

[LibraryClasses]
  ArmFfaLib|MdeModulePkg/Library/ArmFfaLib/ArmFfaDxeLib.inf
  ArmFfaMemMgmtLib|MdePkg/Library/ArmFfaMemMgmtLib/ArmFfaMemMgmtLib.inf
  ArmSvcLib|MdePkg/Library/ArmSvcLib/ArmSvcLib.inf
  # 把 UEFI 與 StandaloneMM 的共用緩衝區（下面的 PcdMmBufferBase）標示為保留
  MemoryInitPeiLib|FfaTestPkg/StmmMemoryInitLib/StmmMemoryInitLib.inf

[PcdsFixedAtBuild]
  # 與 ffa/sp/stmm.dts 的 ns_comm_buffer 相同
  gArmTokenSpaceGuid.PcdMmBufferBase|0x5fe00000
  gArmTokenSpaceGuid.PcdMmBufferSize|0x10000

[PcdsFeatureFlag]
  # edk2-build 用 QEMU_PV_VARS=TRUE 編譯，見 FfaTestPkg.fdf。沒有 QEMU 的變數裝置是正常的，不要因此停住
  gUefiOvmfPkgTokenSpaceGuid.PcdQemuVarsRequire|FALSE

[PcdsDynamicExDefault]
  # 由 ArmFfaLib 在開機時填入，讓所有模組共用同一組 RX/TX buffer
  gEfiMdeModulePkgTokenSpaceGuid.PcdFfaTxBuffer|0
  gEfiMdeModulePkgTokenSpaceGuid.PcdFfaRxBuffer|0
  gEfiMdeModulePkgTokenSpaceGuid.PcdFfaExitBootEventRegistered|FALSE

[Components]
  # 讓韌體內常駐的 driver 先初始化 ArmFfaLib，有兩個作用：
  # - 韌體用到上面的 PCD，它們才會放進韌體的 PCD 資料庫；否則從 Shell 執行的程式會找不到
  # - ExitBootServices callback 由第一個使用者登記；若是執行完就卸載的應用程式，callback 會指向已釋放的記憶體
  # 重複列出的模組會取代 ArmVirtQemuKernel.dsc 的設定，不必複製 EDK2 的 FDF。
  MdeModulePkg/Universal/HiiDatabaseDxe/HiiDatabaseDxe.inf {
    <LibraryClasses>
      NULL|MdeModulePkg/Library/ArmFfaLib/ArmFfaDxeLib.inf
  }

  FfaTestPkg/FfaTest.inf
  FfaTestPkg/FfaLibTest.inf
  FfaTestPkg/FfaLibTestDxe.inf
  FfaTestPkg/FfaMemShare.inf
  FfaTestPkg/FfaDirectMsg2.inf
  FfaTestPkg/FfaMultiSp.inf
  FfaTestPkg/FfaMultiCore.inf
  FfaTestPkg/FfaStmmTest.inf
  FfaTestPkg/FfaVariableTest.inf

  # 提供 MM Communicate，用 FF-A 通知 StandaloneMM
  ArmPkg/Drivers/MmCommunicationDxe/MmCommunication.inf

  # UEFI 的變數服務：把每個請求轉給 StandaloneMM。VariableMmDependency 告訴它 StandaloneMM 在 UEFI 啟動前就準備好了
  MdeModulePkg/Universal/Variable/RuntimeDxe/VariableSmmRuntimeDxe.inf {
    <LibraryClasses>
      NULL|StandaloneMmPkg/Library/VariableMmDependency/VariableMmDependency.inf
  }

  # 提供 MP Services，讓 UEFI 程式能使用其他核心。韌體沒有它需要的 CPU 清單，由替換的 HobLib 提供。
  # 沒有放進韌體，使用前在 Shell 用 load 載入
  ArmPkg/Drivers/ArmPsciMpServicesDxe/ArmPsciMpServicesDxe.inf {
    <LibraryClasses>
      HobLib|FfaTestPkg/MpCoreInfoHobLib/MpCoreInfoHobLib.inf
  }
