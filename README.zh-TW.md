# edk2-container

[English](README.md) | **繁體中文**

在 macOS、Linux 與 Windows（WSL2）上用容器建置 [EDK2](https://github.com/tianocore/edk2) AARCH64 UEFI 韌體的開發環境，內含 [FF-A](#ff-aaarch64)。

- 映像：Ubuntu 26.04 LTS（arm64 與 x86_64 主機皆為原生）
- 用 `aarch64-linux-gnu-gcc` 編 `ArmVirtPkg/ArmVirtQemuKernel.dsc`，由 TF-A 載入；x86_64 主機使用 cross compiler
- 內含 `qemu-system-aarch64`，可直接開機測試

## 已驗證環境

每個 PR 都會由 CI 執行 `./run.sh test`（`NOOPT` 52 項，含 QEMU 開機、FF-A、圖形視窗、除錯、攻擊防護與開機 log 測試；`DEBUG` 不含除錯，為 49 項；`RELEASE` 也不含開機 log，為 45 項），使用 EDK2 `edk2-stable202608`、toolchain `GCC`：

| 主機 | Docker | Podman |
|---|---|---|
| Linux x86_64 | `DEBUG`、`RELEASE`、`NOOPT` | `DEBUG`、`RELEASE`、`NOOPT` |
| Linux arm64 | `DEBUG`、`RELEASE`、`NOOPT` | `DEBUG`、`RELEASE`、`NOOPT` |
| Windows x86_64（WSL2 Ubuntu 26.04 內的 Docker／Podman） | `DEBUG`、`RELEASE`、`NOOPT` | `DEBUG`、`RELEASE`、`NOOPT` |

尚未驗證：macOS。

> 備註：`Containerfile` 以 digest 固定基礎映像，Dependabot 每月會開 PR 提議更新，並由 CI 驗證。用 `apt-get` 安裝的套件沒有固定版本，重建映像時仍可能取得較新的版本。

## 需求

| 主機 | 容器工具 |
|---|---|
| macOS | [Podman](https://podman.io/docs/installation#macos)（尚未驗證） |
| Linux | Docker 或 Podman |
| Windows | 安裝在 WSL2 內的 Docker 或 Podman；所有指令都在 WSL2 的 Linux 內執行 |

`run.sh` 會依序使用第一個找到的工具：`docker`、`podman`。可用 `CONTAINER_ENGINE` 指定：

```bash
CONTAINER_ENGINE=podman ./run.sh build
```

### Ubuntu

在 Ubuntu 22.04、24.04、26.04 或 26.10 上安裝 Docker Engine，步驟依照 [Docker 官方文件](https://docs.docker.com/engine/install/ubuntu/)。使用 Podman 的話可略過（`sudo apt install podman`）。

1. 移除會與 Docker 衝突的套件：

   ```bash
   sudo apt remove $(dpkg --get-selections docker.io docker-compose docker-compose-v2 docker-doc docker-buildx podman-docker containerd runc | cut -f1)
   ```

2. 加入 Docker 的 apt 套件來源：

   ```bash
   sudo apt update
   sudo apt install ca-certificates curl
   sudo install -m 0755 -d /etc/apt/keyrings
   sudo curl -fsSL https://download.docker.com/linux/ubuntu/gpg -o /etc/apt/keyrings/docker.asc
   sudo chmod a+r /etc/apt/keyrings/docker.asc

   sudo tee /etc/apt/sources.list.d/docker.sources <<EOF
   Types: deb
   URIs: https://download.docker.com/linux/ubuntu
   Suites: $(. /etc/os-release && echo "${UBUNTU_CODENAME:-$VERSION_CODENAME}")
   Components: stable
   Architectures: $(dpkg --print-architecture)
   Signed-By: /etc/apt/keyrings/docker.asc
   EOF

   sudo apt update
   ```

3. 安裝 Docker：

   ```bash
   sudo apt install docker-ce docker-ce-cli containerd.io docker-buildx-plugin docker-compose-plugin
   ```

4. 讓目前使用者不用 `sudo` 就能執行 Docker，`run.sh` 需要這個權限。`docker` 群組的權限等同 root，只加入信任的帳號：

   ```bash
   sudo usermod -aG docker $USER
   ```

5. 登出再登入（Ubuntu 在虛擬機內時請重新開機），然後確認不加 `sudo` 也能執行：

   ```bash
   docker run --rm hello-world
   ```

6. 接著照下方「快速開始」操作。

### Windows

1. 安裝 [WSL2](https://learn.microsoft.com/windows/wsl/install) 與 Ubuntu。
2. 在 WSL2 終端機依照 [Ubuntu](#ubuntu) 的步驟安裝 Docker Engine，或用 `sudo apt install podman` 安裝 Podman。步驟中需要登出時，改在 PowerShell 執行 `wsl --shutdown`（會停止所有 WSL2 發行版），再重新開啟 WSL2 終端機。
3. 在 WSL2 終端機把本 repo clone 到 Linux 檔案系統（例如 `~/edk2-container`），不要放在 `/mnt/c` 底下，否則編譯會慢很多。
4. 接著照下方「快速開始」操作。

預設的 8 GB 可能超過 WSL2 可用的記憶體，必要時用 `MEM=6g` 調低。

## 目錄結構

```
edk2-container/
├── Containerfile          # 映像定義
├── run.sh                 # 主機端入口
├── .vscode/               # VS Code 的除錯設定
├── LICENSE                # MIT
├── ffa/                   # 測試用 Secure Partition 與 UEFI 測試程式
├── scripts/
│   ├── edk2-build.sh      # 容器內的 edk2-build 指令
│   ├── edk2-qemu.sh       # 容器內的 edk2-qemu 指令
│   ├── edk2-gui.*         # ./run.sh gui 的網頁與伺服器
│   └── edk2-gdb.*         # ./run.sh debug 的 GDB 腳本
├── tests/
│   ├── env-test.sh        # 環境驗證測試（./run.sh test）
│   ├── gdb-ffa.py         # 測試用：在 FF-A 的每一層設中斷點
│   ├── gdb-protections.py # 測試用：模擬攻擊，確認 CPU 會擋下
│   └── vnc-type.py        # 測試用：在圖形視窗輸入指令
└── work/                  # 掛載到容器 /work（不進 git）
    ├── edk2/              # EDK2 原始碼與 Build/ 輸出
    ├── tf-a-<版本>/       # TF-A 原始碼
    ├── hafnium-<版本>/    # Hafnium 原始碼
    ├── esp/               # ./run.sh qemu 與 gui 的虛擬磁碟（UEFI 內的 fs0:）
    ├── qemu.log           # ./run.sh gui 的 DEBUG log
    └── ffa/               # 韌體輸出
```

## 快速開始

Ubuntu 上還沒有 Docker 的話，請先[安裝](#ubuntu)。Windows 請在 WSL2 的終端機執行所有指令。

1. 下載本 repo：

   ```bash
   git clone https://github.com/SidChenTW/edk2-container.git
   cd edk2-container
   ```

2. 建立 `edk2-dev` 映像：

   ```bash
   ./run.sh build
   ```

3. 編譯韌體。第一次會先下載 EDK2、TF-A 與 Hafnium（約 2.5 GB），需要較久：

   ```bash
   ./run.sh make
   ```

   輸出是 `work/ffa/DEBUG/QEMU_FFA.fd`。

4. 用 QEMU 開機：

   ```bash
   ./run.sh gui
   ```

   用瀏覽器開啟它印出的網址。左半是 UEFI Shell，右半即時顯示 DEBUG log，詳見[圖形視窗](#圖形視窗)。只想用終端機的話，改用 `./run.sh qemu`。

5. 在左半的 `Shell>` 輸入測試程式的名稱：

   ```
   fs0:FfaTest.efi
   ```

   最後出現 `FFA_TEST_PASS` 就是通過。其他測試程式見 [FF-A](#ff-aaarch64)。

6. 在執行 `./run.sh gui` 的終端機按 `Ctrl-C` 結束。

要一次執行全部的自動測試：

```bash
./run.sh test
```

以上都是 `DEBUG` 版。要用 `RELEASE` 版：

```bash
./run.sh make aarch64-ffa RELEASE
./run.sh gui aarch64-ffa RELEASE
BUILD_TYPE=RELEASE ./run.sh test
```

### 修改或更新之後要重跑什麼

| 變動 | 要執行的指令 |
|---|---|
| 用 `git pull` 更新本 repo | `./run.sh build`，再 `./run.sh make` |
| 修改 `ffa/` 或 `scripts/edk2-build.sh` | `./run.sh build`，再 `./run.sh make` |
| 修改 `Containerfile` 或 `scripts/` 的其他檔案 | `./run.sh build` |
| 修改 `work/edk2/` 的 EDK2 原始碼 | `./run.sh make` |
| 把自己的 `.efi` 放進 `work/esp/` | 結束 QEMU，再執行一次 `./run.sh gui` |
| 修改 `tests/` 或 `run.sh` | 不用重建 |

`work/` 可以一直保留，不必刪除；再次編譯時不會重新下載，也只編有變動的部分。使用 `RELEASE` 版時，`make` 要加上 `aarch64-ffa RELEASE`。

## run.sh 指令

| 指令 | 說明 |
|---|---|
| `./run.sh build` | 建立 `edk2-dev` 映像。改過 `Containerfile`、`scripts/` 或 `ffa/` 後要重跑 |
| `./run.sh make [aarch64-ffa] [DEBUG\|RELEASE\|NOOPT]` | 開容器跑 `edk2-build`，跑完自動離開。預設 `aarch64-ffa DEBUG`，build 類型也可用 `BUILD_TYPE` 指定 |
| `./run.sh qemu [aarch64-ffa] [DEBUG\|RELEASE\|NOOPT]` | 用 QEMU 啟動編好的韌體並進入 UEFI Shell。預設 `aarch64-ffa DEBUG` |
| `./run.sh gui [aarch64-ffa] [DEBUG\|RELEASE\|NOOPT]` | 同上，但在[瀏覽器視窗](#圖形視窗)並排顯示 UEFI Shell 與 DEBUG log |
| `./run.sh debug` | 在另一個終端機用 GDB 連到執行中的 `qemu` 或 `gui`，做[原始碼層級除錯](#原始碼層級除錯)。只支援 `NOOPT` 版 |
| `./run.sh test` | 執行環境驗證測試，有任何 FAIL 時結束碼非 0 |
| `./run.sh shell` | 開容器進入 bash，手動操作；`exit` 離開後容器自動刪除 |

容器以 `--rm` 執行：只有 `/work`（= 主機上的 `work/`）會保留，容器內其他變更離開即消失。

資源可用環境變數調整（預設 8 GB、4 CPU；Docker／Podman 可用的 CPU 較少時取較小值）：

```bash
CPUS=8 MEM=12g ./run.sh make
```

## 在容器內手動編譯

```bash
./run.sh shell
# 容器內：
cd /work/edk2 && source edksetup.sh
build -a AARCH64 -t GCC -p MdeModulePkg/MdeModulePkg.dsc
```

映像已設定 `GCC_AARCH64_PREFIX=aarch64-linux-gnu-`（只在 `Containerfile` 設定），不需另外 export。

## 環境驗證測試

```bash
./run.sh test                  # 完整測試（含 QEMU 開機，約數分鐘）
SKIP_QEMU=1 ./run.sh test      # 跳過 QEMU，只檢查環境與產物
```

`tests/` 是執行時掛載進容器的，改測試不用重建映像。log 放在 `work/test-logs/`。

| 區段 | 檢查內容 | 為什麼重要 |
|---|---|---|
| 1. 工具 | gcc、aarch64 gcc、iasl、python3、git、make、QEMU、GDB、websockify、編 Hafnium 用的 clang、gn、ninja | build 和開機測試的前提 |
| 2. AARCH64 toolchain | `GCC_AARCH64_PREFIX`、gcc 目標 | x86_64 主機需要 cross compiler |
| 3. Workspace | EDK2 版本 = 固定的 `EDK2_REF`、`tools_def` 有定義 `TOOLCHAIN`、`edk2-build` 參數不干擾 `edksetup.sh` | 可重現性；回歸測試 GCC5 改名與 Usage 問題 |
| 4. 參數 | 目標打錯時，`edk2-build` 在下載前就報錯；會採用 `BUILD_TYPE` | 否則打錯字要等整個下載完才知道，`BUILD_TYPE=RELEASE` 也會默默編成 DEBUG |
| 5. 產物 | `QEMU_FFA.fd` 存在且非空 | 交付物 |
| 6. 開機與 FF-A | 在 QEMU 從虛擬 FAT 磁碟啟動 build 出的 `Shell.efi`，執行 `FfaTest.efi`（直接發 SMC）、`FfaLibTest.efi` 與 `FfaLibTestDxe.efi`（用 `ArmFfaLib`）：查 FF-A 版本、用 UUID 找到 Secure Partition、收發 direct message，並確認 UEFI 不能冒充 Secure Partition 傳訊息；再執行 `FfaMemShare.efi` 測試記憶體分享、`FfaDirectMsg2.efi` 測試 direct message 2、`FfaMultiSp.efi` 測試兩個 Secure Partition 之間的隔離、`FfaMultiCore.efi` 測試多核心同時呼叫、`FfaStmmTest.efi` 測試呼叫 StandaloneMM；並確認 SPMC 是 Hafnium | 能編譯不代表能開機；TF-A、Hafnium、Secure Partition、manifest 與 EDK2 要全部接對才會通 |
| 7. 圖形視窗 | 用與瀏覽器相同的連線，確認 Shell 與 log 都會拒絕錯誤的密碼、畫面會更新、輸入的指令會由 UEFI Shell 執行，且 log 即時送到網頁 | 少了顯示或鍵盤的 driver，視窗仍會開啟，但沒有畫面或不能輸入 |
| 8. 原始碼層級除錯 | 只在 `NOOPT` 執行：用 GDB 讓同一個請求依序停在 UEFI、TF-A、Hafnium 與 Secure Partition 的原始碼，再停在 StandaloneMM 的 MM driver，並比對各層看到的資料；離開 GDB 後韌體繼續執行；並用與 VS Code 相同的方式連線與暫停 | 各層的載入位址來源不同；算錯時中斷點不會停，或停在不相干的程式碼 |
| 9. 攻擊防護 | 在執行中的韌體模擬攻擊，確認 CPU 會擋下（見[必須開啟的保護](#必須開啟的保護)） | 編譯選項有開不代表執行時有作用，而且少了保護，其他功能仍然正常，不會發現 |
| 10. 開機 log 存到磁碟 | 在 `DEBUG` 與 `NOOPT` 執行：比對磁碟上的 log 與序列埠；執行會永遠停住的 `BootLogTest.efi`，確認停住前的訊息已在磁碟上，且上一次開機的 log 有保留；在找到磁碟之前重新啟動，確認能取回那次的 log | 最需要 log 的時候是韌體當掉時，只在正常關機時存檔沒有幫助 |

可調變數（主機端設定即可轉傳）：`BUILD_TYPE`（預設 `DEBUG`）、`TOOLCHAIN`、`EDK2_REF`、`SKIP_QEMU`、`QEMU_TIMEOUT`（預設 180 秒）。

## FF-A（AARCH64）

韌體包含 [FF-A](https://developer.arm.com/documentation/den0077/latest)（Arm Firmware Framework for A-profile），讓 UEFI 能與安全世界的 Secure Partition 通訊。不修改 EDK2 原始碼。

| 位置 | 元件 | 來源 |
|---|---|---|
| EL3 | TF-A，內含 SPMD，在兩個世界之間轉送 FF-A 呼叫 | [TF-A](https://github.com/ARM-software/arm-trusted-firmware) `v2.16.0`，未修改 |
| S-EL2 | [Hafnium](https://hafnium.readthedocs.io/)，即 SPMC：管理 Secure Partition | [TF-Hafnium](https://github.com/TF-Hafnium/hafnium) `v2.16.0`，未修改；設定在 `ffa/hafnium/` |
| S-EL1 | 兩個測試用 Secure Partition（ID `0x8001`、`0x8002`），把訊息的 x3 反相後送回，也能反相共享記憶體或整個 direct message 2 的內容 | `ffa/sp/` |
| S-EL0 | EDK2 StandaloneMM（ID `0x8003`），內含一個測試用 MM driver | EDK2 未修改；平台設定與 driver 在 `ffa/FfaTestPkg/`，manifest 是 `ffa/sp/stmm.dts` |
| 非安全世界 | EDK2 `ArmVirtPkg/ArmVirtQemuKernel.dsc`，由 TF-A 載入 | `work/edk2`，未修改 |
| UEFI 測試程式 | `FfaTest.efi`、`FfaLibTest.efi`、`FfaLibTestDxe.efi`（DXE driver）、`FfaMemShare.efi`、`FfaDirectMsg2.efi`、`FfaMultiSp.efi`、`FfaMultiCore.efi`、`FfaStmmTest.efi` | `ffa/FfaTestPkg/` |

用 QEMU 開機到 UEFI Shell：

```bash
./run.sh qemu                  # RELEASE 版：./run.sh qemu aarch64-ffa RELEASE
# Shell 內執行：
#   fs0:FfaTest.efi               最後應印出 FFA_TEST_PASS
#   fs0:FfaLibTest.efi            最後應印出 FFA_LIB_TEST_PASS
#   load fs0:FfaLibTestDxe.efi    最後應印出 FFA_LIB_TEST_PASS
#   fs0:FfaMemShare.efi           最後應印出 FFA_MEM_SHARE_PASS
#   fs0:FfaDirectMsg2.efi         最後應印出 FFA_DIRECT_MSG2_PASS
#   fs0:FfaMultiSp.efi            最後應印出 FFA_MULTI_SP_PASS
#   load fs0:ArmPsciMpServicesDxe.efi
#   fs0:FfaMultiCore.efi          最後應印出 FFA_MULTI_CORE_PASS；要先執行上一行
#   load fs0:ArmMmCommunication.efi
#   fs0:FfaStmmTest.efi           最後應印出 FFA_STMM_PASS；要先執行上一行
```

`Ctrl-A` 再按 `X` 離開 QEMU。主機上的 `work/esp/` 就是 Shell 內的 `fs0:`，開機前把自己的 `.efi` 檔放進去即可執行。

### 圖形視窗

`./run.sh qemu` 的 DEBUG log 與 UEFI Shell 會混在同一個終端機。要分開看時，改用：

```bash
./run.sh gui                   # RELEASE 版：./run.sh gui aarch64-ffa RELEASE
```

用瀏覽器開啟指令印出的網址，網頁會分成兩半：

- 左半是 UEFI Shell，可以直接輸入指令。這裡不會出現 DEBUG log。拖曳它的右下角可以調整兩邊的寬度。
- 右半即時顯示 DEBUG log。往上捲動時會停在原處，捲回最底部就繼續跟著更新。韌體也會把 Shell 的輸出送到序列埠，所以 log 裡仍有 Shell 的內容。

其他：

- log 也存在 `work/qemu.log`，每次開機會重新寫入。
- 在執行指令的終端機按 `Ctrl-C` 結束 QEMU。

視窗使用主機的連接埠 6080，只綁定 `127.0.0.1`，其他電腦連不到；網址內的密碼每次開機都不同。UEFI 使用美式鍵盤配置，請先切換到英文輸入法。

### 開機 log 存到磁碟

`DEBUG` 與 `NOOPT` 版會自動把 UEFI 開機過程的 DEBUG log 存到開機磁碟，沒有接序列埠時也能查看：

| UEFI 內的檔案 | 主機上的檔案 | 內容 |
|---|---|---|
| `fs0:\BOOTLOG.TXT` | `work/esp/bootlog.txt` | 這次開機。重新啟動而沒有斷電時，開頭會先有上一次開機留在記憶體的 log |
| `fs0:\BOOTLOG.OLD` | `work/esp/bootlog.old` | 前一個 `BOOTLOG.TXT` |

磁碟在開機後段才能使用，所以 log 先放在記憶體（EDK2 內建的 `MemDebugLogLib`，2 MB），再由 `ffa/FfaTestPkg/BootLogLib/` 每秒把新增的部分存到磁碟。韌體卡住時，磁碟上最多只少最後約一秒；作業系統接手與重開機之前會再存一次。只會寫入有 `\EFI` 目錄的磁碟。

找到磁碟之前就卡住時，log 只在記憶體。這時**重新啟動，不要斷電**，下一次開機會把它放在 `BOOTLOG.TXT` 的開頭，兩次開機之間有 `===== BootLog: this boot =====` 分隔。在 QEMU 的做法：

- `./run.sh qemu`：按 `Ctrl-A` 再按 `C`，輸入 `system_reset`，再按一次 `Ctrl-A`、`C` 回到韌體的畫面。
- `./run.sh debug`：輸入 `monitor system_reset`。
- 結束 QEMU 等於斷電，記憶體的 log 會消失。`./run.sh gui` 請直接看 `work/qemu.log`。

限制：

- 只有 UEFI 的 `DEBUG` 訊息。TF-A、Hafnium、Secure Partition 與 StandaloneMM 直接輸出到序列埠，UEFI 讀不到；需要時請看 `./run.sh gui` 的 `work/qemu.log`，它包含全部。UEFI 最開頭在緩衝區準備好之前的一行，以及直接寫到序列埠的韌體版本，也不包含在內。
- 取回記憶體的 log，需要下一次開機能走到找到磁碟的階段。在實體機器上，還要重新啟動時不清除記憶體；CPU 快取中還沒寫回的最後幾行可能遺失。目前只在 QEMU 測試過。
- 韌體停在中斷關閉或高 TPL 的狀態時，最後一秒內的訊息也可能沒存到。
- 從記憶體取回的 log 最多 2 MB，超過時只有較新的部分。
- 每次開機最多存約 16 MB，避免寫滿磁碟。
- log 含有記憶體位址，而且沒有加密。`RELEASE` 版沒有 DEBUG 訊息，也不包含這個功能。
- 存檔會配置記憶體，所以開機程式第一次呼叫 `ExitBootServices` 可能失敗，需要照 UEFI 規範重新取得記憶體配置表再呼叫。

用在自己的平台時，把 `BootLogLib.inf` 附加到韌體內的 `BdsDxe.inf`，並設定 `MemDebugLogLib`，寫法見 `ffa/FfaTestPkg/FfaTestPkg.dsc`；記憶體緩衝區由 `StmmMemoryInitLib` 初始化並保留，換平台時要改成自己的做法。

### 原始碼層級除錯

在 C 原始碼設中斷點、單步執行、看變數與呼叫堆疊。FF-A 請求經過的每一層都可以，而且一次除錯就能從 UEFI 一路追到安全世界。

#### 用 VS Code

準備（只需一次）：

1. 安裝 [VS Code](https://code.visualstudio.com/docs/setup/linux)。在 Ubuntu 上下載 `.deb` 檔（arm64 主機選 Arm64 版），再執行 `sudo apt install ./<檔名>.deb`。
2. 用 VS Code 開啟本 repo 的資料夾（Ubuntu 上可在 repo 內執行 `code .`）。Windows 要先安裝 [WSL 擴充套件](https://marketplace.visualstudio.com/items?itemName=ms-vscode-remote.remote-wsl)，再用它開啟 WSL2 內的資料夾。
3. 右下角詢問是否安裝建議的擴充套件時，選擇安裝（[C/C++](https://marketplace.visualstudio.com/items?itemName=ms-vscode.cpptools)）。
4. 按 `Ctrl+Shift+B`（Mac 是 `Cmd+Shift+B`）編譯 `NOOPT` 版。它關閉 EDK2 的最佳化，單步與變數才會準確。

除錯：

1. 開啟 `ffa/FfaTestPkg/FfaMemShare.c`，在第 40 行的行號左邊點一下，出現紅點就是中斷點。
2. 按 `F5`。VS Code 會自動開機並連線；下方的狀態列變色時就可以開始。
3. 在下方的 Terminal 分頁按住 `Ctrl`（Mac 是 `Cmd`）點選網址，在瀏覽器的 Shell 輸入 `fs0:FfaMemShare.efi`。
4. VS Code 停在第 40 行，左邊顯示變數與呼叫堆疊。用上方的按鈕單步執行（`F10` 執行一行、`F11` 進入函式）或繼續（`F5`）。

- 執行中也可以新增中斷點。TF-A、Hafnium 與 EDK2 的原始碼在 `work/` 底下，一樣可以點行號。
- 停止（`Shift+F5`）會一併關閉 QEMU。修改程式後，先停止，再重新編譯，然後按 `F5`。
- 按「暫停」時常會停在其他核心的等待迴圈；在 Call Stack 選擇 `[1]` 就是 UEFI 使用的核心。
- `F5` 會自己開機，所以要先結束其他執行中的 `./run.sh gui`。

#### 用 GDB 指令

1. 編譯 `NOOPT` 版。它關閉 EDK2 的最佳化，單步與變數才會準確。輸出在 `work/ffa/NOOPT/`，不會影響 `DEBUG` 版：

   ```bash
   ./run.sh make aarch64-ffa NOOPT
   ```

2. 開機，等到出現 `Shell>`：

   ```bash
   ./run.sh gui aarch64-ffa NOOPT
   ```

3. 在另一個終端機連線。QEMU 會暫停，出現 `(gdb)`：

   ```bash
   ./run.sh debug
   ```

4. 設中斷點，再繼續執行。程式還沒載入也能先設，載入時會自動生效：

   ```
   (gdb) break FfaMemShareEntry
   (gdb) continue
   ```

5. 在 Shell 執行 `fs0:FfaMemShare.efi`，GDB 會停在它的第一行。

| GDB 指令 | 作用 |
|---|---|
| `layout src` | 顯示原始碼視窗；`Ctrl-X` 再按 `A` 關閉 |
| `next`、`step`、`finish` | 執行一行、進入函式、執行到函式返回 |
| `print *Message`、`info locals`、`bt` | 看變數、所有區域變數、呼叫堆疊 |
| `continue`；`Ctrl-C` | 繼續執行；暫停 |
| `monitor system_reset` | 重新開機，中斷點仍有效，用來除錯開機過程 |
| `quit` | 離開，韌體繼續執行 |

追蹤一個 FF-A 請求時，可以在每一層設中斷點：

| 層 | 中斷點 | 觸發方式 |
|---|---|---|
| UEFI | `break RequestInvert` | `fs0:FfaMemShare.efi` |
| TF-A（SPMD） | `break spmd_smc_handler if smc_fid == 0xC400006F` | 同上；`0xC400006F` 是 64 位元的 direct request |
| Hafnium | `break hvc_smc_handler if args.func == 0xC400006F` | 同上 |
| 測試用 Secure Partition | `break mem_invert` | 同上 |
| StandaloneMM 的 MM driver | `break TestHandler` | 先 `load fs0:ArmMmCommunication.efi`，再 `fs0:FfaStmmTest.efi` |
| StandaloneMM 的 MM Core | `break MmEntryPoint` | 同上 |

限制：

- TF-A 與 Hafnium 沒有 `NOOPT`，仍有最佳化，部分變數會顯示 `<optimized out>`。Hafnium 的許多函式已合併到呼叫端，用函式名稱設中斷點會找不到，請改用檔名與行號，例如 `break api.c:3318`。
- 要在 Shell 出現後才連線。要除錯更早的階段，連線後設好中斷點，再執行 `monitor system_reset`。TF-A 的 BL1 不包含在內。
- 暫停太久時，韌體內依時間判斷的逾時可能會發生。
- 同一時間只能有一個 `./run.sh debug` 或 VS Code 連線。

GDB 透過容器內的 unix socket 連線，不開網路連接埠；`DEBUG` 與 `RELEASE` 版不會開啟這個功能。

### 在自己的程式使用 ArmFfaLib

UEFI 應用程式與 DXE driver 都可以使用 EDK2 的 `ArmFfaLib`。它需要的設定在 `ffa/FfaTestPkg/FfaTestPkg.dsc`，這個檔案引用 `ArmVirtQemuKernel.dsc` 再加上設定，不修改 EDK2。

1. 把模組放進 `ffa/FfaTestPkg/`，可參考 `FfaLibTest.inf`（應用程式）或 `FfaLibTestDxe.inf`（DXE driver），並改用新的 `FILE_GUID`。
2. 在 `FfaTestPkg.dsc` 的 `[Components]` 加上它的 `.inf`。
3. 執行 `./run.sh build && ./run.sh make`。輸出在 `work/edk2/Build/ArmVirtQemuKernel-AArch64/DEBUG_GCC/AARCH64/`，把 `.efi` 複製到 `work/esp/` 後用 `./run.sh qemu` 開機執行；DXE driver 在 Shell 用 `load` 載入。

RX/TX buffer 每個系統只能登記一組，已由 `ArmFfaLib` 使用。需要 buffer 的呼叫請透過 `ArmFfaLib`，自己發 `FFA_RXTX_MAP` 會失敗。

### 範例：記憶體分享

direct message 只能用暫存器傳少量資料；資料較多時，可以把記憶體分享給 Secure Partition。`FfaMemShare.efi` 分享兩頁記憶體，由 Secure Partition 反相內容後再收回：

| 步驟 | 執行者 | FF-A 呼叫 | 程式碼 |
|---|---|---|---|
| 1. 分享記憶體，取得 handle | UEFI | `FFA_MEM_SHARE` | `ffa/FfaTestPkg/FfaTestSp.c` |
| 2. 傳送 handle | UEFI | `FFA_MSG_SEND_DIRECT_REQ` | 同上 |
| 3. 用 handle 取得記憶體，反相內容 | Secure Partition | `FFA_MEM_RETRIEVE_REQ` | `ffa/sp/ffa-test-sp-mem.c` |
| 4. 歸還記憶體 | Secure Partition | `FFA_MEM_RELINQUISH` | 同上 |
| 5. 收回記憶體，handle 失效 | UEFI | `FFA_MEM_RECLAIM` | `ffa/FfaTestPkg/FfaMemShare.c` |

UEFI 端使用 EDK2 的 `ArmFfaMemMgmtLib`，自己的程式也可以用。

### 範例：direct message 2（FF-A 1.2）

`FFA_MSG_SEND_DIRECT_REQ2` 能傳的資料比原本的 direct message 多，並用 UUID 指定服務，所以一個 Secure Partition 可以提供多個服務：

| | Direct message | Direct message 2 |
|---|---|---|
| 可傳資料 | 5 個暫存器（x3–x7） | 14 個暫存器（x4–x17） |
| 服務的 UUID | 無 | x2、x3 |
| `ArmFfaLib` 函式 | `ArmFfaLibMsgSendDirectReq` | `ArmFfaLibMsgSendDirectReq2` |

`FfaDirectMsg2.efi`（`ffa/FfaTestPkg/FfaDirectMsg2.c`）送出 14 個值，確認每個都被 Secure Partition 反相，再確認未知的 UUID 會被拒絕。接收端是 `ffa/sp/ffa-test-sp.S` 的 `message2`。自己的 Secure Partition 要使用時：

- manifest 的 `ffa-version` 要設為 1.2，`messaging-method` 要設定 bit 9。
- Hafnium 會拒絕不屬於該 partition 的 UUID。一個 partition 提供多個服務時，再由它依 x2、x3 分辨。

### 範例：多個 Secure Partition

`ffa-test-sp` 與 `ffa-test-sp2` 使用同一份程式碼，但各有自己的 UUID、manifest 與載入位址。`FfaMultiSp.efi`（`ffa/FfaTestPkg/FfaMultiSp.c`）驗證：

- 查詢清單列出兩者，ID 不同；分別傳 direct message 時，回答的都是指定的那一個。
- 記憶體只分享給其中一個時，另一個拿著同一個 handle 也不能取得。兩個方向都測。
- `ffa-test-sp` 能傳 direct message 給 `ffa-test-sp2`。
- 其中一個不經 FF-A，直接讀寫另一個的記憶體位址時，會被 Hafnium 擋下，資料也沒有改變。發動存取的一方會先在自己的頁表對應該位址，所以能擋下它的只有 Hafnium 的頁表（stage 2）。兩個方向都測。

要再加一個 Secure Partition：

1. 在 `ffa/sp/` 加上它的程式碼與 manifest。UUID 與載入位址不可重複；測試用的程式碼要求載入位址對齊 2 MB。
2. 在 `ffa/hafnium/spmc.dts` 加上 `vm4`，在 `ffa/hafnium/tb-fw-config.dts` 加上 UUID 與載入位址。
3. 在 `scripts/edk2-build.sh` 編譯它，並加進 `sp-layout.json`。

### 範例：多核心

QEMU 以 4 個 CPU 開機，UEFI 只使用開機核心，其他核心要透過 MP Services 啟動。韌體不含 MP Services，所以在 Shell 用 `load` 載入 EDK2 的 `ArmPsciMpServicesDxe.efi`；它需要的 CPU 清單由 `ffa/FfaTestPkg/MpCoreInfoHobLib/` 從 device tree 取得，EDK2 不用修改。自己的程式載入後也能使用 `EFI_MP_SERVICES_PROTOCOL`。

`FfaMultiCore.efi`（`ffa/FfaTestPkg/FfaMultiCore.c`）驗證：

- 每個核心輪流傳訊息給兩個 Secure Partition。
- 所有核心同時傳不同的資料給 `ffa-test-sp`，每個核心 2000 次，回覆沒有混到。
- 一個核心停在 Secure Partition 內時，另一個核心能不能進去：

| | `ffa-test-sp` | `ffa-test-sp2` |
|---|---|---|
| manifest 的 `execution-ctx-count` | 8，每個核心各一個 | 1，所有核心共用 |
| 另一個核心同時呼叫 | 正常執行 | 收到 `FFA_BUSY`，要自己重試 |

### 範例：StandaloneMM

[StandaloneMM](https://github.com/tianocore/edk2/tree/master/StandaloneMmPkg) 是 EDK2 在安全世界執行 MM driver 的環境，這裡讓它成為 Hafnium 管理的一個 Secure Partition。UEFI 用標準的 `EFI_MM_COMMUNICATION2_PROTOCOL` 呼叫，不需要自己處理 FF-A：

| 步驟 | 執行者 | 程式碼 |
|---|---|---|
| 1. 呼叫 `Communicate()`，帶上服務的 GUID 與資料 | UEFI 程式 | `ffa/FfaTestPkg/FfaStmmTest.c` |
| 2. 把資料放進共用緩衝區，用 direct message 通知 | EDK2 `ArmMmCommunication.efi`，在 Shell 用 `load` 載入 | EDK2 |
| 3. 檢查緩衝區位址，依 GUID 找到 MM driver | StandaloneMM | EDK2 |
| 4. 處理資料，直接寫回同一個緩衝區 | MM driver | `ffa/FfaTestPkg/FfaStmmTestMm.c` |

`FfaStmmTest.efi` 分別送出 16 byte 與用滿整個緩衝區（64 KB）的資料，確認每個 byte 都被反相，且 driver 的計數在兩次請求之間有保留。接著略過這個 protocol 直接發 FF-A 呼叫（例如給錯緩衝區位址），確認都會被拒絕並返回，之後的請求仍正常。`RELEASE` 版另外確認沒有 driver 登記的 GUID 不會被處理。

要加入自己的 MM driver：

1. 把模組放進 `ffa/FfaTestPkg/`，可參考 `FfaStmmTestMm.inf`，並改用新的 `FILE_GUID` 與服務 GUID。
2. 加進 `FfaTestStmm.dsc` 的 `[Components]` 與 `FfaTestStmm.fdf` 的 `[FV.STMM]`。
3. 執行 `./run.sh build && ./run.sh make`。

共用緩衝區在 `0x5fe00000`，要改位址或大小時，`ffa/sp/stmm.dts` 與 `ffa/FfaTestPkg/FfaTestPkg.dsc` 要一起改。

限制：

- 沒有 UEFI 變數服務；變數仍由原本的 driver 處理。
- 自己發 direct message 而被拒絕時，回覆的 x3 是負的 FF-A 錯誤碼；成功時是 `0xC4000061`。EDK2 原本用 Hafnium `v2.16.0` 不接受的 `FFA_ERROR` 回覆，呼叫的核心會永遠停住，所以由 `ffa/FfaTestPkg/StmmSvcLib/` 換掉。EDK2 的 `ArmMmCommunication.efi` 不檢查 x3。
- `DEBUG` 版的 StandaloneMM 收到沒有 driver 登記的 GUID 時會 ASSERT 並停住，所以這項只在 `RELEASE` 測試。MM driver 的處理函式回傳錯誤碼時也一樣，請把錯誤放在回覆的資料內。

### 必須開啟的保護

`./run.sh test` 會在下列元件執行到一半時改寫暫存器，讓 CPU 執行被竄改後的指令，確認發生預期的例外。任何一項被關掉，測試就會失敗：

| 元件 | PAuth：用沒有簽章的位址返回 | BTI：間接跳躍到不合法的進入點 | XN：執行 stack 上的資料 |
|---|---|---|---|
| TF-A BL31（EL3，4 個核心） | 必須擋下 | 必須擋下 | 必須擋下 |
| Hafnium（S-EL2，4 個核心） | 必須擋下 | 必須擋下 | 必須擋下 |
| StandaloneMM（S-EL0，MM Core 與 MM driver） | 必須擋下 | 必須擋下 | 必須擋下 |
| UEFI | 沒有啟用 | 沒有啟用 | 必須擋下 |
| 測試用 Secure Partition | 沒有啟用 | 沒有啟用 | 沒有啟用 |

沒有啟用的項目不影響測試結果，但每次測試都會印出來。UEFI 沒有 PAuth 與 BTI，是因為這版 EDK2 不會設定金鑰與頁表。測試不包含 TF-A 的 BL1、BL2，也不檢查金鑰的強度；TF-A 與 Hafnium 在 QEMU 平台的金鑰都不是真正的亂數，不可用於產品。

### FF-A 的限制

- 直接存取的測試涵蓋 CPU 讀寫另一個 Secure Partition 的記憶體；沒有測試執行那裡的程式碼、由裝置存取（DMA），以及存取 Hafnium、TF-A 或非安全世界的記憶體。
- QEMU 要用 `virtualization=on,gic-version=3,mte=on` 與支援 S-EL2 的 CPU（`./run.sh qemu` 已設定），最多 8 個 CPU；CI 測試 4 個。
- 測試用 Secure Partition 處理訊息時，非安全世界的中斷會等待（manifest 的 `ns-interrupts-action`）。自己的 Secure Partition 若執行較久而要允許中斷，呼叫端要處理 `FFA_INTERRUPT`，並用 `FFA_RUN` 讓它繼續。
- 測試涵蓋版本查詢、partition 查詢、direct message（兩種）與記憶體分享（`FFA_MEM_SHARE`）；`FFA_MEM_LEND` 與 notification 沒有測試。
- 測試用 Secure Partition 只能在開機核心處理共享記憶體，且只能存取 QEMU 的前 1 GB RAM（`./run.sh qemu` 的設定就是 1 GB）。
- 自己的 DXE driver 由 Shell 載入，不會放進韌體；要在開機過程中自動執行，需另外提供 FDF，這裡沒有包含；也可以像 `BootLogLib` 一樣，寫成 library 附加到韌體內的 driver。

## edk2-build 環境變數

可在主機端設定（`run.sh` 會用 `--env` 轉傳進容器），或在 `./run.sh shell` 內設定：

| 變數 | 預設 | 說明 |
|---|---|---|
| `EDK2_REF` | `edk2-stable202608` | 指定 tag、branch 或 commit 編號（commit 編號會下載完整歷史）；設為空字串（`EDK2_REF=`）= 預設分支。只在第一次 clone 時生效；現有原始碼版本不同時，`edk2-build` 會警告並沿用現有版本 |
| `TOOLCHAIN` | `GCC` | 舊版 EDK2 用 `GCC5` |
| `EDK2_DIR` | `/work/edk2` | 原始碼位置（容器內的路徑）。請放在 `/work` 底下，否則容器結束後會消失 |
| `JOBS` | `nproc` | 平行編譯數 |

```bash
EDK2_REF=edk2-stable202605 ./run.sh make   # 主機端
TOOLCHAIN=GCC5 edk2-build                      # 容器內（僅適用仍有 GCC5 的舊版 EDK2）
```

要換 EDK2 版本：刪掉 `work/edk2` 後重跑（先備份自己的修改）。在 `work/edk2` 內自行 `git checkout` 再更新 submodule 的做法不可靠：從 `edk2-stable202608` 換到 `edk2-stable202605` 時，openssl 的 submodule 會更新失敗。

### 取得完整的 EDK2 歷史

為了縮小下載，`edk2-build` 第一次只抓指定版本，不含 git 歷史（約 2.4 GB；完整歷史約 5 GB）。需要看舊的 commit、`git blame` 或切換 branch 時，執行以下指令補抓全部：

```bash
cd work/edk2
git remote set-branches origin '*'
git fetch --no-recurse-submodules --unshallow --tags
# 所有 submodule 的歷史，約需數分鐘；只需要 EDK2 本身時可略過
git submodule foreach --recursive 'test "$(git rev-parse --is-shallow-repository)" = false || git fetch --no-recurse-submodules --unshallow --tags'
```

補抓不會改變目前的版本或你的修改。中斷後可以重跑；若第三行顯示 `--unshallow on a complete repository does not make sense`，代表 EDK2 本身已經完整，接著執行下一步即可。

## 疑難排解

| 症狀 | 原因 / 解法 |
|---|---|
| `source edksetup.sh` 印出 Usage 就結束 | 腳本參數被傳給 `edksetup.sh`；`edk2-build` 已在 source 前 `set --` 處理 |
| `Tool chain [GCC5] is not defined` | 新版 EDK2 已改名為 `GCC`（目前預設） |
| 改了 `scripts/edk2-build.sh` 沒生效 | 腳本是在建映像時複製進去的，要重跑 `./run.sh build` |
| `zsh: permission denied: ./run.sh` | 執行權限遺失，執行 `chmod +x run.sh scripts/edk2-build.sh` |
| 連不上 Docker socket，出現 `permission denied`（Linux） | 目前使用者沒有 Docker 權限，請照 [Ubuntu](#ubuntu) 的步驟 4、5 操作 |
| 換過基礎映像後出現 `No rule to make target '/usr/lib/gcc/.../include/stddef.h'` | 舊編譯器留下的檔案。執行 `./run.sh shell`，再執行 `make -C /work/edk2/BaseTools clean && rm -rf /work/edk2/Build` |
| clone / build 在掛載目錄出現權限或檔名錯誤 | macOS 檔案系統不分大小寫且透過共享掛載，可改把原始碼放在容器內部 |

## 授權

本 repo 的腳本與文件以 [MIT License](LICENSE) 授權。

`edk2-build` 下載的 EDK2 原始碼（`work/edk2`，不在本 repo 內）依其自身授權，主要為 BSD-2-Clause-Patent，詳見 EDK2 的 `License.txt`。
