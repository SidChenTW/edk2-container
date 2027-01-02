#!/usr/bin/env bash
# 用法: edk2-build [aarch64-ffa] [DEBUG|RELEASE|NOOPT]
set -euo pipefail
TARGET=${1:-aarch64-ffa}
BUILD_TYPE=${2:-${BUILD_TYPE:-DEBUG}}
# 先檢查參數，打錯時不必等下載完才知道
if [ "$TARGET" != aarch64-ffa ]; then echo "未知目標: $TARGET (aarch64-ffa)" >&2; exit 1; fi
case "$BUILD_TYPE" in
  DEBUG|RELEASE|NOOPT) ;;
  *) echo "未知 build 類型: $BUILD_TYPE (DEBUG|RELEASE|NOOPT)" >&2; exit 1 ;;
esac
EDK2_DIR=${EDK2_DIR:-/work/edk2}
EDK2_REF_SET=${EDK2_REF+1}
EDK2_REF=${EDK2_REF-edk2-stable202608}   # 固定版本；設空字串 = 預設分支（master）
TOOLCHAIN=${TOOLCHAIN:-GCC}       # 舊版 EDK2 可設 TOOLCHAIN=GCC5
JOBS=${JOBS:-$(nproc)}

EDK2_URL=${EDK2_URL:-https://github.com/tianocore/edk2.git}   # 可改用鏡像站；測試時指向本機儲存庫

TFA_REF=v2.16.0
TFA_URL=https://github.com/ARM-software/arm-trusted-firmware.git
TFA_DIR=/work/tf-a-$TFA_REF     # 目錄含版本，升級 TFA_REF 時會重新下載
HAFNIUM_REF=v2.16.0
HAFNIUM_URL=https://github.com/TF-Hafnium      # 官方的唯讀鏡像
HAFNIUM_DIR=/work/hafnium-$HAFNIUM_REF
FFA_SRC=/usr/local/share/ffa
FFA_OUT=/work/ffa

if [ ! -e "$EDK2_DIR/.git" ]; then
  if [ -d "$EDK2_DIR" ] && [ -n "$(ls -A "$EDK2_DIR")" ]; then
    echo "錯誤：$EDK2_DIR 不是空的，也不是 git 儲存庫；請移走後再執行" >&2; exit 1
  fi
  # 先 clone 到暫存目錄，全部完成才改名；中斷後重跑會從頭 clone，不會留下不完整的 EDK2_DIR
  partial=$EDK2_DIR.partial
  rm -rf "$partial"
  # 只抓指定版本，不抓歷史，下載量約減半；補抓完整歷史的指令見 README
  if [[ $EDK2_REF =~ ^[0-9a-f]{7,40}$ ]]; then
    # commit 編號不能用 --branch 指定，所以抓完整歷史
    git clone "$EDK2_URL" "$partial"
    git -C "$partial" checkout "$EDK2_REF"
  else
    git -c advice.detachedHead=false clone --depth 1 ${EDK2_REF:+--branch "$EDK2_REF"} "$EDK2_URL" "$partial"
  fi
  git -C "$partial" submodule update --init --recursive --depth 1
  if [ -d "$EDK2_DIR" ]; then rmdir "$EDK2_DIR"; fi
  mv "$partial" "$EDK2_DIR"
else
  # 只補抓從未初始化的 submodule（狀態以 - 開頭），不動已存在的，以免蓋掉使用者的修改
  missing=$(git -C "$EDK2_DIR" submodule status | sed -n 's/^-[0-9a-f]* //p') || true
  if [ -n "$missing" ]; then
    echo "補抓缺少的 submodule：" $missing
    while IFS= read -r m; do
      git -C "$EDK2_DIR" submodule update --init --recursive --depth 1 -- "$m" </dev/null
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

# GCC_AARCH64_PREFIX 由 Containerfile 的 ENV 設定
export ${TOOLCHAIN}_AARCH64_PREFIX=aarch64-linux-gnu-   # 舊版 GCC5 相容

# 編譯測試用 Secure Partition。用法: build_sp <名稱> <載入位址>（與 <名稱>.dts 的 load-address 相同）
# Secure Partition 沒有 C 函式庫；不用浮點暫存器，因為 TF-A 預設不會替它保存
build_sp() {
  local opt=-O2
  if [ "$BUILD_TYPE" = NOOPT ]; then opt=-O0; fi
  aarch64-linux-gnu-gcc "$opt" -g -Wall -Werror -ffreestanding -mgeneral-regs-only -mstrict-align -fno-stack-protector -fno-pie \
    -mbranch-protection=standard -nostdlib -static -DSP_BASE="$2" -Wl,--defsym=SP_BASE="$2" -Wl,--build-id=none -T "$FFA_SRC/sp/ffa-test-sp.ld" \
    -o "$out/$1.elf" "$FFA_SRC/sp/ffa-test-sp.S" "$FFA_SRC/sp/ffa-test-sp-mem.c"
  aarch64-linux-gnu-objcopy -O binary "$out/$1.elf" "$out/$1.bin"
}

# AARCH64 加上 FF-A：TF-A + Hafnium（S-EL2 SPMC）+ 測試用 Secure Partition + 未修改的 EDK2。
# TF-A 會把 EDK2 載入 RAM 執行，所以用可重定位的 ArmVirtQemuKernel，不是從 flash 執行的 ArmVirtQemu
build_aarch64_ffa() {
  local out=$FFA_OUT/$BUILD_TYPE debug=1 tfa_type=debug   # TF-A 沒有 NOOPT，使用它的 DEBUG
  if [ "$BUILD_TYPE" = RELEASE ]; then debug=0 tfa_type=release; fi

  if [ ! -e "$TFA_DIR/.git" ]; then
    rm -rf "$TFA_DIR.partial"
    git -c advice.detachedHead=false clone --depth 1 --branch "$TFA_REF" "$TFA_URL" "$TFA_DIR.partial"
    git -C "$TFA_DIR.partial" submodule update --init --depth 1 contrib/dtc   # 提供 libfdt，其他 submodule 用不到
    mv "$TFA_DIR.partial" "$TFA_DIR"
  fi
  # 提供 tlc：把 StandaloneMM 與它的 HOB list 包成 Hafnium 能讀的格式。版本由 TF-A 指定
  if [ ! -e "$TFA_DIR/contrib/libtl/tlc" ]; then
    git -C "$TFA_DIR" config submodule.libtl.url https://github.com/TF-Shared/transfer-list-library.git   # GitHub 鏡像
    git -C "$TFA_DIR" submodule update --init --depth 1 contrib/libtl
  fi

  if [ ! -e "$HAFNIUM_DIR/.git" ]; then
    rm -rf "$HAFNIUM_DIR.partial"
    git -c advice.detachedHead=false clone --depth 1 --branch "$HAFNIUM_REF" "$HAFNIUM_URL/hafnium.git" "$HAFNIUM_DIR.partial"
    # 只抓編譯需要的 submodule；其餘是測試工具與預先編好的執行檔
    local m
    for m in project/reference third_party/dtc third_party/googletest; do
      git -C "$HAFNIUM_DIR.partial" config "submodule.$m.url" "$HAFNIUM_URL/hafnium-${m//\//-}.git"
      git -C "$HAFNIUM_DIR.partial" submodule update --init --depth 1 "$m"
    done
    mv "$HAFNIUM_DIR.partial" "$HAFNIUM_DIR"
  fi
  # Hafnium 只支援 clang，版本用它文件建議的 22
  PATH=/usr/lib/llvm-22/bin:$PATH make -C "$HAFNIUM_DIR" PLATFORM=secure_qemu_aarch64

  # FfaTestPkg.dsc 引用未修改的 ArmVirtQemuKernel.dsc，輸出目錄也沿用它的
  PACKAGES_PATH=$EDK2_DIR:$FFA_SRC \
    build -a AARCH64 -t "$TOOLCHAIN" -b "$BUILD_TYPE" -n "$JOBS" -p FfaTestPkg/FfaTestPkg.dsc
  # StandaloneMM 是另一個 Secure Partition 的映像，與 UEFI 分開編譯
  PACKAGES_PATH=$EDK2_DIR:$FFA_SRC \
    build -a AARCH64 -t "$TOOLCHAIN" -b "$BUILD_TYPE" -n "$JOBS" -p FfaTestPkg/FfaTestStmm.dsc

  mkdir -p "$out"
  build_sp ffa-test-sp 0x0e400000
  build_sp ffa-test-sp2 0x0e600000
  cp "Build/FfaTestStmm/${BUILD_TYPE}_${TOOLCHAIN}/FV/STMM.Fv" "$out/stmm.bin"

  # stmm 用 tl_pkg 格式，因為 sptool 預設的格式不能附上 HOB list
  printf '{ "ffa-test-sp": { "image": "%s", "pm": "%s" }, "ffa-test-sp2": { "image": "%s", "pm": "%s" }, "stmm": { "image": "%s", "pm": "%s", "package": "tl_pkg" } }\n' \
    "$out/ffa-test-sp.bin" "$FFA_SRC/sp/ffa-test-sp.dts" \
    "$out/ffa-test-sp2.bin" "$FFA_SRC/sp/ffa-test-sp2.dts" \
    "$out/stmm.bin" "$FFA_SRC/sp/stmm.dts" > "$out/sp-layout.json"

  # Hafnium 會使用 PAuth、MTE 與 SVE，TF-A 沒有開放的話，它執行到時會當掉。
  # PROGRAMMABLE_RESET_ADDRESS=1 讓核心每次啟動都重設 SCTLR_EL3。QEMU 平台的 CPU_OFF 不會重置核心，只是等待再次啟動；
  # 少了它，TF-A 的 PAuth 在再次啟動時仍開著，pauth_init() 換掉金鑰後，用舊金鑰簽的返回位址會驗證失敗，在 EL3 當掉
  # host-poetry 設為空：TF-A 預設用 poetry 準備 Python 套件，這裡改用映像內的 venv
  make -C "$TFA_DIR" -j"$JOBS" CROSS_COMPILE=aarch64-linux-gnu- PLAT=qemu DEBUG="$debug" BUILD_BASE="$out/tf-a" \
    host-poetry= PYTHON=/opt/tf-a-venv/bin/python3 \
    TLCTOOL="env PYTHONPATH=$TFA_DIR/contrib/libtl/tlc /opt/tf-a-venv/bin/python3 -m tlc" \
    SPD=spmd SPMD_SPM_AT_SEL2=1 QEMU_USE_GIC_DRIVER=QEMU_GICV3 \
    BRANCH_PROTECTION=1 CTX_INCLUDE_PAUTH_REGS=2 PROGRAMMABLE_RESET_ADDRESS=1 \
    ENABLE_FEAT_MTE2=2 ENABLE_SVE_FOR_SWD=1 \
    BL32="$HAFNIUM_DIR/out/reference/secure_qemu_aarch64_clang/hafnium.bin" \
    QEMU_TOS_FW_CONFIG_DTS="$FFA_SRC/hafnium/spmc.dts" QEMU_TB_FW_CONFIG_DTS="$FFA_SRC/hafnium/tb-fw-config.dts" \
    SP_LAYOUT_FILE="$out/sp-layout.json" \
    BL33="$EDK2_DIR/Build/ArmVirtQemuKernel-AArch64/${BUILD_TYPE}_${TOOLCHAIN}/FV/QEMU_EFI.fd" \
    all fip
  cp "$out/tf-a/qemu/$tfa_type/qemu_fw.bios" "$out/QEMU_FFA.fd"
  cp "Build/ArmVirtQemuKernel-AArch64/${BUILD_TYPE}_${TOOLCHAIN}/AARCH64/"{Ffa{Test,LibTest,LibTestDxe,MemShare,DirectMsg2,MultiSp,MultiCore,StmmTest},ArmPsciMpServicesDxe,ArmMmCommunication}.efi "$out/"
}

build_aarch64_ffa

echo "完成。輸出："
ls -1 "$FFA_OUT/$BUILD_TYPE/QEMU_FFA.fd"
