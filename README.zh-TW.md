# edk2-container

[English](README.md) | **繁體中文**

在 macOS、Linux 與 Windows（WSL2）上用容器建置 [EDK2](https://github.com/tianocore/edk2) UEFI 韌體的開發環境。

- 映像：Ubuntu 24.04（arm64 與 x86_64 主機皆為原生）
- AARCH64：用 `aarch64-linux-gnu-gcc` 編 `ArmVirtPkg/ArmVirtQemu.dsc`
- X64：用 `x86_64-linux-gnu-gcc` 編 `OvmfPkg/OvmfPkgX64.dsc`
- 兩者中與主機架構不同的那個，會以 cross compiler 安裝
- 內含 `qemu-system-x86_64` / `qemu-system-aarch64` 可直接開機測試

## 已驗證環境

- 2026-12-25：EDK2 `edk2-stable202608`，toolchain `GCC`，x86_64 Linux 主機，`./run.sh test` 23 項全部通過（含兩種架構的 QEMU 開機）
  - Docker 29.10.2：`DEBUG`
  - Podman 4.9.3（rootless）：`RELEASE`
- 尚未驗證：arm64 主機搭配目前的映像、macOS 上的 Docker／Podman、Windows（WSL2）
- 2026-11-22（舊版，使用已[移除](docs/apple-container.md)的 Apple `container`）：EDK2 `edk2-stable202608`，toolchain `GCC`，`DEBUG` 與 `RELEASE` 皆通過 `./run.sh test` 21 項（含 X64、AARCH64 在 QEMU 開機到 UEFI Shell 並執行 `startup.nsh`）
  - Apple `container` CLI 1.7.1（commit `a15b460`）、Apple Silicon Mac
  - 基底映像 `ubuntu:24.04`（`sha256:9c7f200c07e3d4a03e7249d2c16bf66a51120fb876aa2242cf31451412543289`）

> 備註：`Containerfile` 使用 `ubuntu:24.04` tag 而非固定 digest，重建時會取得較新的套件與安全更新，但結果可能與上述驗證時不同。
> 若需完全可重現，可改為 `FROM docker.io/library/ubuntu:24.04@sha256:9c7f200c07e3d4a03e7249d2c16bf66a51120fb876aa2242cf31451412543289`。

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

目前不支援 Apple `container`，原因與加回方式見 [docs/apple-container.md](docs/apple-container.md)。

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
├── scripts/
│   └── edk2-build.sh      # 容器內的 edk2-build 指令
├── tests/
│   └── env-test.sh        # 環境驗證測試（./run.sh test）
└── work/                  # 掛載到容器 /work（不進 git）
    └── edk2/              # EDK2 原始碼與 Build/ 輸出
```

## 快速開始

```bash
./run.sh build          # 建立 edk2-dev 映像
./run.sh make all       # 第一次會 clone EDK2 + 編 BaseTools，再編 X64 與 AARCH64
```

輸出：

| 架構 | 檔案 |
|---|---|
| X64 | `work/edk2/Build/OvmfX64/DEBUG_GCC/FV/OVMF.fd` |
| AARCH64 | `work/edk2/Build/ArmVirtQemu-AArch64/DEBUG_GCC/FV/QEMU_EFI.fd` |

## run.sh 指令

| 指令 | 說明 |
|---|---|
| `./run.sh build` | 建立 `edk2-dev` 映像。改過 `Containerfile` 或 `scripts/` 後要重跑 |
| `./run.sh make [x64\|aarch64\|all] [DEBUG\|RELEASE]` | 開容器跑 `edk2-build`，跑完自動離開。預設 `all DEBUG` |
| `./run.sh test` | 執行環境驗證測試，有任何 FAIL 時結束碼非 0 |
| `./run.sh shell` | 開容器進入 bash，手動操作；`exit` 離開後容器自動刪除 |

容器以 `--rm` 執行：只有 `/work`（= 主機上的 `work/`）會保留，容器內其他變更離開即消失。

資源可用環境變數調整（預設 8 GB、4 CPU；Docker／Podman 可用的 CPU 較少時取較小值）：

```bash
CPUS=8 MEM=12g ./run.sh make all
```

## 在容器內手動編譯

```bash
./run.sh shell
# 容器內：
cd /work/edk2 && source edksetup.sh
build -a X64     -t GCC -p MdeModulePkg/MdeModulePkg.dsc
build -a AARCH64 -t GCC -p MdeModulePkg/MdeModulePkg.dsc
```

映像已設定 `GCC_BIN=x86_64-linux-gnu-` 與 `GCC_AARCH64_PREFIX=aarch64-linux-gnu-`（只在 `Containerfile` 設定），兩種架構都不需另外 export。

## 環境驗證測試

```bash
./run.sh test                  # 完整測試（含 QEMU 開機，約數分鐘）
SKIP_QEMU=1 ./run.sh test      # 跳過 QEMU，只檢查環境與產物
```

`tests/` 是執行時掛載進容器的，改測試不用重建映像。log 放在 `work/test-logs/`。

| 區段 | 檢查內容 | 為什麼重要 |
|---|---|---|
| 1. 工具 | gcc、x86_64 gcc、aarch64 gcc、nasm、iasl、python3、git、make、QEMU | build 和開機測試的前提 |
| 2. X64 toolchain | `GCC_BIN`、gcc 目標、接受 `-m64 -mno-red-zone` | 回歸測試：避免 `-m64` 錯誤再次出現 |
| 2b. AARCH64 toolchain | `GCC_AARCH64_PREFIX`、gcc 目標 | x86_64 主機需要 cross compiler |
| 3. Workspace | EDK2 版本 = 固定的 `EDK2_REF`、`tools_def` 有定義 `TOOLCHAIN`、`edk2-build` 參數不干擾 `edksetup.sh` | 可重現性；回歸測試 GCC5 改名與 Usage 問題 |
| 4. 產物 | `OVMF.fd`、`QEMU_EFI.fd` 存在且非空 | 交付物 |
| 5. 開機 | X64 / AARCH64 在 QEMU 從虛擬 FAT 磁碟啟動 build 出的 `Shell.efi`，執行 `startup.nsh` 印出標記後關機 | 能編譯不代表能開機。新版 EDK2 內建 Shell 不會自動開機（commit `896907b53b`），所以改由磁碟啟動 |

可調變數（主機端設定即可轉傳）：`BUILD_TYPE`（預設 `DEBUG`）、`TOOLCHAIN`、`EDK2_REF`、`SKIP_QEMU`、`QEMU_TIMEOUT`（預設 180 秒）。

## 用 QEMU 測試

新版 EDK2（commit `896907b53b`）內建的 UEFI Shell **不會自動開機**，直接用 `-bios` 開機會停在
`BdsDxe: No bootable option or device was found.`。要進 Shell，用虛擬 FAT 磁碟啟動 build 出的 `Shell.efi`（與 `./run.sh test` 相同做法，已驗證）：

```bash
./run.sh shell
# 容器內：
B=/work/edk2/Build

# X64
mkdir -p /tmp/esp/EFI/BOOT && cp $B/OvmfX64/DEBUG_GCC/X64/Shell.efi /tmp/esp/EFI/BOOT/BOOTX64.EFI
qemu-system-x86_64 -nographic -m 512 -net none \
  -bios $B/OvmfX64/DEBUG_GCC/FV/OVMF.fd \
  -drive if=none,id=esp,format=raw,file=fat:rw:/tmp/esp -device virtio-blk-pci,drive=esp

# AARCH64
mkdir -p /tmp/esp-aa64/EFI/BOOT && cp $B/ArmVirtQemu-AArch64/DEBUG_GCC/AARCH64/Shell.efi /tmp/esp-aa64/EFI/BOOT/BOOTAA64.EFI
qemu-system-aarch64 -nographic -M virt -cpu cortex-a57 -m 1024 -net none \
  -bios $B/ArmVirtQemu-AArch64/DEBUG_GCC/FV/QEMU_EFI.fd \
  -drive if=none,id=esp,format=raw,file=fat:rw:/tmp/esp-aa64 -device virtio-blk-pci,drive=esp
```

放進 `/tmp/esp` 的其他 `.efi` 檔，在 Shell 內用 `fs0:` 切換後即可執行。
另一種方式（未驗證）：看到 `Press any key to enter the Boot Manager Menu` 時按任意鍵，從選單選 `EFI Internal Shell`。

`Ctrl-A` 再按 `X` 離開 QEMU。RELEASE 版把路徑中的 `DEBUG_GCC` 換成 `RELEASE_GCC`。

## edk2-build 環境變數

可在主機端設定（`run.sh` 會用 `--env` 轉傳進容器），或在 `./run.sh shell` 內設定：

| 變數 | 預設 | 說明 |
|---|---|---|
| `EDK2_REF` | `edk2-stable202608` | 指定 tag/branch；設為空字串（`EDK2_REF=`）= 預設分支。只在第一次 clone 時生效；現有原始碼版本不同時，`edk2-build` 會警告並沿用現有版本 |
| `TOOLCHAIN` | `GCC` | 舊版 EDK2 用 `GCC5` |
| `EDK2_DIR` | `/work/edk2` | 原始碼位置（容器內的路徑）。請放在 `/work` 底下，否則容器結束後會消失 |
| `JOBS` | `nproc` | 平行編譯數 |

```bash
EDK2_REF=edk2-stable202605 ./run.sh make all   # 主機端
TOOLCHAIN=GCC5 edk2-build all                  # 容器內（僅適用仍有 GCC5 的舊版 EDK2）
```

要換 EDK2 版本：刪掉 `work/edk2` 後重跑，或在 `work/edk2` 內自行 `git checkout` + `git submodule update --init --recursive`。

## 疑難排解

| 症狀 | 原因 / 解法 |
|---|---|
| `source edksetup.sh` 印出 Usage 就結束 | 腳本參數被傳給 `edksetup.sh`；`edk2-build` 已在 source 前 `set --` 處理 |
| `Tool chain [GCC5] is not defined` | 新版 EDK2 已改名為 `GCC`（目前預設） |
| X64 出現 `gcc: unrecognized command-line option '-m64'` | 用到 arm64 gcc；確認 `echo $GCC_BIN` 為 `x86_64-linux-gnu-`，必要時重跑 `./run.sh build` |
| 改了 `scripts/edk2-build.sh` 沒生效 | 腳本是在建映像時複製進去的，要重跑 `./run.sh build` |
| `zsh: permission denied: ./run.sh` | 執行權限遺失，執行 `chmod +x run.sh scripts/edk2-build.sh` |
| 連不上 Docker socket，出現 `permission denied`（Linux） | 目前使用者沒有 Docker 權限，請參考 Docker 的「Linux post-installation steps」 |
| clone / build 在掛載目錄出現權限或檔名錯誤 | macOS 檔案系統不分大小寫且透過共享掛載，可改把原始碼放在容器內部 |

## 授權

本 repo 的腳本與文件以 [MIT License](LICENSE) 授權。

`edk2-build` 下載的 EDK2 原始碼（`work/edk2`，不在本 repo 內）依其自身授權，主要為 BSD-2-Clause-Patent，詳見 EDK2 的 `License.txt`。
