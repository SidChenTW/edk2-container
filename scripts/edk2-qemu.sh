#!/usr/bin/env bash
# 用 QEMU 啟動編好的韌體並進入 UEFI Shell。用法: edk2-qemu [aarch64-ffa] [DEBUG|RELEASE]
# 離開 QEMU：Ctrl-A 再按 X
# QEMU_GUI=1（./run.sh gui）：瀏覽器視窗分成兩半，顯示 UEFI Shell 與 DEBUG log；離開：Ctrl-C
set -euo pipefail
TARGET=${1:-aarch64-ffa}
BUILD_TYPE=${2:-${BUILD_TYPE:-DEBUG}}
if [ "$TARGET" != aarch64-ffa ]; then echo "未知目標: $TARGET (aarch64-ffa)" >&2; exit 1; fi

EDK2_DIR=${EDK2_DIR:-/work/edk2}
TOOLCHAIN=${TOOLCHAIN:-GCC}
ESP_DIR=${ESP_DIR:-/work/esp}   # 內容會成為 UEFI 內的 fs0:
FFA_DIR=/work/ffa/$BUILD_TYPE
FD=$FFA_DIR/QEMU_FFA.fd
FLASH_IMG=${FLASH_IMG:-$FFA_DIR/flash.img}   # 安全 flash：開頭是韌體，最後是 UEFI 變數，重開機後保留
SHELL_EFI=$EDK2_DIR/Build/ArmVirtQemuKernel-AArch64/${BUILD_TYPE}_${TOOLCHAIN}/AARCH64/Shell.efi

for f in "$FD" "$FFA_DIR"/{Ffa{Test,LibTest,LibTestDxe,MemShare,DirectMsg2,MultiSp,MultiCore,StmmTest,VariableTest},ArmPsciMpServicesDxe}.efi "$SHELL_EFI"; do
  if [ ! -s "$f" ]; then echo "錯誤：找不到 $f，請先執行 ./run.sh make aarch64-ffa $BUILD_TYPE" >&2; exit 1; fi
done

# 新版 EDK2（commit 896907b53b）把內建 Shell 改為 APP 類別、不自動開機，
# 所以用 QEMU 虛擬 FAT 磁碟，把 build 出來的 Shell.efi 放成可移除媒體的預設開機檔
mkdir -p "$ESP_DIR/EFI/BOOT"
cp "$SHELL_EFI" "$ESP_DIR/EFI/BOOT/BOOTAA64.EFI"
cp "$FFA_DIR"/{Ffa{Test,LibTest,LibTestDxe,MemShare,DirectMsg2,MultiSp,MultiCore,StmmTest,VariableTest},ArmPsciMpServicesDxe}.efi "$ESP_DIR/"

# QEMU 要求映像與 flash 一樣是 64 MB（稀疏檔，不會真的佔用）。每次都更新韌體，不動後面的變數
truncate -s 64M "$FLASH_IMG"
dd if="$FD" of="$FLASH_IMG" conv=notrunc status=none

if [ "${QEMU_GUI:-0}" = 1 ]; then
  LOG=${QEMU_LOG:-/work/qemu.log}
  # 任何網頁都能連到本機的連接埠，所以除了 run.sh 只綁定 127.0.0.1，還要每次產生密碼（VNC 最多 8 個字元）。
  # 密碼放在檔案與網址的 # 之後，不會出現在程序清單或伺服器紀錄
  dir=$(mktemp -d)
  password=$(python3 -c 'import secrets, string; print("".join(secrets.choice(string.ascii_letters + string.digits) for _ in range(8)), end="")')
  printf %s "$password" > "$dir/password"
  : > "$LOG"   # 避免網頁先顯示上一次開機的 log
  python3 /usr/local/lib/edk2-gui/edk2-gui.py "$dir/vnc" "$dir/password" "$LOG" >"$dir/gui.log" 2>&1 &
  CONSOLE=(-display none -monitor none -serial "file:$LOG"
    -object "secret,id=vnc,file=$dir/password" -vnc "unix:$dir/vnc,password-secret=vnc"
    -device "virtio-gpu-pci,xres=800,yres=600" -device qemu-xhci -device usb-kbd)
  echo "用瀏覽器開啟 http://127.0.0.1:6080/#password=$password"
  echo "左半是 UEFI Shell，右半是 DEBUG log；log 也存在主機上的 work/qemu.log"
  echo "按 Ctrl-C 結束 QEMU"
else
  CONSOLE=(-nographic)
fi

# Hafnium 需要 S-EL2（virtualization=on 與支援的 CPU）、GICv3 與 MTE；CPU 最多 8 個，這裡用 4 個
exec qemu-system-aarch64 -M virt,secure=on,virtualization=on,gic-version=3,mte=on -cpu neoverse-n2 -smp 4 -m 1024 "${CONSOLE[@]}" -net none \
  -drive if=pflash,unit=0,format=raw,file="$FLASH_IMG" \
  -drive if=none,id=esp,format=raw,file=fat:rw:"$ESP_DIR" -device virtio-blk-pci,drive=esp
