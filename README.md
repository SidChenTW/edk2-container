# edk2-container

**English** | [繁體中文](README.zh-TW.md)

A development environment for building [EDK2](https://github.com/tianocore/edk2) UEFI firmware in a container on macOS, Linux and Windows (WSL2).

- Image: Ubuntu 26.04 LTS (native on both arm64 and x86_64 hosts)
- AARCH64: builds `ArmVirtPkg/ArmVirtQemu.dsc` with `aarch64-linux-gnu-gcc`
- X64: builds `OvmfPkg/OvmfPkgX64.dsc` with `x86_64-linux-gnu-gcc`
- Whichever of the two does not match the host is installed as a cross compiler
- Includes `qemu-system-x86_64` / `qemu-system-aarch64` for boot testing

## Verified environment

CI runs `./run.sh test` (26 checks, including booting both architectures in QEMU) on every pull request, with EDK2 `edk2-stable202608` and toolchain `GCC`:

| Host | Docker | Podman |
|---|---|---|
| Linux x86_64 | `DEBUG` | `RELEASE` |
| Linux arm64 | `DEBUG` | `RELEASE` |
| Windows x86_64 (Docker/Podman inside WSL2 Ubuntu 26.04) | `DEBUG` | `RELEASE` |

Not verified yet: Docker/Podman on macOS, and Docker Desktop on Windows.

> Note: `Containerfile` pins the base image by digest, and Dependabot proposes updates monthly in pull requests that CI checks. Packages installed with `apt-get` are not pinned, so a rebuilt image can still contain newer package versions.

## Requirements

| Host | Container tool |
|---|---|
| macOS | Docker or Podman |
| Linux | Docker or Podman |
| Windows | Docker Desktop with WSL2; run everything inside the WSL2 distribution |

`run.sh` picks the first tool it finds: `docker`, then `podman`. Override it with `CONTAINER_ENGINE`:

```bash
CONTAINER_ENGINE=podman ./run.sh build
```

### Windows

1. Install WSL2 with a Linux distribution such as Ubuntu, and Docker Desktop.
2. In Docker Desktop, turn on Settings > Resources > WSL integration for that distribution.
3. Open the WSL2 terminal and clone this repo in the Linux file system (such as `~/edk2-container`), not under `/mnt/c`, where builds are much slower.
4. Continue with the quick start below.

The default 8 GB may be more than WSL2 has; lower it with `MEM=6g` if needed.

## Layout

```
edk2-container/
├── Containerfile          # Image definition
├── run.sh                 # Entry point on the host
├── LICENSE                # MIT
├── ffa/                   # FF-A: test secure partition and UEFI test app
├── scripts/
│   └── edk2-build.sh      # edk2-build command inside the container
├── tests/
│   └── env-test.sh        # Environment validation tests (./run.sh test)
└── work/                  # Mounted at /work in the container (not in git)
    ├── edk2/              # EDK2 source and Build/ output
    ├── tf-a-<version>/    # TF-A source (downloaded only by aarch64-ffa)
    └── ffa/               # aarch64-ffa output
```

## Quick start

```bash
./run.sh build          # Build the edk2-dev image
./run.sh make all       # First run clones EDK2 and builds BaseTools, then builds X64 and AARCH64
```

Output:

| Arch | File |
|---|---|
| X64 | `work/edk2/Build/OvmfX64/DEBUG_GCC/FV/OVMF.fd` |
| AARCH64 | `work/edk2/Build/ArmVirtQemu-AArch64/DEBUG_GCC/FV/QEMU_EFI.fd` |

## run.sh commands

| Command | Description |
|---|---|
| `./run.sh build` | Build the `edk2-dev` image. Re-run after changing `Containerfile`, `scripts/` or `ffa/` |
| `./run.sh make [x64\|aarch64\|aarch64-ffa\|all] [DEBUG\|RELEASE]` | Run `edk2-build` in a container, then exit. Default: `all DEBUG`; the build type can also come from `BUILD_TYPE`. `all` does not include `aarch64-ffa`, see [FF-A](#ff-a-aarch64) |
| `./run.sh test [x64\|aarch64\|aarch64-ffa\|all]` | Run the environment validation tests; exits non-zero if anything FAILs. If you built only one target, name it; the default `all` requires both X64 and AARCH64 |
| `./run.sh shell` | Open a bash shell in a container; the container is removed on `exit` |

Containers run with `--rm`: only `/work` (= `work/` on the host) persists; any other changes inside the container are lost on exit.

Resources can be adjusted with environment variables (default 8 GB and 4 CPUs, or fewer if Docker/Podman has fewer):

```bash
CPUS=8 MEM=12g ./run.sh make all
```

## Building manually inside the container

```bash
./run.sh shell
# Inside the container:
cd /work/edk2 && source edksetup.sh
build -a X64     -t GCC -p MdeModulePkg/MdeModulePkg.dsc
build -a AARCH64 -t GCC -p MdeModulePkg/MdeModulePkg.dsc
```

The image sets `GCC_BIN=x86_64-linux-gnu-` and `GCC_AARCH64_PREFIX=aarch64-linux-gnu-` (only in `Containerfile`), so neither architecture needs an extra export.

## Environment validation tests

```bash
./run.sh test                  # Full test, including QEMU boot (a few minutes)
SKIP_QEMU=1 ./run.sh test      # Skip QEMU; check only the environment and build output
./run.sh test x64              # Require and boot only the X64 firmware
```

`tests/` is mounted into the container at run time, so changing tests does not require rebuilding the image. Logs go to `work/test-logs/`.

| Section | Checks | Why it matters |
|---|---|---|
| 1. Tools | gcc, x86_64 gcc, aarch64 gcc, nasm, iasl, python3, git, make, QEMU | Prerequisites for building and boot testing |
| 2. X64 toolchain | `GCC_BIN`, gcc target, accepts `-m64 -mno-red-zone` | Regression test: keeps the `-m64` error from coming back |
| 2b. AARCH64 toolchain | `GCC_AARCH64_PREFIX`, gcc target | x86_64 hosts need the cross compiler |
| 3. Workspace | EDK2 version = pinned `EDK2_REF`, `tools_def` defines `TOOLCHAIN`, `edk2-build` arguments don't interfere with `edksetup.sh` | Reproducibility; regression tests for the GCC5 rename and the Usage issue |
| 3b. Arguments | `edk2-build` rejects a mistyped target before downloading anything, and honors `BUILD_TYPE` | Otherwise a typo costs a full download, and `BUILD_TYPE=RELEASE` silently builds DEBUG |
| 4. Output | `OVMF.fd` and `QEMU_EFI.fd` exist and are non-empty | The deliverables |
| 5. Boot | X64 / AARCH64 boot the built `Shell.efi` from a virtual FAT disk in QEMU, run `startup.nsh` to print a marker, then shut down | Building is not booting. Newer EDK2 no longer autoboots the built-in Shell (commit `896907b53b`), so it is booted from disk |
| 6. FF-A | Runs `FfaTest.efi`: queries the FF-A version, finds the secure partition by UUID, and exchanges a direct message. SKIP if `aarch64-ffa` has not been built | It works only if TF-A, the secure partition, its manifest and EDK2 all fit together |

Tunable variables (set on the host; forwarded automatically): `BUILD_TYPE` (default `DEBUG`), `TOOLCHAIN`, `EDK2_REF`, `SKIP_QEMU`, `QEMU_TIMEOUT` (default 180 seconds).

## Testing with QEMU

In newer EDK2 (commit `896907b53b`) the built-in UEFI Shell **does not autoboot**; booting with just `-bios` stops at
`BdsDxe: No bootable option or device was found.`. To get to the Shell, boot the built `Shell.efi` from a virtual FAT disk (the same method as `./run.sh test`, verified):

```bash
./run.sh shell
# Inside the container:
B=/work/edk2/Build

# X64
mkdir -p /tmp/esp/EFI/BOOT && cp $B/OvmfX64/DEBUG_GCC/X64/Shell.efi /tmp/esp/EFI/BOOT/BOOTX64.EFI
qemu-system-x86_64 -nographic -m 512 -net none \
  -bios $B/OvmfX64/DEBUG_GCC/FV/OVMF.fd \
  -drive if=none,id=esp,format=raw,file=fat:rw:/tmp/esp -device virtio-blk-pci,drive=esp

# AARCH64
mkdir -p /tmp/esp-aa64/EFI/BOOT && cp $B/ArmVirtQemu-AArch64/DEBUG_GCC/AARCH64/Shell.efi /tmp/esp-aa64/EFI/BOOT/BOOTAA64.EFI
qemu-system-aarch64 -nographic -M virt -cpu cortex-a57 -m 1024 -net none \
  -bios $B/ArmVirtQemu-AArch64/DEBUG_GCC/FV/QEMU_EFI.fd \
  -drive if=none,id=esp,format=raw,file=fat:rw:/tmp/esp-aa64 -device virtio-blk-pci,drive=esp
```

Other `.efi` files placed in `/tmp/esp` can be run from the Shell after switching with `fs0:`.
Alternative (not verified): press any key at `Press any key to enter the Boot Manager Menu` and choose `EFI Internal Shell`.

Press `Ctrl-A` then `X` to quit QEMU. For RELEASE builds, replace `DEBUG_GCC` with `RELEASE_GCC` in the paths.

## FF-A (AARCH64)

Optional. Adds [FF-A](https://developer.arm.com/documentation/den0077/latest) (Arm Firmware Framework for A-profile) to the QEMU AARCH64 environment, so UEFI can talk to a secure partition in the secure world. The EDK2 source is not modified.

```bash
./run.sh build                 # The image must be rebuilt once
./run.sh make aarch64-ffa      # Output: work/ffa/DEBUG/QEMU_FFA.fd
./run.sh test                  # Section 6 verifies FF-A
```

| Level | Component | Source |
|---|---|---|
| EL3 | TF-A with the SPMD and SPMC (the FF-A implementation) | [TF-A](https://github.com/ARM-software/arm-trusted-firmware) `v2.16.0`, unmodified |
| S-EL1 | Test secure partition (ID `0x8001`); inverts x3 of each message and sends it back | `ffa/sp/` |
| Normal world | EDK2 `ArmVirtPkg/ArmVirtQemuKernel.dsc`, loaded by TF-A | `work/edk2`, unmodified |
| UEFI application | `FfaTest.efi` | `ffa/FfaTestPkg/` |

To boot it manually (QEMU needs `secure=on`):

```bash
./run.sh shell
# Inside the container:
mkdir -p /tmp/esp-ffa/EFI/BOOT && cp /work/ffa/DEBUG/FfaTest.efi /tmp/esp-ffa/
cp /work/edk2/Build/ArmVirtQemuKernel-AArch64/DEBUG_GCC/AARCH64/Shell.efi /tmp/esp-ffa/EFI/BOOT/BOOTAA64.EFI
qemu-system-aarch64 -nographic -M virt,secure=on -cpu cortex-a57 -m 1024 -net none \
  -bios /work/ffa/DEBUG/QEMU_FFA.fd \
  -drive if=none,id=esp,format=raw,file=fat:rw:/tmp/esp-ffa -device virtio-blk-pci,drive=esp
# In the Shell, run fs0:FfaTest.efi; it should end with FFA_TEST_PASS
```

Limitations:

- TF-A's EL3 SPMC supports a single S-EL1 secure partition. Running several needs an SPMC at S-EL2 (such as Hafnium), which is not included here.
- The test covers version discovery, partition discovery and direct messages; memory sharing (`FFA_MEM_SHARE` and related) and notifications are not tested.

## edk2-build environment variables

Set them on the host (`run.sh` forwards them with `--env`) or inside `./run.sh shell`:

| Variable | Default | Description |
|---|---|---|
| `EDK2_REF` | `edk2-stable202608` | Tag/branch to use; an empty string (`EDK2_REF=`) means the default branch. Only applies on the first clone; if the existing source is at a different version, `edk2-build` prints a warning and keeps it |
| `TOOLCHAIN` | `GCC` | Use `GCC5` for older EDK2 |
| `EDK2_DIR` | `/work/edk2` | Source location, as a path inside the container. Keep it under `/work`, or it is lost when the container exits |
| `JOBS` | `nproc` | Parallel build jobs |

```bash
EDK2_REF=edk2-stable202605 ./run.sh make all   # On the host
TOOLCHAIN=GCC5 edk2-build all                  # Inside the container (only for older EDK2 that still has GCC5)
```

To switch EDK2 versions: delete `work/edk2` and re-run, or run `git checkout` + `git submodule update --init --recursive` inside `work/edk2`. In the second case, if `edk2-build` warns that a file in `Conf/` is older than its template, delete that file unless you edited it; the next build recreates it.

## Troubleshooting

| Symptom | Cause / fix |
|---|---|
| `source edksetup.sh` prints Usage and exits | Script arguments were passed to `edksetup.sh`; `edk2-build` clears them with `set --` before sourcing |
| `Tool chain [GCC5] is not defined` | Newer EDK2 renamed it to `GCC` (the current default) |
| X64 fails with `gcc: unrecognized command-line option '-m64'` | An arm64 gcc was used; check that `echo $GCC_BIN` prints `x86_64-linux-gnu-`, and re-run `./run.sh build` if needed |
| Changes to `scripts/edk2-build.sh` have no effect | The script is copied in at image build time; re-run `./run.sh build` |
| `zsh: permission denied: ./run.sh` | Execute permission was lost; run `chmod +x run.sh scripts/edk2-build.sh` |
| `permission denied` connecting to the Docker socket (Linux) | Your user cannot access Docker; see Docker's "Linux post-installation steps" |
| After changing the base image: `No rule to make target '/usr/lib/gcc/.../include/stddef.h'` | Leftovers from the old compiler. Run `./run.sh shell`, then `make -C /work/edk2/BaseTools clean && rm -rf /work/edk2/Build` |
| Permission or filename errors during clone/build in the mounted folder | The macOS file system is case-insensitive and shared via a mount; consider keeping the source inside the container |

## License

The scripts and documentation in this repo are licensed under the [MIT License](LICENSE).

The EDK2 source downloaded by `edk2-build` (`work/edk2`, not part of this repo) is under its own license, mainly BSD-2-Clause-Patent; see EDK2's `License.txt`.
