#!/usr/bin/env bash
# EDK2 環境驗證測試（在容器內執行：./run.sh test）
# 每一項都附上「為什麼重要」，失敗時印出，方便判斷影響。
set -uo pipefail

EDK2_DIR=${EDK2_DIR:-/work/edk2}
TOOLCHAIN=${TOOLCHAIN:-GCC}
BUILD_TYPE=${BUILD_TYPE:-DEBUG}
EXPECTED_REF=${EDK2_REF-edk2-stable202608}   # 與 edk2-build 預設一致
QEMU_TIMEOUT=${QEMU_TIMEOUT:-180}
LOG_DIR=${LOG_DIR:-/work/test-logs}
mkdir -p "$LOG_DIR"

PASS=0; FAIL=0; SKIP=0
ok()   { echo "PASS  $1"; PASS=$((PASS+1)); }
bad()  { echo "FAIL  $1"; echo "      為什麼重要：$2"; [ -n "${3:-}" ] && echo "      細節：$3"; FAIL=$((FAIL+1)); }
skip() { echo "SKIP  $1（$2）"; SKIP=$((SKIP+1)); }

FFA_DIR=/work/ffa/$BUILD_TYPE

echo "== 1. 映像內的工具 =="
for t in gcc aarch64-linux-gnu-gcc iasl python3 git make qemu-system-aarch64 edk2-qemu websockify gn ninja /usr/lib/llvm-22/bin/clang; do
  if command -v "$t" >/dev/null; then ok "工具存在：$t"
  else bad "工具存在：$t" "EDK2 build 或 QEMU 測試需要它；缺少代表 Containerfile 套件清單被改壞或映像沒重建"; fi
done

echo "== 2. AARCH64 toolchain =="
if [ "${GCC_AARCH64_PREFIX:-}" = "aarch64-linux-gnu-" ]; then ok "GCC_AARCH64_PREFIX=aarch64-linux-gnu-"
else bad "GCC_AARCH64_PREFIX=aarch64-linux-gnu-" "沒設會用主機原生 gcc；在 x86 主機上會編不出 AARCH64" "目前值：[${GCC_AARCH64_PREFIX:-}]"; fi

m=$(${GCC_AARCH64_PREFIX:-}gcc -dumpmachine 2>/dev/null || true)
case "$m" in aarch64*) ok "\${GCC_AARCH64_PREFIX}gcc 目標為 aarch64（$m）" ;;
  *) bad "\${GCC_AARCH64_PREFIX}gcc 目標為 aarch64" "AARCH64 韌體必須用 aarch64 目標的編譯器" "dumpmachine=[$m]" ;; esac

echo "== 3. EDK2 workspace =="
if [ ! -d "$EDK2_DIR/.git" ]; then
  bad "EDK2 原始碼存在" "所有 build 都需要；先執行 ./run.sh make" "$EDK2_DIR 不存在"
