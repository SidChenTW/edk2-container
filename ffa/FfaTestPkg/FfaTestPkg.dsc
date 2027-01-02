## @file
#  aarch64-ffa 的平台：引用 EDK2 的 ArmVirtQemuKernel，加上 ArmFfaLib 需要的設定與 FF-A 測試程式。
#  自己的模組可以加在 [Components]，和韌體一起編譯。
#
#  SPDX-License-Identifier: MIT
##

# build 工具會忽略第一個 section 之前的 !include，所以需要這個 [Defines]；內容全部來自引用的檔案
[Defines]
!include ArmVirtPkg/ArmVirtQemuKernel.dsc

[LibraryClasses]
  ArmFfaLib|MdeModulePkg/Library/ArmFfaLib/ArmFfaDxeLib.inf
  ArmFfaMemMgmtLib|MdePkg/Library/ArmFfaMemMgmtLib/ArmFfaMemMgmtLib.inf
  ArmSvcLib|MdePkg/Library/ArmSvcLib/ArmSvcLib.inf
  # 把 UEFI 與 StandaloneMM 的共用緩衝區（下面的 PcdMmBufferBase）與 DEBUG log 的緩衝區標示為保留
  MemoryInitPeiLib|FfaTestPkg/StmmMemoryInitLib/StmmMemoryInitLib.inf

# 所有 DEBUG 訊息除了送到序列埠，也放進記憶體，由下面的 BootLogLib 存到磁碟。RELEASE 版沒有 DEBUG 訊息
!if $(TARGET) != RELEASE
[LibraryClasses]
  MemDebugLogLib|OvmfPkg/Library/MemDebugLogLib/MemDebugLogDxeLib.inf

[LibraryClasses.common.SEC]
  MemDebugLogLib|OvmfPkg/Library/MemDebugLogLib/MemDebugLogSecLib.inf

[LibraryClasses.common.DXE_RUNTIME_DRIVER]
  MemDebugLogLib|OvmfPkg/Library/MemDebugLogLib/MemDebugLogRtLib.inf

[PcdsFixedAtBuild]
  # 緊接在下面的 PcdMmBufferBase 之前。0x200 頁（2 MB）是 MemDebugLogLib 的上限
  gUefiOvmfPkgTokenSpaceGuid.PcdOvmfEarlyMemDebugLogBase|0x5fc00000
  gUefiOvmfPkgTokenSpaceGuid.PcdMemDebugLogPages|0x200
  # 設為 0，MemDebugLogLib 才不會在一開機就清除緩衝區；改由 StmmMemoryInitLib 先保留上一次開機的 log 再清除
  gUefiOvmfPkgTokenSpaceGuid.PcdOvmfEarlyMemDebugLogSize|0
!endif

[PcdsFixedAtBuild]
  # 與 ffa/sp/stmm.dts 的 ns_comm_buffer 相同
  gArmTokenSpaceGuid.PcdMmBufferBase|0x5fe00000
  gArmTokenSpaceGuid.PcdMmBufferSize|0x10000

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

!if $(TARGET) != RELEASE
  # 把 DEBUG log 存到磁碟的 BOOTLOG.TXT。同樣附加在韌體內的 driver，開機時自動執行
  MdeModulePkg/Universal/BdsDxe/BdsDxe.inf {
    <LibraryClasses>
      NULL|FfaTestPkg/BootLogLib/BootLogLib.inf
  }
  FfaTestPkg/BootLogTest.inf
!endif

  FfaTestPkg/FfaTest.inf
  FfaTestPkg/FfaLibTest.inf
  FfaTestPkg/FfaLibTestDxe.inf
  FfaTestPkg/FfaMemShare.inf
  FfaTestPkg/FfaDirectMsg2.inf
  FfaTestPkg/FfaMultiSp.inf
  FfaTestPkg/FfaMultiCore.inf
  FfaTestPkg/FfaStmmTest.inf

  # 提供 MM Communicate，用 FF-A 通知 StandaloneMM。沒有放進韌體，使用前在 Shell 用 load 載入
  ArmPkg/Drivers/MmCommunicationDxe/MmCommunication.inf

  # 提供 MP Services，讓 UEFI 程式能使用其他核心。韌體沒有它需要的 CPU 清單，由替換的 HobLib 提供。
  # 沒有放進韌體，使用前在 Shell 用 load 載入
  ArmPkg/Drivers/ArmPsciMpServicesDxe/ArmPsciMpServicesDxe.inf {
    <LibraryClasses>
      HobLib|FfaTestPkg/MpCoreInfoHobLib/MpCoreInfoHobLib.inf
  }
