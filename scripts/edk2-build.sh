#!/usr/bin/env bash
# 用法: edk2-build [x64|aarch64|aarch64-ffa|all] [DEBUG|RELEASE]（all = x64 與 aarch64）
set -euo pipefail
TARGET_ARCH=${1:-all}
BUILD_TYPE=${2:-${BUILD_TYPE:-DEBUG}}
# 先檢查參數，打錯時不必等下載完才知道
case "$TARGET_ARCH" in
  x64|aarch64|aarch64-ffa|all) ;;
  *) echo "未知目標: $TARGET_ARCH (x64|aarch64|aarch64-ffa|all)" >&2; exit 1 ;;
esac
case "$BUILD_TYPE" in
  DEBUG|RELEASE|NOOPT) ;;
  *) echo "未知 build 類型: $BUILD_TYPE (DEBUG|RELEASE)" >&2; exit 1 ;;
esac
EDK2_DIR=${EDK2_DIR:-/work/edk2}
EDK2_REF_SET=${EDK2_REF+1}
EDK2_REF=${EDK2_REF-edk2-stable202608}   # 固定版本；設空字串 = 預設分支（master）
TOOLCHAIN=${TOOLCHAIN:-GCC}       # 舊版 EDK2 可設 TOOLCHAIN=GCC5
JOBS=${JOBS:-$(nproc)}

EDK2_URL=${EDK2_URL:-https://github.com/tianocore/edk2.git}   # 可改用鏡像站；測試時指向本機儲存庫

# 以下只有 aarch64-ffa 會用到
TFA_REF=v2.16.0
TFA_URL=https://github.com/ARM-software/arm-trusted-firmware.git
TFA_DIR=/work/tf-a-$TFA_REF     # 目錄含版本，升級 TFA_REF 時會重新下載
FFA_SRC=/usr/local/share/ffa
FFA_OUT=/work/ffa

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
# 每次都執行：能補完上次中斷的編譯，切換 EDK2 版本後也會重編；沒有變動時只需幾秒
make -C BaseTools -j"$JOBS"
# edksetup.sh 不會更新已存在的 Conf/*.txt。範本較新且內容不同時只警告，以免蓋掉使用者的修改
for t in build_rule tools_def target; do
  if [ BaseTools/Conf/$t.template -nt Conf/$t.txt ] && [ -e Conf/$t.txt ] \
     && ! cmp -s BaseTools/Conf/$t.template Conf/$t.txt; then
    echo "警告：$EDK2_DIR/Conf/$t.txt 比這版 EDK2 的範本舊，可能編譯失敗。沒有自己的修改時，刪除它再重跑就會重新產生。" >&2
  fi
done
set --  # 清空參數，避免 edksetup.sh 把 build 參數當成它的選項
set +u; source edksetup.sh; set -u

# GCC_BIN 與 GCC_AARCH64_PREFIX 由 Containerfile 的 ENV 設定
export ${TOOLCHAIN}_X64_PREFIX=x86_64-linux-gnu-   # 舊版 GCC5 相容
export ${TOOLCHAIN}_AARCH64_PREFIX=aarch64-linux-gnu-

build_x64()     { build -a X64     -t "$TOOLCHAIN" -b "$BUILD_TYPE" -n "$JOBS" -p OvmfPkg/OvmfPkgX64.dsc; }
build_aarch64() { build -a AARCH64 -t "$TOOLCHAIN" -b "$BUILD_TYPE" -n "$JOBS" -p ArmVirtPkg/ArmVirtQemu.dsc; }

# AARCH64 加上 FF-A：TF-A（EL3 SPMC）+ 測試用 Secure Partition + 未修改的 EDK2。
# TF-A 會把 EDK2 載入 RAM 執行，所以用可重定位的 ArmVirtQemuKernel，不是從 flash 執行的 ArmVirtQemu
build_aarch64_ffa() {
  local out=$FFA_OUT/$BUILD_TYPE debug=0
  if [ "$BUILD_TYPE" = DEBUG ]; then debug=1; fi

  if [ ! -e "$TFA_DIR/.git" ]; then
    rm -rf "$TFA_DIR.partial"
    git -c advice.detachedHead=false clone --depth 1 --branch "$TFA_REF" "$TFA_URL" "$TFA_DIR.partial"
    git -C "$TFA_DIR.partial" submodule update --init --depth 1 contrib/dtc   # 提供 libfdt，其他 submodule 用不到
    mv "$TFA_DIR.partial" "$TFA_DIR"
  fi

  build -a AARCH64 -t "$TOOLCHAIN" -b "$BUILD_TYPE" -n "$JOBS" -p ArmVirtPkg/ArmVirtQemuKernel.dsc
  PACKAGES_PATH=$EDK2_DIR:$FFA_SRC \
    build -a AARCH64 -t "$TOOLCHAIN" -b "$BUILD_TYPE" -n "$JOBS" -p FfaTestPkg/FfaTestPkg.dsc

  mkdir -p "$out"
  aarch64-linux-gnu-gcc -nostdlib -static -Wl,--build-id=none -o "$out/ffa-test-sp.elf" "$FFA_SRC/sp/ffa-test-sp.S"
  aarch64-linux-gnu-objcopy -O binary "$out/ffa-test-sp.elf" "$out/ffa-test-sp.bin"

  make -C "$TFA_DIR" -j"$JOBS" CROSS_COMPILE=aarch64-linux-gnu- PLAT=qemu DEBUG="$debug" BUILD_BASE="$out/tf-a" \
    SPD=spmd SPMD_SPM_AT_SEL2=0 SPMC_AT_EL3=1 \
    BL32="$out/ffa-test-sp.bin" QEMU_TOS_FW_CONFIG_DTS="$FFA_SRC/sp/ffa-test-sp.dts" \
    BL33="$EDK2_DIR/Build/ArmVirtQemuKernel-AArch64/${BUILD_TYPE}_${TOOLCHAIN}/FV/QEMU_EFI.fd" \
    all fip
  cp "$out/tf-a/qemu/${BUILD_TYPE,,}/qemu_fw.bios" "$out/QEMU_FFA.fd"
  cp "Build/FfaTest/${BUILD_TYPE}_${TOOLCHAIN}/AARCH64/FfaTest.efi" "$out/"
}

case "$TARGET_ARCH" in
  x64)     build_x64 ;;
  aarch64) build_aarch64 ;;
  aarch64-ffa) build_aarch64_ffa ;;
  all)     build_x64; build_aarch64 ;;
esac

echo "完成。輸出："
ls -1 Build/OvmfX64/${BUILD_TYPE}_${TOOLCHAIN}/FV/OVMF.fd 2>/dev/null || true
ls -1 Build/ArmVirtQemu-AArch64/${BUILD_TYPE}_${TOOLCHAIN}/FV/QEMU_EFI.fd 2>/dev/null || true
ls -1 "$FFA_OUT/$BUILD_TYPE/QEMU_FFA.fd" 2>/dev/null || true