else
  ok "EDK2 原始碼存在"
  cur=$(git -C "$EDK2_DIR" describe --tags 2>/dev/null || echo unknown)
  if [ -z "$EXPECTED_REF" ]; then
    skip "EDK2 版本符合固定版本" "EDK2_REF 設為空，刻意使用預設分支；目前 $cur"
  elif [ "$cur" = "$EXPECTED_REF" ]; then ok "EDK2 版本 = $EXPECTED_REF"
  else bad "EDK2 版本 = $EXPECTED_REF" "固定版本才能讓每次 build 可重現；不符代表 work/edk2 是舊 clone 或被手動切換" "目前 $cur（重新對齊：刪除 work/edk2 後 ./run.sh make）"; fi

  if grep -q "^\*_${TOOLCHAIN}_AARCH64_CC_PATH" "$EDK2_DIR/Conf/tools_def.txt" 2>/dev/null \
     || grep -q "^\*_${TOOLCHAIN}_AARCH64_CC_PATH" "$EDK2_DIR/BaseTools/Conf/tools_def.template" 2>/dev/null; then
    ok "tools_def 定義 toolchain $TOOLCHAIN"
  else bad "tools_def 定義 toolchain $TOOLCHAIN" "回歸測試：新版 EDK2 移除了 GCC5；TOOLCHAIN 必須是這版 EDK2 認得的名稱"; fi

  # 回歸測試：edk2-build 的參數曾被傳進 edksetup.sh，導致印出 Usage 就結束。
  # 給一個不存在的 toolchain：若 edksetup.sh 正常，會走到 build 並由 EDK2 回報 toolchain 未定義。
  out=$(TOOLCHAIN=__invalid__ edk2-build aarch64-ffa "$BUILD_TYPE" 2>&1); rc=$?
  if [ $rc -ne 0 ] && grep -q "__invalid__.*not defined" <<<"$out" && ! grep -q "Usage: edksetup.sh" <<<"$out"; then
    ok "edk2-build 參數不會干擾 edksetup.sh"
  else bad "edk2-build 參數不會干擾 edksetup.sh" "若參數漏進 edksetup.sh，整個 build 會在編譯前就中止" "rc=$rc，輸出末行：$(tail -1 <<<"$out")"; fi
fi

echo "== 4. edk2-build 參數檢查 =="
# EDK2_URL 指向不存在的位置：檢查若失效，會立刻 clone 失敗，不會真的下載
none=/tmp/edk2-arg-check
out=$(EDK2_DIR=$none EDK2_URL=/nonexistent edk2-build __invalid__ 2>&1); rc=$?
if [ $rc -ne 0 ] && grep -q "未知目標: __invalid__" <<<"$out" && ! grep -q "Cloning" <<<"$out"; then
  ok "目標打錯時，下載前就報錯"
else bad "目標打錯時，下載前就報錯" "否則第一次使用時，要等整個 EDK2 下載完才知道打錯" "rc=$rc，輸出末行：$(tail -1 <<<"$out")"; fi

out=$(EDK2_DIR=$none EDK2_URL=/nonexistent BUILD_TYPE=__invalid__ edk2-build aarch64-ffa 2>&1); rc=$?
if [ $rc -ne 0 ] && grep -q "__invalid__" <<<"$out"; then ok "edk2-build 會採用環境變數 BUILD_TYPE"
else bad "edk2-build 會採用環境變數 BUILD_TYPE" "run.sh 會轉傳它；若被忽略，BUILD_TYPE=RELEASE 會默默編成 DEBUG" "rc=$rc，輸出末行：$(tail -1 <<<"$out")"; fi

echo "== 5. Build 產物（$BUILD_TYPE / $TOOLCHAIN）=="
FD=$FFA_DIR/QEMU_FFA.fd
if [ -s "$FD" ]; then ok "存在且非空：$FD"
else bad "存在：$FD" "這是交付的韌體映像；不存在代表 build 失敗或還沒編" "先執行 ./run.sh make aarch64-ffa $BUILD_TYPE"; fi

