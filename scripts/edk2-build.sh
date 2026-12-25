#!/usr/bin/env bash
# 用法: edk2-build [x64|aarch64|all] [DEBUG|RELEASE]
set -euo pipefail
TARGET_ARCH=${1:-all}
BUILD_TYPE=${2:-DEBUG}
EDK2_DIR=${EDK2_DIR:-/work/edk2}
EDK2_REF_SET=${EDK2_REF+1}
EDK2_REF=${EDK2_REF-edk2-stable202608}   # 固定版本；設空字串 = 預設分支（master）
TOOLCHAIN=${TOOLCHAIN:-GCC}       # 舊版 EDK2 可設 TOOLCHAIN=GCC5
JOBS=${JOBS:-$(nproc)}

EDK2_URL=${EDK2_URL:-https://github.com/tianocore/edk2.git}   # 可改用鏡像站；測試時指向本機儲存庫

if [ ! -e "$EDK2_DIR/.git" ]; then
  if [ -d "$EDK2_DIR" ] && [ -n "$(ls -A "$EDK2_DIR")" ]; then
    echo "錯誤：$EDK2_DIR 不是空的，也不是 git 儲存庫；請移走後再執行" >&2; exit 1
  fi
  # 先 clone 到暫存目錄，全部完成才改名；中斷後重跑會從頭 clone，不會留下不完整的 EDK2_DIR
  partial=$EDK2_DIR.partial
  rm -rf "$partial"
  git clone "$EDK2_URL" "$partial"
  if [ -n "$EDK2_REF" ]; then git -C "$partial" checkout "$EDK2_REF"; fi
  git -C "$partial" submodule update --init --recursive
  if [ -d "$EDK2_DIR" ]; then rmdir "$EDK2_DIR"; fi
  mv "$partial" "$EDK2_DIR"
else
  # 只補抓從未初始化的 submodule（狀態以 - 開頭），不動已存在的，以免蓋掉使用者的修改
  missing=$(git -C "$EDK2_DIR" submodule status | sed -n 's/^-[0-9a-f]* //p') || true
  if [ -n "$missing" ]; then
    echo "補抓缺少的 submodule：" $missing
    while IFS= read -r m; do
      git -C "$EDK2_DIR" submodule update --init --recursive -- "$m" </dev/null
    done <<<"$missing"
  fi
  # 已有原始碼時不自動切換版本；使用者明確指定 EDK2_REF 但與目前不符時警告
  if [ "$EDK2_REF_SET" = 1 ] && [ -n "$EDK2_REF" ]; then
    want=$(git -C "$EDK2_DIR" rev-parse -q --verify "$EDK2_REF^{commit}" 2>/dev/null) || want=
    if [ "$want" != "$(git -C "$EDK2_DIR" rev-parse HEAD)" ]; then
      echo "警告：EDK2_REF=$EDK2_REF 未生效，會沿用 $EDK2_DIR 目前的版本（$(git -C "$EDK2_DIR" describe --tags --always)）。" >&2
      echo "      要切換版本，請見 README 的 edk2-build 環境變數一節。" >&2
    fi
  fi
fi

cd "$EDK2_DIR"
[ -x BaseTools/Source/C/bin/GenFw ] || make -C BaseTools -j"$JOBS"
set --  # 清空參數，避免 edksetup.sh 把 build 參數當成它的選項
set +u; source edksetup.sh; set -u

# GCC_BIN 與 GCC_AARCH64_PREFIX 由 Containerfile 的 ENV 設定
export ${TOOLCHAIN}_X64_PREFIX=x86_64-linux-gnu-   # 舊版 GCC5 相容
export ${TOOLCHAIN}_AARCH64_PREFIX=aarch64-linux-gnu-

build_x64()     { build -a X64     -t "$TOOLCHAIN" -b "$BUILD_TYPE" -n "$JOBS" -p OvmfPkg/OvmfPkgX64.dsc; }
build_aarch64() { build -a AARCH64 -t "$TOOLCHAIN" -b "$BUILD_TYPE" -n "$JOBS" -p ArmVirtPkg/ArmVirtQemu.dsc; }

case "$TARGET_ARCH" in
  x64)     build_x64 ;;
  aarch64) build_aarch64 ;;
  all)     build_x64; build_aarch64 ;;
  *) echo "未知目標: $TARGET_ARCH (x64|aarch64|all)" >&2; exit 1 ;;
esac

echo "完成。輸出："
ls -1 Build/OvmfX64/${BUILD_TYPE}_${TOOLCHAIN}/FV/OVMF.fd 2>/dev/null || true
ls -1 Build/ArmVirtQemu-AArch64/${BUILD_TYPE}_${TOOLCHAIN}/FV/QEMU_EFI.fd 2>/dev/null || true
