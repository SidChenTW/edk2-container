#!/usr/bin/env bash
# 主機端入口（Mac、Linux、Windows 的 WSL2）。用法:
#   ./run.sh build              建立映像
#   ./run.sh shell              進入互動 shell
#   ./run.sh make [aarch64-ffa] [DEBUG|RELEASE|NOOPT]
#   ./run.sh qemu [aarch64-ffa] [DEBUG|RELEASE|NOOPT]   用 QEMU 開機到 UEFI Shell
#   ./run.sh gui  [aarch64-ffa] [DEBUG|RELEASE|NOOPT]   同上，在瀏覽器並排顯示 Shell 與 DEBUG log
#   ./run.sh debug [GDB 參數...]    用 GDB 連到執行中的 qemu 或 gui（在另一個終端機執行）
#   ./run.sh test               環境驗證測試
# 容器工具自動偵測，可用 CONTAINER_ENGINE=docker|podman 指定
set -euo pipefail
cd "$(dirname "$0")"
IMAGE=edk2-dev

usage() { sed -n '2,10p' "$0"; exit 1; }
case "${1:-}" in build|shell|make|qemu|gui|debug|test) ;; *) usage ;; esac

detect_engine() {
  local e
  for e in docker podman; do
    if command -v "$e" >/dev/null 2>&1; then echo "$e"; return; fi
  done
  echo "錯誤：找不到容器工具。Mac 請安裝 Podman；Linux 請安裝 Docker 或 Podman；Windows 請在 WSL2 內安裝 Docker 或 Podman" >&2
  return 1
}
ENGINE=${CONTAINER_ENGINE:-$(detect_engine)}
case "$ENGINE" in
  docker|podman) ;;
  *) echo "錯誤：不支援 CONTAINER_ENGINE=$ENGINE（docker|podman）" >&2; exit 1 ;;
esac

if [ "$1" = build ]; then
  exec "$ENGINE" build --tag "$IMAGE" --file Containerfile .
fi

# 映像不存在時 docker 會嘗試從 Docker Hub 下載，並誤導成需要 docker login
image_id=$("$ENGINE" images -q "$IMAGE")   # 連不到 docker 時，會顯示原本的錯誤並在此結束
if [ -z "$image_id" ]; then
  echo "錯誤：找不到映像 $IMAGE，請先執行 ./run.sh build" >&2; exit 1
fi

if [ "$1" = debug ]; then
  shift
  running=$("$ENGINE" ps -q --filter label=edk2-dev.qemu)
  case $(($(wc -w <<<"$running"))) in   # Mac 的 wc 會在數字前面加空白
    1) ;;
    0) echo "錯誤：沒有執行中的 QEMU，請先在另一個終端機執行 ./run.sh gui aarch64-ffa NOOPT" >&2; exit 1 ;;
    *) echo "錯誤：有多個執行中的 QEMU，請只留下要除錯的那一個" >&2; exit 1 ;;
  esac
  EXEC_OPTS=(-i)
  if [ -t 0 ] && [ -t 1 ]; then EXEC_OPTS+=(-t); fi
  exec "$ENGINE" exec "${EXEC_OPTS[@]}" "$running" edk2-gdb "$@"
fi

mkdir -p work
# 預設 4 CPU；docker 在要求超過可用數量時會拒絕啟動，所以取較小值
if [ -z "${CPUS:-}" ]; then
  CPUS=4
  case "$ENGINE" in
    docker) avail=$(docker info --format '{{.NCPU}}' 2>/dev/null) || avail= ;;
    podman) avail=$(podman info --format '{{.Host.CPUs}}' 2>/dev/null) || avail= ;;
  esac
  case "$avail" in ''|0|*[!0-9]*) ;; *) if [ "$avail" -lt 4 ]; then CPUS=$avail; fi ;; esac
fi

# SELinux 主機（如 Fedora）需要 :z 才能讓容器存取掛載的目錄
VOL_SUFFIX=
if [ "$(getenforce 2>/dev/null || true)" = Enforcing ]; then VOL_SUFFIX=:z; fi

RUN_OPTS=(--rm -i --volume "$PWD/work:/work$VOL_SUFFIX")
# rootless podman 若沒有 cpu／memory cgroup 權限，帶資源上限會無法啟動，所以略過
CTRL=" cpu memory "
if [ "$ENGINE" = podman ]; then
  CTRL=" $(podman info --format '{{range .Host.CgroupControllers}}{{.}} {{end}}' 2>/dev/null || true) "
fi
case "$CTRL" in *" cpu "*) RUN_OPTS+=(--cpus "$CPUS") ;; *) echo "注意：podman 無法限制 CPU，略過 CPUS 設定" >&2 ;; esac
case "$CTRL" in *" memory "*) RUN_OPTS+=(--memory "${MEM:-8g}") ;; *) echo "注意：podman 無法限制記憶體，略過 MEM 設定" >&2 ;; esac
# 只有在終端機執行時才配置 TTY，讓排程、CI 或管線也能使用
if [ -t 0 ] && [ -t 1 ]; then RUN_OPTS+=(-t); fi
# Linux 上的 docker 以目前使用者執行，避免 work/ 內出現 root 擁有的檔案。
# rootless docker 與 podman 已把容器內的 root 對應到目前使用者，不需要
if [ "$ENGINE" = docker ] && [ "$(uname -s)" = Linux ] && [ "$(id -u)" != 0 ] \
   && ! docker info --format '{{.SecurityOptions}}' 2>/dev/null | grep -q rootless; then
  RUN_OPTS+=(--user "$(id -u):$(id -g)" --env HOME=/tmp)
fi
# 把有設定的 edk2-build 變數轉傳進容器
for v in EDK2_DIR EDK2_REF TOOLCHAIN JOBS BUILD_TYPE SKIP_QEMU QEMU_TIMEOUT; do
  if [ -n "${!v+x}" ]; then RUN_OPTS+=(--env "$v=${!v}"); fi
done

case "$1" in
  shell) exec "$ENGINE" run "${RUN_OPTS[@]}" "$IMAGE" ;;
  make)  shift; exec "$ENGINE" run "${RUN_OPTS[@]}" "$IMAGE" edk2-build "$@" ;;
  qemu)  shift; exec "$ENGINE" run "${RUN_OPTS[@]}" --label edk2-dev.qemu "$IMAGE" edk2-qemu "$@" ;;
  # 只綁定 127.0.0.1，其他電腦連不到
  gui)   shift; exec "$ENGINE" run "${RUN_OPTS[@]}" --label edk2-dev.qemu --publish 127.0.0.1:6080:6080 --env QEMU_GUI=1 "$IMAGE" edk2-qemu "$@" ;;
  test)  exec "$ENGINE" run "${RUN_OPTS[@]}" --volume "$PWD/tests:/tests$VOL_SUFFIX" "$IMAGE" bash /tests/env-test.sh ;;
esac