echo "== 6. QEMU 開機並執行 FF-A 測試 =="
# 用 ./run.sh qemu 相同的 edk2-qemu 開機，由 startup.nsh 執行測試程式並關機，所以也驗證了該指令。
# 為什麼重要：FF-A 需要 TF-A、Hafnium、Secure Partition、manifest 與 EDK2 全部接對才會通。
# 測試程式只在查到版本、用 UUID 找到 partition、且收到它處理過的回應時才印出 PASS 標記。
# FfaTest.efi 直接發 SMC，並確認韌體已初始化 ArmFfaLib，所以必須最先執行；它會暫時換掉韌體的 buffer，
# 接著執行的 FfaLibTest 也驗證了它有換回；
# FfaLibTest*.efi 用 ArmFfaLib，應用程式先執行並卸載，再載入 DXE driver，確認後來的模組仍能共用 buffer。
MARKER=FFA_TEST_PASS
SHELL_EFI=$EDK2_DIR/Build/ArmVirtQemuKernel-AArch64/${BUILD_TYPE}_${TOOLCHAIN}/AARCH64/Shell.efi
ESP=$LOG_DIR/esp-aarch64-ffa
LOG=$LOG_DIR/qemu-aarch64-ffa.log
LOG2=$LOG_DIR/qemu-second-boot.log
FLASH=$LOG_DIR/flash.img
if [ "${SKIP_QEMU:-0}" = 1 ]; then skip "FF-A 開機與通訊" "SKIP_QEMU=1"
elif [ ! -s "$FD" ]; then skip "FF-A 開機與通訊" "韌體不存在，見上一節"
elif [ ! -s "$SHELL_EFI" ]; then bad "Shell.efi 存在" "開機測試要用它當開機程式；BUILD_SHELL 可能被關掉" "$SHELL_EFI"
else
  rm -rf "$ESP"; mkdir -p "$ESP"
  printf '%s\r\n' fs0:FfaTest.efi fs0:FfaLibTest.efi 'load fs0:FfaLibTestDxe.efi' fs0:FfaMemShare.efi fs0:FfaDirectMsg2.efi fs0:FfaMultiSp.efi \
    'load fs0:ArmPsciMpServicesDxe.efi' fs0:FfaMultiCore.efi \
    fs0:FfaStmmTest.efi fs0:FfaVariableTest.efi 'reset -s' > "$ESP/startup.nsh"
  # 測試用自己的 flash，每次都從空的開始，不動使用者的變數
  rm -f "$FLASH"
  ESP_DIR=$ESP FLASH_IMG=$FLASH timeout "$QEMU_TIMEOUT" edk2-qemu aarch64-ffa "$BUILD_TYPE" \
    </dev/null >"$LOG" 2>&1
  rc=$?
  if grep -aq "$MARKER" "$LOG"; then
    ok "開機到 UEFI Shell 並通過 FF-A 測試"
    [ $rc -eq 124 ] && echo "      注意：已看到標記，但 QEMU 沒有自行關機（reset -s 未生效），被 timeout 結束"
  else bad "開機到 UEFI Shell 並通過 FF-A 測試" "能編譯不代表能開機；這是韌體真正可用的最低證明" "${QEMU_TIMEOUT}s 內沒看到 $MARKER（rc=$rc），見 $LOG"; fi
  # 上面的測試不管 SPMC 是哪一個都會通過，所以另外確認
  if grep -aq "Initializing Hafnium (SPMC)" "$LOG"; then ok "SPMC 是 Hafnium（S-EL2）"
  else bad "SPMC 是 Hafnium（S-EL2）" "多個 Secure Partition 等功能要靠它；若退回 TF-A 內建的 SPMC，其他測試仍會通過，不會發現" "見 $LOG"; fi
  for m in FfaLibTest:應用程式 "FfaLibTestDxe:DXE driver"; do
    if grep -aq "${m%%:*}: FFA_LIB_TEST_PASS" "$LOG"; then ok "ArmFfaLib 可用於 ${m#*:}（${m%%:*}.efi）"
    else bad "ArmFfaLib 可用於 ${m#*:}（${m%%:*}.efi）" "ArmFfaLib 需要平台提供 PCD 並由常駐 driver 初始化；少了任何一項，使用它的程式都不能運作" "見 $LOG"; fi
  done
  if grep -aq "FFA_MEM_SHARE_PASS" "$LOG"; then ok "UEFI 與 Secure Partition 分享記憶體（FfaMemShare.efi）"
  else bad "UEFI 與 Secure Partition 分享記憶體（FfaMemShare.efi）" "暫存器放不下的資料要靠共享記憶體交換；範例確認內容真的被安全世界改過，且收回後不能再存取" "見 $LOG"; fi
  if grep -aq "FFA_DIRECT_MSG2_PASS" "$LOG"; then ok "用 UUID 指定服務並收發 direct message 2（FfaDirectMsg2.efi）"
  else bad "用 UUID 指定服務並收發 direct message 2（FfaDirectMsg2.efi）" "UEFI、TF-A 與 Secure Partition 都要支援 FF-A 1.2 才會通；範例確認 14 個暫存器都送達，且 UUID 不符時會被拒絕" "見 $LOG"; fi
  if grep -aq "FFA_MULTI_SP_PASS" "$LOG"; then ok "兩個 Secure Partition 各自可定址且彼此隔離（FfaMultiSp.efi）"
  else bad "兩個 Secure Partition 各自可定址且彼此隔離（FfaMultiSp.efi）" "分成多個 Secure Partition 的目的就是隔離；若其中一個能取得只分享給另一個的記憶體，或直接讀寫另一個的記憶體，分開就沒有意義" "見 $LOG"; fi
  if grep -aq "FFA_MULTI_CORE_PASS" "$LOG"; then ok "多核心同時呼叫 FF-A（FfaMultiCore.efi）"
  else bad "多核心同時呼叫 FF-A（FfaMultiCore.efi）" "作業系統會從每個核心呼叫；若回覆混到或執行環境沒有分開，只用一個核心測試不會發現" "見 $LOG"; fi
  if grep -aq "FFA_STMM_PASS" "$LOG"; then ok "UEFI 呼叫 StandaloneMM 內的 MM driver（FfaStmmTest.efi）"
  else bad "UEFI 呼叫 StandaloneMM 內的 MM driver（FfaStmmTest.efi）" "StandaloneMM 的映像、HOB list、共用緩衝區位址分別由 EDK2、TF-A、manifest 提供，任何一處不一致都不會通；範例確認資料真的由 MM driver 處理過，且它能在請求之間保留狀態；不合法的呼叫也要返回，否則非安全世界的任何程式都能讓核心永遠停住" "見 $LOG"; fi
  if grep -aq "FFA_VARIABLE_PASS" "$LOG"; then ok "UEFI 變數由 StandaloneMM 處理（FfaVariableTest.efi）"
  else bad "UEFI 變數由 StandaloneMM 處理（FfaVariableTest.efi）" "變數含有開機順序等設定；要由安全世界檢查每次寫入，而且 UEFI 不能略過它直接改 flash，否則檢查沒有意義" "見 $LOG"; fi

  # QEMU 已經結束，再開機一次，才能確認變數真的寫進 flash，而不是只留在記憶體
  printf '%s\r\n' fs0:FfaVariableTest.efi 'reset -s' > "$ESP/startup.nsh"
  ESP_DIR=$ESP FLASH_IMG=$FLASH timeout "$QEMU_TIMEOUT" edk2-qemu aarch64-ffa "$BUILD_TYPE" \
    </dev/null >"$LOG2" 2>&1
  if grep -aq "Previous runs recorded in the variable: 0" "$LOG" && grep -aq "Previous runs recorded in the variable: 1" "$LOG2" \
     && grep -aq "FFA_VARIABLE_PASS" "$LOG2"; then ok "UEFI 變數在重開機後保留"
  else bad "UEFI 變數在重開機後保留" "開機選項等設定存在非揮發變數；沒有寫進 flash 的話，每次開機都會遺失，但同一次開機內的測試仍會通過" "見 $LOG2"; fi
