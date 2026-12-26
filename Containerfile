# EDK2 開發環境（arm64 與 amd64 主機皆為原生映像，都能編 X64 與 AARCH64）
# 固定 digest（多架構索引），更新由 Dependabot 開 PR 提議
FROM docker.io/library/ubuntu:26.04@sha256:a8417def3fc37c2d8cf513fe69ef871d415a45a27847779fae461c5047710edd

ENV DEBIAN_FRONTEND=noninteractive
# 原生架構的 gcc 由 build-essential 提供（同樣有 <arch>-linux-gnu-gcc 這個名稱），只需再裝另一個架構的 cross gcc
RUN case "$(dpkg --print-architecture)" in \
      arm64) cross="gcc-x86-64-linux-gnu g++-x86-64-linux-gnu" ;; \
      amd64) cross="gcc-aarch64-linux-gnu g++-aarch64-linux-gnu" ;; \
      *) echo "不支援的主機架構：$(dpkg --print-architecture)" >&2; exit 1 ;; \
    esac \
    && apt-get update && apt-get install -y --no-install-recommends \
      build-essential uuid-dev acpica-tools nasm \
      python3 python3-venv python-is-python3 \
      git ca-certificates \
      device-tree-compiler libssl-dev \
      $cross \
      qemu-system-x86 qemu-system-arm \
    && rm -rf /var/lib/apt/lists/*

# EDK2 GCC toolchain 的前綴：X64 讀 GCC_BIN，AARCH64 讀 GCC_AARCH64_PREFIX。兩種主機架構都用完整名稱，行為一致
ENV GCC_BIN=x86_64-linux-gnu-
ENV GCC_AARCH64_PREFIX=aarch64-linux-gnu-

COPY scripts/edk2-build.sh /usr/local/bin/edk2-build
RUN chmod +x /usr/local/bin/edk2-build
# FF-A 的測試用 Secure Partition 與 UEFI 測試程式（edk2-build aarch64-ffa）
COPY ffa /usr/local/share/ffa

WORKDIR /work
CMD ["/bin/bash"]
