#!/usr/bin/env bash
# 用 QEMU 啟動編好的韌體並進入 UEFI Shell。用法: edk2-qemu [aarch64-ffa] [DEBUG|RELEASE]
# 離開 QEMU：Ctrl-A 再按 X
set -euo pipefail
TARGET=${1:-aarch64-ffa}
BUILD_TYPE=${2:-${BUILD_TYPE:-DEBUG}}
if [ "$TARGET" != aarch64-ffa ]; then echo "未知目標: $TARGET (aarch64-ffa)" >&2; exit 1; fi

EDK2_DIR=${EDK2_DIR:-/work/edk2}
TOOLCHAIN=${TOOLCHAIN:-GCC}
ESP_DIR=${ESP_DIR:-/work/esp}   # 內容會成為 UEFI 內的 fs0:
FFA_DIR=/work/ffa/$BUILD_TYPE
FD=$FFA_DIR/QEMU_FFA.fd
SHELL_EFI=$EDK2_DIR/Build/ArmVirtQemuKernel-AArch64/${BUILD_TYPE}_${TOOLCHAIN}/AARCH64/Shell.efi

for f in "$FD" "$FFA_DIR"/{Ffa{Test,LibTest,LibTestDxe,MemShare,DirectMsg2,MultiSp,MultiCore,StmmTest},ArmPsciMpServicesDxe,ArmMmCommunication}.efi "$SHELL_EFI"; do
  if [ ! -s "$f" ]; then echo "錯誤：找不到 $f，請先執行 ./run.sh make aarch64-ffa $BUILD_TYPE" >&2; exit 1; fi
done

# 新版 EDK2（commit 896907b53b）把內建 Shell 改為 APP 類別、不自動開機，
# 所以用 QEMU 虛擬 FAT 磁碟，把 build 出來的 Shell.efi 放成可移除媒體的預設開機檔
mkdir -p "$ESP_DIR/EFI/BOOT"
cp "$SHELL_EFI" "$ESP_DIR/EFI/BOOT/BOOTAA64.EFI"
cp "$FFA_DIR"/{Ffa{Test,LibTest,LibTestDxe,MemShare,DirectMsg2,MultiSp,MultiCore,StmmTest},ArmPsciMpServicesDxe,ArmMmCommunication}.efi "$ESP_DIR/"
# Hafnium 需要 S-EL2（virtualization=on 與支援的 CPU）、GICv3 與 MTE；CPU 最多 8 個，這裡用 4 個
exec qemu-system-aarch64 -M virt,secure=on,virtualization=on,gic-version=3,mte=on -cpu neoverse-n2 -smp 4 -m 1024 -bios "$FD" -nographic -net none \
  -drive if=none,id=esp,format=raw,file=fat:rw:"$ESP_DIR" -device virtio-blk-pci,drive=esp