fi

echo "== 7. 圖形視窗（./run.sh gui）=="
# 透過網頁的連線（與瀏覽器相同）輸入指令，確認鍵盤、畫面、密碼都有作用，且 DEBUG log 會即時送到網頁。
GUI_ESP=$LOG_DIR/esp-gui
GUI_LOG=$LOG_DIR/qemu-gui.log
GUI_OUT=$LOG_DIR/gui.log
if [ "${SKIP_QEMU:-0}" = 1 ]; then skip "圖形視窗" "SKIP_QEMU=1"
elif [ ! -s "$FD" ] || [ ! -s "$SHELL_EFI" ]; then skip "圖形視窗" "韌體不存在，見第 5 節"
else
  rm -rf "$GUI_ESP" "$GUI_LOG" "$GUI_OUT"
  QEMU_GUI=1 QEMU_LOG=$GUI_LOG ESP_DIR=$GUI_ESP FLASH_IMG=$FLASH timeout "$QEMU_TIMEOUT" edk2-qemu aarch64-ffa "$BUILD_TYPE" \
    </dev/null >>"$GUI_OUT" 2>&1 &
  gui=$!
  until grep -aq "Shell>" "$GUI_LOG" 2>/dev/null || ! kill -0 $gui 2>/dev/null; do sleep 1; done
  sleep 2
  password=$(sed -n 's/.*password=//p' "$GUI_OUT")

  python3 /tests/vnc-type.py "wrong-pw" "x" >>"$GUI_OUT" 2>&1; rc=$?
  if [ $rc -eq 2 ]; then ok "視窗拒絕錯誤的密碼"
  else bad "視窗拒絕錯誤的密碼" "瀏覽器開啟的任何網頁都能連到本機的連接埠；沒有密碼的話，惡意網頁就能操作 UEFI Shell" "rc=$rc，見 $GUI_OUT"; fi

  # 讀取網頁右半的 log。用法: read_log <密碼> <秒數>；內容印到 stdout，連線會保持開啟直到逾時
  read_log() {
    timeout "$2" python3 -c 'import sys, urllib.request as u
r = u.urlopen(u.Request("http://127.0.0.1:6080/log", headers={"Authorization": "Bearer " + sys.argv[1]}))
while data := r.read1(): sys.stdout.buffer.write(data); sys.stdout.flush()' "$1"
  }
  out=$(read_log "wrong-pw" 10 2>&1; read_log "" 10 2>&1)
  if [ "$(grep -c "HTTP Error 403" <<<"$out")" -eq 2 ]; then ok "DEBUG log 拒絕錯誤或空白的密碼"
  else bad "DEBUG log 拒絕錯誤或空白的密碼" "log 含有記憶體位址等資訊，應與 Shell 畫面有相同的保護" "$(tail -1 <<<"$out")"; fi
  # 在輸入指令之前就開始讀，之後才會證明新增的內容有即時送出
  GUI_STREAM=$LOG_DIR/gui-stream.log
  read_log "$password" 60 >"$GUI_STREAM" 2>>"$GUI_OUT" &
  stream=$!

  python3 /tests/vnc-type.py "$password" "fs0:FfaTest.efi" >>"$GUI_OUT" 2>&1; rc=$?
  if [ $rc -eq 0 ]; then ok "視窗顯示 UEFI Shell，輸入後畫面有更新"
  else bad "視窗顯示 UEFI Shell，輸入後畫面有更新" "韌體需要顯示裝置的 driver 才有畫面；否則視窗是全黑的，或停在開機畫面" "rc=$rc，見 $GUI_OUT"; fi
  if timeout 30 sh -c "until grep -aq $MARKER '$GUI_STREAM'; do sleep 1; done"; then ok "在視窗輸入的指令會由 UEFI Shell 執行，log 即時送到網頁"
  else bad "在視窗輸入的指令會由 UEFI Shell 執行，log 即時送到網頁" "視窗要能操作才有用，而 log 要能在旁邊即時查看，才能與 Shell 畫面分開" "沒看到 $MARKER，見 $GUI_STREAM"; fi
  kill $stream 2>/dev/null
  kill $gui 2>/dev/null; wait $gui 2>/dev/null
fi

echo
echo "結果：PASS $PASS / FAIL $FAIL / SKIP $SKIP（log：$LOG_DIR）"
[ $FAIL -eq 0 ]
