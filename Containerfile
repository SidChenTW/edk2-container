# EDK2 開發環境（arm64 與 amd64 主機皆為原生映像，用來編 AARCH64 韌體）
# 固定 digest（多架構索引），更新由 Dependabot 開 PR 提議
FROM docker.io/library/ubuntu:26.04@sha256:a8417def3fc37c2d8cf513fe69ef871d415a45a27847779fae461c5047710edd

ENV DEBIAN_FRONTEND=noninteractive
# arm64 主機的 gcc 由 build-essential 提供（同樣有 aarch64-linux-gnu-gcc 這個名稱），amd64 主機才需要 cross gcc
RUN case "$(dpkg --print-architecture)" in \
      arm64) cross="" ;; \
      amd64) cross="gcc-aarch64-linux-gnu g++-aarch64-linux-gnu" ;; \
      *) echo "不支援的主機架構：$(dpkg --print-architecture)" >&2; exit 1 ;; \
    esac \
    && apt-get update && apt-get install -y --no-install-recommends \
      build-essential uuid-dev acpica-tools \
      python3 python3-venv python-is-python3 \
      git ca-certificates \
      device-tree-compiler libssl-dev \
      $cross \
      qemu-system-arm novnc gdb-multiarch \
      clang-22 lld-22 llvm-22 generate-ninja ninja-build \
    && rm -rf /var/lib/apt/lists/*

# EDK2 GCC toolchain 的前綴。兩種主機架構都用完整名稱，行為一致
ENV GCC_AARCH64_PREFIX=aarch64-linux-gnu-

# TF-A 打包 Secure Partition 的腳本需要 fdt，Ubuntu 沒有這個套件；click、jinja2、pyyaml 給打包 StandaloneMM 的 tlc 使用
RUN python3 -m venv /opt/tf-a-venv && /opt/tf-a-venv/bin/pip install --no-cache-dir fdt==0.3.3 click==8.1.8 jinja2==3.1.6 pyyaml==6.0.3

COPY scripts/edk2-build.sh /usr/local/bin/edk2-build
COPY scripts/edk2-qemu.sh /usr/local/bin/edk2-qemu
COPY scripts/edk2-gdb.sh /usr/local/bin/edk2-gdb
RUN chmod +x /usr/local/bin/edk2-build /usr/local/bin/edk2-qemu /usr/local/bin/edk2-gdb
# ./run.sh gui 的網頁
COPY scripts/edk2-gui.py scripts/edk2-gui.html /usr/local/lib/edk2-gui/
# ./run.sh debug 的 GDB 腳本
COPY scripts/edk2-gdb.py /usr/local/lib/edk2-gdb/
# FF-A 的測試用 Secure Partition 與 UEFI 測試程式（edk2-build aarch64-ffa）
COPY ffa /usr/local/share/ffa

WORKDIR /work
CMD ["/bin/bash"]
