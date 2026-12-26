# edk2-container

[English](README.md) | **繁體中文**

在 macOS、Linux 與 Windows（WSL2）上用容器建置 [EDK2](https://github.com/tianocore/edk2) AARCH64 UEFI 韌體的開發環境，內含 [FF-A](#ff-aaarch64)。

- 映像：Ubuntu 26.04 LTS（arm64 與 x86_64 主機皆為原生）
- 用 `aarch64-linux-gnu-gcc` 編 `ArmVirtPkg/ArmVirtQemuKernel.dsc`，由 TF-A 載入；x86_64 主機使用 cross compiler
- 內含 `qemu-system-aarch64`，可直接開機測試

## 已驗證環境

每個 PR 都會由 CI 執行 `./run.sh test`（17 項，含 QEMU 開機與 FF-A 測試），使用 EDK2 `edk2-stable202608`、toolchain `GCC`：

| 主機 | Docker | Podman |
|---|---|---|
| Linux x86_64 | `DEBUG` | `RELEASE` |
| Linux arm64 | `DEBUG` | `RELEASE` |
| Windows x86_64（WSL2 Ubuntu 26.04 內的 Docker／Podman） | `DEBUG` | `RELEASE` |

尚未驗證：macOS 上的 Docker／Podman、Windows 上的 Docker Desktop。

> 備註：`Containerfile` 以 digest 固定基礎映像，Dependabot 每月會開 PR 提議更新，並由 CI 驗證。用 `apt-get` 安裝的套件沒有固定版本，重建映像時仍可能取得較新的版本。

## 需求

| 主機 | 容器工具 |
|---|---|
| macOS | Docker 或 Podman |
| Linux | Docker 或 Podman |
| Windows | Docker Desktop 搭配 WSL2；所有指令都在 WSL2 的 Linux 內執行 |

`run.sh` 會依序使用第一個找到的工具：`docker`、`podman`。可用 `CONTAINER_ENGINE` 指定：

```bash
CONTAINER_ENGINE=podman ./run.sh build
```

### Windows

1. 安裝 WSL2 與一個 Linux 發行版（例如 Ubuntu），以及 Docker Desktop。
2. 在 Docker Desktop 的 Settings > Resources > WSL integration 開啟該發行版。
3. 開啟 WSL2 終端機，把本 repo clone 到 Linux 檔案系統（例如 `~/edk2-container`），不要放在 `/mnt/c` 底下，否則編譯會慢很多。
4. 接著照下方「快速開始」操作。

預設的 8 GB 可能超過 WSL2 可用的記憶體，必要時用 `MEM=6g` 調低。

## 目錄結構

```
edk2-container/
├── Containerfile          # 映像定義
├── run.sh                 # 主機端入口
├── LICENSE                # MIT
├── ffa/                   # 測試用 Secure Partition 與 UEFI 測試程式
├── scripts/
│   └── edk2-build.sh      # 容器內的 edk2-build 指令
├── tests/
│   └── env-test.sh        # 環境驗證測試（./run.sh test）
└── work/                  # 掛載到容器 /work（不進 git）
    ├── edk2/              # EDK2 原始碼與 Build/ 輸出
    ├── tf-a-<版本>/       # TF-A 原始碼
    └── ffa/               # 韌體輸出
```

## 快速開始

```bash
./run.sh build          # 建立 edk2-dev 映像
./run.sh make           # 第一次會 clone EDK2 與 TF-A，並編 BaseTools，再編韌體
./run.sh test           # 在 QEMU 開機並測試 FF-A
```

輸出：`work/ffa/DEBUG/QEMU_FFA.fd`

## run.sh 指令

| 指令 | 說明 |
|---|---|
| `./run.sh build` | 建立 `edk2-dev` 映像。改過 `Containerfile`、`scripts/` 或 `ffa/` 後要重跑 |
| `./run.sh make [aarch64-ffa] [DEBUG\|RELEASE]` | 開容器跑 `edk2-build`，跑完自動離開。預設 `aarch64-ffa DEBUG`，build 類型也可用 `BUILD_TYPE` 指定 |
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
| 1. 工具 | gcc、aarch64 gcc、iasl、python3、git、make、QEMU | build 和開機測試的前提 |
| 2. AARCH64 toolchain | `GCC_AARCH64_PREFIX`、gcc 目標 | x86_64 主機需要 cross compiler |
| 3. Workspace | EDK2 版本 = 固定的 `EDK2_REF`、`tools_def` 有定義 `TOOLCHAIN`、`edk2-build` 參數不干擾 `edksetup.sh` | 可重現性；回歸測試 GCC5 改名與 Usage 問題 |
| 4. 參數 | 目標打錯時，`edk2-build` 在下載前就報錯；會採用 `BUILD_TYPE` | 否則打錯字要等整個下載完才知道，`BUILD_TYPE=RELEASE` 也會默默編成 DEBUG |
| 5. 產物 | `QEMU_FFA.fd` 存在且非空 | 交付物 |
| 6. 開機與 FF-A | 在 QEMU 從虛擬 FAT 磁碟啟動 build 出的 `Shell.efi`，執行 `FfaTest.efi`：查 FF-A 版本、用 UUID 找到 Secure Partition、收發 direct message | 能編譯不代表能開機；TF-A、Secure Partition、manifest 與 EDK2 要全部接對才會通 |

可調變數（主機端設定即可轉傳）：`BUILD_TYPE`（預設 `DEBUG`）、`TOOLCHAIN`、`EDK2_REF`、`SKIP_QEMU`、`QEMU_TIMEOUT`（預設 180 秒）。

## FF-A（AARCH64）

韌體包含 [FF-A](https://developer.arm.com/documentation/den0077/latest)（Arm Firmware Framework for A-profile），讓 UEFI 能與安全世界的 Secure Partition 通訊。不修改 EDK2 原始碼。

| 位置 | 元件 | 來源 |
|---|---|---|
| EL3 | TF-A，內含 SPMD 與 SPMC（FF-A 的實作） | [TF-A](https://github.com/ARM-software/arm-trusted-firmware) `v2.16.0`，未修改 |
| S-EL1 | 測試用 Secure Partition（ID `0x8001`），把訊息的 x3 反相後送回 | `ffa/sp/` |
| 非安全世界 | EDK2 `ArmVirtPkg/ArmVirtQemuKernel.dsc`，由 TF-A 載入 | `work/edk2`，未修改 |
| UEFI 應用程式 | `FfaTest.efi` | `ffa/FfaTestPkg/` |

手動開機（QEMU 必須加上 `secure=on`）。新版 EDK2（commit `896907b53b`）內建的 UEFI Shell 不會自動開機，所以改從虛擬 FAT 磁碟啟動 build 出的 `Shell.efi`：

```bash
./run.sh shell
# 容器內：
mkdir -p /tmp/esp-ffa/EFI/BOOT && cp /work/ffa/DEBUG/FfaTest.efi /tmp/esp-ffa/
cp /work/edk2/Build/ArmVirtQemuKernel-AArch64/DEBUG_GCC/AARCH64/Shell.efi /tmp/esp-ffa/EFI/BOOT/BOOTAA64.EFI
qemu-system-aarch64 -nographic -M virt,secure=on -cpu cortex-a57 -m 1024 -net none \
  -bios /work/ffa/DEBUG/QEMU_FFA.fd \
  -drive if=none,id=esp,format=raw,file=fat:rw:/tmp/esp-ffa -device virtio-blk-pci,drive=esp
# Shell 內執行 fs0:FfaTest.efi，最後應印出 FFA_TEST_PASS
```

`Ctrl-A` 再按 `X` 離開 QEMU。RELEASE 版把路徑中的 `DEBUG` 換成 `RELEASE`。

限制：

- TF-A 的 EL3 SPMC 只支援一個 S-EL1 Secure Partition。要同時跑多個，需改用 S-EL2 的 SPMC（例如 Hafnium），這裡沒有包含。
- 測試涵蓋版本查詢、partition 查詢與 direct message；記憶體分享（`FFA_MEM_SHARE` 等）與 notification 沒有測試。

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
| 連不上 Docker socket，出現 `permission denied`（Linux） | 目前使用者沒有 Docker 權限，請參考 Docker 的「Linux post-installation steps」 |
| 換過基礎映像後出現 `No rule to make target '/usr/lib/gcc/.../include/stddef.h'` | 舊編譯器留下的檔案。執行 `./run.sh shell`，再執行 `make -C /work/edk2/BaseTools clean && rm -rf /work/edk2/Build` |
| clone / build 在掛載目錄出現權限或檔名錯誤 | macOS 檔案系統不分大小寫且透過共享掛載，可改把原始碼放在容器內部 |

## 授權

本 repo 的腳本與文件以 [MIT License](LICENSE) 授權。

`edk2-build` 下載的 EDK2 原始碼（`work/edk2`，不在本 repo 內）依其自身授權，主要為 BSD-2-Clause-Patent，詳見 EDK2 的 `License.txt`。
