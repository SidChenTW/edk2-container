#!/usr/bin/env bash
# 用 GDB 連到同一個容器內執行中的 QEMU（./run.sh debug）。用法: edk2-gdb [GDB 參數...]
set -euo pipefail
export EDK2_GDB_SOCKET=/tmp/edk2-gdb/socket
if [ ! -S "$EDK2_GDB_SOCKET" ]; then
  echo "錯誤：只有 NOOPT 版能除錯。請先執行 ./run.sh make aarch64-ffa NOOPT，再用 ./run.sh gui aarch64-ffa NOOPT 開機" >&2; exit 1
fi
export LC_ALL=C.UTF-8   # 否則中文訊息與註解會無法顯示
# VS Code（.vscode/launch.json）把整行指令當成一個參數傳進來：先是啟動 GDB，之後每次要暫停時先執行 kill。
# kill 的對象是 GDB 回報的 process 1，也就是 QEMU 本身，所以一律回報失敗；VS Code 會改用 GDB 的 -exec-interrupt 暫停
case "${1:-}" in
  "kill "*) exit 1 ;;
  *" --interpreter=mi") export EDK2_GDB_MI=1; set -- --interpreter=mi ;;
esac
exec gdb-multiarch -q -x /usr/local/lib/edk2-gdb/edk2-gdb.py "$@"
