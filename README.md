# edk2-container

**English** | [繁體中文](README.zh-TW.md)

A development environment for building [EDK2](https://github.com/tianocore/edk2) AARCH64 UEFI firmware, with [FF-A](#ff-a-aarch64), in a container on macOS, Linux and Windows (WSL2).

- Image: Ubuntu 26.04 LTS (native on both arm64 and x86_64 hosts)
- Builds `ArmVirtPkg/ArmVirtQemuKernel.dsc`, loaded by TF-A, with `aarch64-linux-gnu-gcc`; x86_64 hosts use a cross compiler
- Includes `qemu-system-aarch64` for boot testing

## Verified environment

CI runs `./run.sh test` (52 checks for `NOOPT`, including a QEMU boot, the FF-A test, the graphical window, the debugger, attack protections and the boot log; 49 for `DEBUG`, which leaves out the debugger; 45 for `RELEASE`, which also leaves out the boot log) on every pull request, with EDK2 `edk2-stable202608` and toolchain `GCC`:

| Host | Docker | Podman |
|---|---|---|
| Linux x86_64 | `DEBUG`, `RELEASE`, `NOOPT` | `DEBUG`, `RELEASE`, `NOOPT` |
| Linux arm64 | `DEBUG`, `RELEASE`, `NOOPT` | `DEBUG`, `RELEASE`, `NOOPT` |
| Windows x86_64 (Docker/Podman inside WSL2 Ubuntu 26.04) | `DEBUG`, `RELEASE`, `NOOPT` | `DEBUG`, `RELEASE`, `NOOPT` |

Not verified yet: macOS.

> Note: `Containerfile` pins the base image by digest, and Dependabot proposes updates monthly in pull requests that CI checks. Packages installed with `apt-get` are not pinned, so a rebuilt image can still contain newer package versions.

## Requirements

| Host | Container tool |
|---|---|
| macOS | [Podman](https://podman.io/docs/installation#macos) (not verified yet) |
| Linux | Docker or Podman |
| Windows | Docker or Podman, installed inside WSL2; run everything inside the WSL2 distribution |

`run.sh` picks the first tool it finds: `docker`, then `podman`. Override it with `CONTAINER_ENGINE`:

```bash
CONTAINER_ENGINE=podman ./run.sh build
```

### Ubuntu

Install Docker Engine on Ubuntu 22.04, 24.04, 26.04 or 26.10, following [Docker's official instructions](https://docs.docker.com/engine/install/ubuntu/). Skip this if you use Podman (`sudo apt install podman`).

1. Remove packages that conflict with Docker's:

   ```bash
   sudo apt remove $(dpkg --get-selections docker.io docker-compose docker-compose-v2 docker-doc docker-buildx podman-docker containerd runc | cut -f1)
   ```

2. Add Docker's apt repository:

   ```bash
   sudo apt update
   sudo apt install ca-certificates curl
   sudo install -m 0755 -d /etc/apt/keyrings
   sudo curl -fsSL https://download.docker.com/linux/ubuntu/gpg -o /etc/apt/keyrings/docker.asc
   sudo chmod a+r /etc/apt/keyrings/docker.asc

   sudo tee /etc/apt/sources.list.d/docker.sources <<EOF
   Types: deb
   URIs: https://download.docker.com/linux/ubuntu
   Suites: $(. /etc/os-release && echo "${UBUNTU_CODENAME:-$VERSION_CODENAME}")
   Components: stable
   Architectures: $(dpkg --print-architecture)
   Signed-By: /etc/apt/keyrings/docker.asc
   EOF

   sudo apt update
   ```

3. Install Docker:

   ```bash
   sudo apt install docker-ce docker-ce-cli containerd.io docker-buildx-plugin docker-compose-plugin
   ```

4. Let your user run Docker without `sudo`, which `run.sh` needs. The `docker` group grants root-level privileges, so add only accounts you trust:

   ```bash
   sudo usermod -aG docker $USER
   ```

5. Log out and back in (reboot if Ubuntu runs in a virtual machine), then check that this works without `sudo`:

   ```bash
   docker run --rm hello-world
   ```

6. Continue with the quick start below.

### Windows

1. Install [WSL2](https://learn.microsoft.com/windows/wsl/install) with Ubuntu.
2. In the WSL2 terminal, install Docker Engine by following the [Ubuntu](#ubuntu) steps, or install Podman with `sudo apt install podman`. Where those steps say to log out, run `wsl --shutdown` in PowerShell (it stops every WSL2 distribution) and open the WSL2 terminal again.
3. In the WSL2 terminal, clone this repo in the Linux file system (such as `~/edk2-container`), not under `/mnt/c`, where builds are much slower.
4. Continue with the quick start below.

The default 8 GB may be more than WSL2 has; lower it with `MEM=6g` if needed.

## Layout

```
edk2-container/
├── Containerfile          # Image definition
├── run.sh                 # Entry point on the host
├── .vscode/               # VS Code debug settings
├── LICENSE                # MIT
├── ffa/                   # Test secure partition and UEFI test app
├── scripts/
│   ├── edk2-build.sh      # edk2-build command inside the container
│   ├── edk2-qemu.sh       # edk2-qemu command inside the container
│   ├── edk2-gui.*         # Web page and server for ./run.sh gui
│   └── edk2-gdb.*         # GDB script for ./run.sh debug
├── tests/
│   ├── env-test.sh        # Environment validation tests (./run.sh test)
│   ├── gdb-ffa.py         # Test helper: sets breakpoints in every FF-A layer
│   ├── gdb-protections.py # Test helper: simulates attacks and checks that the CPU blocks them
│   └── vnc-type.py        # Test helper: types a command in the graphical window
└── work/                  # Mounted at /work in the container (not in git)
    ├── edk2/              # EDK2 source and Build/ output
    ├── tf-a-<version>/    # TF-A source
    ├── hafnium-<version>/ # Hafnium source
    ├── esp/               # Virtual disk for ./run.sh qemu and gui (fs0: in UEFI)
    ├── qemu.log           # DEBUG log of ./run.sh gui
    └── ffa/               # Firmware output
```

## Quick start

On Ubuntu without Docker, [install it](#ubuntu) first. On Windows, run every command in the WSL2 terminal.

1. Download this repo:

   ```bash
   git clone https://github.com/SidChenTW/edk2-container.git
   cd edk2-container
   ```

2. Build the `edk2-dev` image:

   ```bash
   ./run.sh build
   ```

3. Build the firmware. The first run downloads EDK2, TF-A and Hafnium (about 2.5 GB) first, so it takes longer:

   ```bash
   ./run.sh make
   ```

   The output is `work/ffa/DEBUG/QEMU_FFA.fd`.

4. Boot it in QEMU:

   ```bash
   ./run.sh gui
   ```

   Open the URL it prints in a browser. The left half is the UEFI Shell and the right half is the live DEBUG log; see [Graphical window](#graphical-window). To use only the terminal, run `./run.sh qemu` instead.

5. At `Shell>` in the left half, type the name of a test program:

   ```
   fs0:FfaTest.efi
   ```

   It passed if the last line is `FFA_TEST_PASS`. For the other test programs, see [FF-A](#ff-a-aarch64).

6. Press `Ctrl-C` in the terminal running `./run.sh gui` to quit.

To run all automated tests at once:

```bash
./run.sh test
```

The steps above use the `DEBUG` build. For `RELEASE`:

```bash
./run.sh make aarch64-ffa RELEASE
./run.sh gui aarch64-ffa RELEASE
BUILD_TYPE=RELEASE ./run.sh test
```

### What to re-run after a change

| Change | Commands |
|---|---|
| Updated this repo with `git pull` | `./run.sh build`, then `./run.sh make` |
| Edited `ffa/` or `scripts/edk2-build.sh` | `./run.sh build`, then `./run.sh make` |
| Edited `Containerfile` or anything else in `scripts/` | `./run.sh build` |
| Edited the EDK2 source in `work/edk2/` | `./run.sh make` |
| Put your own `.efi` in `work/esp/` | Quit QEMU and run `./run.sh gui` again |
| Edited `tests/` or `run.sh` | Nothing to rebuild |

You can keep `work/`: later builds do not download again and only compile what changed. For `RELEASE`, add `aarch64-ffa RELEASE` to `make`.

## run.sh commands

| Command | Description |
|---|---|
| `./run.sh build` | Build the `edk2-dev` image. Re-run after changing `Containerfile`, `scripts/` or `ffa/` |
| `./run.sh make [aarch64-ffa] [DEBUG\|RELEASE\|NOOPT]` | Run `edk2-build` in a container, then exit. Default: `aarch64-ffa DEBUG`; the build type can also come from `BUILD_TYPE` |
| `./run.sh qemu [aarch64-ffa] [DEBUG\|RELEASE\|NOOPT]` | Boot the built firmware in QEMU to the UEFI Shell. Default: `aarch64-ffa DEBUG` |
| `./run.sh gui [aarch64-ffa] [DEBUG\|RELEASE\|NOOPT]` | Same, but shows the UEFI Shell and the DEBUG log side by side in a [browser window](#graphical-window) |
| `./run.sh debug` | From another terminal, attach GDB to the running `qemu` or `gui` for [source-level debugging](#source-level-debugging). `NOOPT` builds only |
| `./run.sh test` | Run the environment validation tests; exits non-zero if anything FAILs |
| `./run.sh shell` | Open a bash shell in a container; the container is removed on `exit` |

Containers run with `--rm`: only `/work` (= `work/` on the host) persists; any other changes inside the container are lost on exit.

Resources can be adjusted with environment variables (default 8 GB and 4 CPUs, or fewer if Docker/Podman has fewer):

```bash
CPUS=8 MEM=12g ./run.sh make
```

## Building manually inside the container

```bash
./run.sh shell
# Inside the container:
cd /work/edk2 && source edksetup.sh
build -a AARCH64 -t GCC -p MdeModulePkg/MdeModulePkg.dsc
```

The image sets `GCC_AARCH64_PREFIX=aarch64-linux-gnu-` (only in `Containerfile`), so no extra export is needed.

## Environment validation tests

```bash
./run.sh test                  # Full test, including QEMU boot (a few minutes)
SKIP_QEMU=1 ./run.sh test      # Skip QEMU; check only the environment and build output
```

`tests/` is mounted into the container at run time, so changing tests does not require rebuilding the image. Logs go to `work/test-logs/`.

| Section | Checks | Why it matters |
|---|---|---|
| 1. Tools | gcc, aarch64 gcc, iasl, python3, git, make, QEMU, GDB, websockify, and clang, gn and ninja for Hafnium | Prerequisites for building and boot testing |
| 2. AARCH64 toolchain | `GCC_AARCH64_PREFIX`, gcc target | x86_64 hosts need the cross compiler |
| 3. Workspace | EDK2 version = pinned `EDK2_REF`, `tools_def` defines `TOOLCHAIN`, `edk2-build` arguments don't interfere with `edksetup.sh` | Reproducibility; regression tests for the GCC5 rename and the Usage issue |
| 4. Arguments | `edk2-build` rejects a mistyped target before downloading anything, and honors `BUILD_TYPE` | Otherwise a typo costs a full download, and `BUILD_TYPE=RELEASE` silently builds DEBUG |
| 5. Output | `QEMU_FFA.fd` exists and is non-empty | The deliverables |
| 6. Boot and FF-A | Boots the built `Shell.efi` from a virtual FAT disk in QEMU and runs `FfaTest.efi` (raw SMCs), `FfaLibTest.efi` and `FfaLibTestDxe.efi` (using `ArmFfaLib`): queries the FF-A version, finds the secure partition by UUID, exchanges a direct message, and checks that UEFI cannot send one while pretending to be a secure partition; then runs `FfaMemShare.efi` to test memory sharing, `FfaDirectMsg2.efi` to test direct message 2, `FfaMultiSp.efi` to test isolation between two secure partitions, `FfaMultiCore.efi` to test calls from several CPUs at once, and `FfaStmmTest.efi` to test calls to StandaloneMM; also checks that the SPMC is Hafnium | Building is not booting; it works only if TF-A, Hafnium, the secure partition, its manifest and EDK2 all fit together |
| 7. Graphical window | Over the same connection a browser uses: both the Shell and the log refuse a wrong password, the screen updates, typed commands run in the UEFI Shell, and the log reaches the page live | Without display or keyboard drivers the window still opens, but shows nothing or takes no input |
| 8. Source-level debugging | `NOOPT` only: GDB stops the same request in the UEFI, TF-A, Hafnium and secure partition sources in turn, then in the StandaloneMM driver, and compares the data each layer sees; the firmware keeps running after GDB leaves; also attaches and pauses the way VS Code does | Each layer gets its load address from a different place; a wrong one makes breakpoints miss or stop in unrelated code |
| 9. Attack protections | Simulates attacks on the running firmware and checks that the CPU blocks them (see [Required protections](#required-protections)) | A compiler option does not prove that a protection works at run time, and nothing else breaks when one is missing |
| 10. Boot log on disk | `DEBUG` and `NOOPT` only: compares the log on disk with the serial port; runs `BootLogTest.efi`, which hangs forever, and checks that the messages before the hang are on disk and that the previous boot's log is kept; resets before the disk is found and checks that the log of that boot is recovered | A log is needed most when the firmware hangs; saving it only on a clean shutdown would not help |

Tunable variables (set on the host; forwarded automatically): `BUILD_TYPE` (default `DEBUG`), `TOOLCHAIN`, `EDK2_REF`, `SKIP_QEMU`, `QEMU_TIMEOUT` (default 180 seconds).

## FF-A (AARCH64)

The firmware includes [FF-A](https://developer.arm.com/documentation/den0077/latest) (Arm Firmware Framework for A-profile), so UEFI can talk to a secure partition in the secure world. The EDK2 source is not modified.

| Level | Component | Source |
|---|---|---|
| EL3 | TF-A with the SPMD, which passes FF-A calls between the two worlds | [TF-A](https://github.com/ARM-software/arm-trusted-firmware) `v2.16.0`, unmodified |
| S-EL2 | [Hafnium](https://hafnium.readthedocs.io/), the SPMC, which manages secure partitions | [TF-Hafnium](https://github.com/TF-Hafnium/hafnium) `v2.16.0`, unmodified; configured in `ffa/hafnium/` |
| S-EL1 | Two test secure partitions (IDs `0x8001` and `0x8002`); each inverts x3 of each message and sends it back, and can invert the contents of shared memory or a whole direct message 2 | `ffa/sp/` |
| S-EL0 | EDK2 StandaloneMM (ID `0x8003`) with one test MM driver | EDK2, unmodified; platform files and driver in `ffa/FfaTestPkg/`, manifest in `ffa/sp/stmm.dts` |
| Normal world | EDK2 `ArmVirtPkg/ArmVirtQemuKernel.dsc`, loaded by TF-A | `work/edk2`, unmodified |
| UEFI test programs | `FfaTest.efi`, `FfaLibTest.efi`, `FfaLibTestDxe.efi` (DXE driver), `FfaMemShare.efi`, `FfaDirectMsg2.efi`, `FfaMultiSp.efi`, `FfaMultiCore.efi`, `FfaStmmTest.efi` | `ffa/FfaTestPkg/` |

To boot it in QEMU to the UEFI Shell:

```bash
./run.sh qemu                  # For RELEASE: ./run.sh qemu aarch64-ffa RELEASE
# In the Shell, run:
#   fs0:FfaTest.efi               should end with FFA_TEST_PASS
#   fs0:FfaLibTest.efi            should end with FFA_LIB_TEST_PASS
#   load fs0:FfaLibTestDxe.efi    should end with FFA_LIB_TEST_PASS
#   fs0:FfaMemShare.efi           should end with FFA_MEM_SHARE_PASS
#   fs0:FfaDirectMsg2.efi         should end with FFA_DIRECT_MSG2_PASS
#   fs0:FfaMultiSp.efi            should end with FFA_MULTI_SP_PASS
#   load fs0:ArmPsciMpServicesDxe.efi
#   fs0:FfaMultiCore.efi          should end with FFA_MULTI_CORE_PASS; needs the previous line first
#   load fs0:ArmMmCommunication.efi
#   fs0:FfaStmmTest.efi           should end with FFA_STMM_PASS; needs the previous line first
```

Press `Ctrl-A` then `X` to quit QEMU. `work/esp/` on the host is `fs0:` in the Shell; put your own `.efi` files there before booting to run them.

### Graphical window

`./run.sh qemu` mixes the DEBUG log and the UEFI Shell in one terminal. To see them separately, use:

```bash
./run.sh gui                   # For RELEASE: ./run.sh gui aarch64-ffa RELEASE
```

Open the URL the command prints in a browser. The page has two halves:

- Left: the UEFI Shell, where you can type commands. The DEBUG log does not appear here. Drag its bottom right corner to change the widths.
- Right: the DEBUG log, live. It stays put when you scroll up, and follows again once you scroll back to the bottom. The firmware also sends Shell output to the serial port, so the log still contains it.

Also:

- The log is saved in `work/qemu.log` too, rewritten on every boot.
- Press `Ctrl-C` in the terminal running the command to quit QEMU.

The window uses port 6080 on the host, bound to `127.0.0.1` only, so other computers cannot connect; the password in the URL changes on every boot. UEFI uses a US keyboard layout.

### Boot log on disk

`DEBUG` and `NOOPT` builds save the DEBUG log of the UEFI boot to the boot disk automatically, so it can be read without a serial port:

| File in UEFI | File on the host | Content |
|---|---|---|
| `fs0:\BOOTLOG.TXT` | `work/esp/bootlog.txt` | This boot. After a reset without a power loss, it starts with what the previous boot left in memory |
| `fs0:\BOOTLOG.OLD` | `work/esp/bootlog.old` | The previous `BOOTLOG.TXT` |

The disk only becomes available late in the boot, so the log goes to memory first (EDK2's own `MemDebugLogLib`, 2 MB), and `ffa/FfaTestPkg/BootLogLib/` saves what is new to disk every second. When the firmware hangs, at most about the last second is missing; the log is saved once more before the operating system takes over and before a reset. Only a disk with an `\EFI` directory is written to.

When the firmware hangs before it finds the disk, the log is only in memory. **Reset without turning the power off**, and the next boot puts it at the start of `BOOTLOG.TXT`, with `===== BootLog: this boot =====` between the two boots. In QEMU:

- `./run.sh qemu`: press `Ctrl-A` then `C`, type `system_reset`, then press `Ctrl-A`, `C` again to get back to the firmware.
- `./run.sh debug`: type `monitor system_reset`.
- Quitting QEMU is a power loss, and the log in memory is gone. With `./run.sh gui`, read `work/qemu.log` instead.

Limitations:

- Only UEFI `DEBUG` messages. TF-A, Hafnium, the secure partitions and StandaloneMM print directly to the serial port, where UEFI cannot read them; `work/qemu.log` from `./run.sh gui` has everything. The very first UEFI line, printed before the buffer is ready, and the firmware version, written straight to the serial port, are not included either.
- Recovering the log from memory needs the next boot to get as far as finding the disk. On real hardware, the reset must also leave memory intact, and the last few lines can be lost if the CPU cache had not written them back. Tested in QEMU only.
- If the firmware stops with interrupts off or at a high TPL, messages from the last second may be missing.
- At most 2 MB is recovered from memory; when there was more, only the newer part is left.
- At most about 16 MB is saved per boot, so that the disk cannot fill up.
- The log contains memory addresses and is not encrypted. `RELEASE` builds have no DEBUG messages and do not include this feature.
- Saving allocates memory, so a boot loader's first `ExitBootServices` call can fail; it has to get the memory map again and retry, as the UEFI specification requires.

To use it on your own platform, attach `BootLogLib.inf` to the firmware's `BdsDxe.inf` and set `MemDebugLogLib`, as in `ffa/FfaTestPkg/FfaTestPkg.dsc`. `StmmMemoryInitLib` initializes and reserves the memory buffer here; another platform has to do that its own way.

### Source-level debugging

Set breakpoints in C source, step, and inspect variables and call stacks. This works in every layer an FF-A request goes through, and a single session follows it from UEFI into the secure world.

#### With VS Code

Set up once:

1. Install [VS Code](https://code.visualstudio.com/docs/setup/linux). On Ubuntu, download the `.deb` file (the Arm64 one on an arm64 host) and run `sudo apt install ./<file>.deb`.
2. Open this repo's folder in VS Code (on Ubuntu, you can run `code .` in the repo). On Windows, first install the [WSL extension](https://marketplace.visualstudio.com/items?itemName=ms-vscode-remote.remote-wsl) and use it to open the folder inside WSL2.
3. When asked at the bottom right, install the recommended extension ([C/C++](https://marketplace.visualstudio.com/items?itemName=ms-vscode.cpptools)).
4. Press `Ctrl+Shift+B` (`Cmd+Shift+B` on a Mac) to build `NOOPT`. It turns off EDK2's optimization, so that stepping and variables are accurate.

Debug:

1. Open `ffa/FfaTestPkg/FfaMemShare.c` and click to the left of line number 40. The red dot is a breakpoint.
2. Press `F5`. VS Code boots the firmware and attaches; it is ready when the status bar at the bottom changes color.
3. In the Terminal tab at the bottom, `Ctrl`-click (`Cmd`-click on a Mac) the URL, and type `fs0:FfaMemShare.efi` in the browser's Shell.
4. VS Code stops at line 40 and shows variables and the call stack on the left. Use the buttons at the top to step (`F10` runs one line, `F11` enters a function) or continue (`F5`).

- You can add breakpoints while the firmware runs. The TF-A, Hafnium and EDK2 sources are under `work/`, and clicking a line number works there too.
- Stop (`Shift+F5`) also shuts down QEMU. After changing code, stop, build again, then press `F5`.
- Pause often lands in another CPU's wait loop; select `[1]` in Call Stack for the CPU that UEFI uses.
- `F5` boots by itself, so first end any other running `./run.sh gui`.

#### With GDB commands

1. Build `NOOPT`. It turns off EDK2's optimization, so that stepping and variables are accurate. The output goes to `work/ffa/NOOPT/` and does not affect the `DEBUG` build:

   ```bash
   ./run.sh make aarch64-ffa NOOPT
   ```

2. Boot, and wait for `Shell>`:

   ```bash
   ./run.sh gui aarch64-ffa NOOPT
   ```

3. Attach from another terminal. QEMU pauses and `(gdb)` appears:

   ```bash
   ./run.sh debug
   ```

4. Set a breakpoint and continue. You can set it before the program is loaded; it takes effect when the program loads:

   ```
   (gdb) break FfaMemShareEntry
   (gdb) continue
   ```

5. Run `fs0:FfaMemShare.efi` in the Shell. GDB stops at its first line.

| GDB command | Effect |
|---|---|
| `layout src` | Show a source window; `Ctrl-X` then `A` closes it |
| `next`, `step`, `finish` | Run one line, enter a function, run until the function returns |
| `print *Message`, `info locals`, `bt` | Show a variable, all local variables, the call stack |
| `continue`; `Ctrl-C` | Resume; pause |
| `monitor system_reset` | Reboot with the breakpoints kept, to debug the boot flow |
| `quit` | Leave; the firmware keeps running |

To follow one FF-A request, set a breakpoint in each layer:

| Layer | Breakpoint | Trigger |
|---|---|---|
| UEFI | `break RequestInvert` | `fs0:FfaMemShare.efi` |
| TF-A (SPMD) | `break spmd_smc_handler if smc_fid == 0xC400006F` | Same; `0xC400006F` is the 64-bit direct request |
| Hafnium | `break hvc_smc_handler if args.func == 0xC400006F` | Same |
| Test secure partition | `break mem_invert` | Same |
| StandaloneMM driver | `break TestHandler` | `load fs0:ArmMmCommunication.efi`, then `fs0:FfaStmmTest.efi` |
| StandaloneMM core | `break MmEntryPoint` | Same |

Limitations:

- TF-A and Hafnium have no `NOOPT` and stay optimized, so some variables show `<optimized out>`. Many Hafnium functions are merged into their callers and cannot be found by name; use a file and line instead, such as `break api.c:3318`.
- Attach after the Shell appears. To debug an earlier stage, attach, set the breakpoints, then run `monitor system_reset`. TF-A's BL1 is not included.
- If you pause for a long time, time-based timeouts in the firmware may expire.
- Only one `./run.sh debug` or VS Code session can be attached at a time.

GDB connects over a unix socket inside the container, not a network port. `DEBUG` and `RELEASE` builds do not open it.

### Using ArmFfaLib in your own programs

UEFI applications and DXE drivers can use EDK2's `ArmFfaLib`. The settings it needs are in `ffa/FfaTestPkg/FfaTestPkg.dsc`, which includes `ArmVirtQemuKernel.dsc` and adds to it without modifying EDK2.

1. Put your module in `ffa/FfaTestPkg/`, using `FfaLibTest.inf` (application) or `FfaLibTestDxe.inf` (DXE driver) as an example, with a new `FILE_GUID`.
2. Add its `.inf` to `[Components]` in `FfaTestPkg.dsc`.
3. Run `./run.sh build && ./run.sh make`. The output is in `work/edk2/Build/ArmVirtQemuKernel-AArch64/DEBUG_GCC/AARCH64/`; copy the `.efi` to `work/esp/` and boot with `./run.sh qemu`. Load a DXE driver in the Shell with `load`.

The system can register only one pair of RX/TX buffers, and `ArmFfaLib` uses it. Make calls that need the buffers through `ArmFfaLib`; your own `FFA_RXTX_MAP` fails.

### Sample: memory sharing

A direct message carries only a few registers. For more data, share memory with the secure partition. `FfaMemShare.efi` shares two pages, has the secure partition invert their contents, and takes them back:

| Step | Done by | FF-A call | Code |
|---|---|---|---|
| 1. Share the memory and get a handle | UEFI | `FFA_MEM_SHARE` | `ffa/FfaTestPkg/FfaTestSp.c` |
| 2. Send the handle | UEFI | `FFA_MSG_SEND_DIRECT_REQ` | Same as above |
| 3. Get the memory by its handle and invert the contents | Secure partition | `FFA_MEM_RETRIEVE_REQ` | `ffa/sp/ffa-test-sp-mem.c` |
| 4. Give up the memory | Secure partition | `FFA_MEM_RELINQUISH` | Same as above |
| 5. Reclaim the memory, which invalidates the handle | UEFI | `FFA_MEM_RECLAIM` | `ffa/FfaTestPkg/FfaMemShare.c` |

The UEFI side uses EDK2's `ArmFfaMemMgmtLib`, which your own programs can use too.

### Sample: direct message 2 (FF-A 1.2)

`FFA_MSG_SEND_DIRECT_REQ2` carries more data than the original direct message and names the target service by UUID, so one secure partition can offer several services:

| | Direct message | Direct message 2 |
|---|---|---|
| Payload | 5 registers (x3–x7) | 14 registers (x4–x17) |
| Service UUID | None | x2 and x3 |
| `ArmFfaLib` function | `ArmFfaLibMsgSendDirectReq` | `ArmFfaLibMsgSendDirectReq2` |

`FfaDirectMsg2.efi` (`ffa/FfaTestPkg/FfaDirectMsg2.c`) sends 14 values, checks that the secure partition inverted every one, and then checks that an unknown UUID is refused. The receiving side is `message2` in `ffa/sp/ffa-test-sp.S`. To use direct message 2 in your own secure partition:

- In the manifest, set `ffa-version` to 1.2 and bit 9 of `messaging-method`.
- Hafnium refuses a UUID that does not belong to the partition. If a partition provides several services, it tells them apart by x2 and x3.

### Sample: several secure partitions

`ffa-test-sp` and `ffa-test-sp2` are built from the same code, but each has its own UUID, manifest and load address. `FfaMultiSp.efi` (`ffa/FfaTestPkg/FfaMultiSp.c`) checks that:

- The partition list contains both, with different IDs, and a direct message sent to either one is answered by that one.
- When memory is shared with only one of them, the other cannot get it, even with the same handle. Both directions are tested.
- `ffa-test-sp` can send a direct message to `ffa-test-sp2`.
- When one of them bypasses FF-A and reads or writes the other's memory address directly, Hafnium blocks it and the data does not change. The attacker first maps the address in its own page table, so only Hafnium's page table (stage 2) can stop it. Both directions are tested.

To add another secure partition:

1. Add its code and manifest to `ffa/sp/`. The UUID and load address must be unique, and the test code needs a load address aligned to 2 MB.
2. Add `vm4` to `ffa/hafnium/spmc.dts`, and its UUID and load address to `ffa/hafnium/tb-fw-config.dts`.
3. Build it in `scripts/edk2-build.sh` and add it to `sp-layout.json`.

### Sample: several CPUs

QEMU boots with 4 CPUs. UEFI itself uses only the boot CPU and starts the others through MP Services. The firmware does not include MP Services, so load EDK2's `ArmPsciMpServicesDxe.efi` with `load` in the Shell. `ffa/FfaTestPkg/MpCoreInfoHobLib/` gives it the CPU list it needs from the device tree, without changing EDK2. Once it is loaded, your own programs can use `EFI_MP_SERVICES_PROTOCOL` too.

`FfaMultiCore.efi` (`ffa/FfaTestPkg/FfaMultiCore.c`) checks that:

- Each CPU in turn can message both secure partitions.
- All CPUs can send different data to `ffa-test-sp` at the same time, 2000 times each, without replies getting mixed up.
- While one CPU stays inside a secure partition, another CPU can or cannot enter it as configured:

| | `ffa-test-sp` | `ffa-test-sp2` |
|---|---|---|
| `execution-ctx-count` in the manifest | 8, one per CPU | 1, shared by all CPUs |
| Call from another CPU at the same time | Runs normally | Gets `FFA_BUSY` and has to retry |

### Sample: StandaloneMM

[StandaloneMM](https://github.com/tianocore/edk2/tree/master/StandaloneMmPkg) is EDK2's environment for running MM drivers in the secure world. Here it is one more secure partition managed by Hafnium. UEFI calls it through the standard `EFI_MM_COMMUNICATION2_PROTOCOL`, with no FF-A code of its own:

| Step | Done by | Code |
|---|---|---|
| 1. Call `Communicate()` with the service GUID and the data | UEFI program | `ffa/FfaTestPkg/FfaStmmTest.c` |
| 2. Put the data in the shared buffer and notify with a direct message | EDK2's `ArmMmCommunication.efi`, loaded with `load` in the Shell | EDK2 |
| 3. Check the buffer address and find the MM driver by GUID | StandaloneMM | EDK2 |
| 4. Process the data and write it back to the same buffer | MM driver | `ffa/FfaTestPkg/FfaStmmTestMm.c` |

`FfaStmmTest.efi` sends 16 bytes, then enough to fill the whole buffer (64 KB), and checks that every byte was inverted and that the driver kept its request count between the two. It then bypasses the protocol with raw FF-A calls (such as a wrong buffer address) and checks that each is rejected and returns, and that later requests still work. `RELEASE` builds also check that a GUID with no registered driver is not handled.

To add your own MM driver:

1. Put the module in `ffa/FfaTestPkg/`, using `FfaStmmTestMm.inf` as an example, with a new `FILE_GUID` and service GUID.
2. Add it to `[Components]` in `FfaTestStmm.dsc` and to `[FV.STMM]` in `FfaTestStmm.fdf`.
3. Run `./run.sh build && ./run.sh make`.

The shared buffer is at `0x5fe00000`. To change its address or size, change `ffa/sp/stmm.dts` and `ffa/FfaTestPkg/FfaTestPkg.dsc` together.

Limitations:

- There is no UEFI variable service; variables are still handled by the original driver.
- If you send your own direct message and it is rejected, x3 of the reply is a negative FF-A error code; on success it is `0xC4000061`. EDK2 itself replies with `FFA_ERROR`, which Hafnium `v2.16.0` does not accept, so the calling CPU would hang forever; `ffa/FfaTestPkg/StmmSvcLib/` replaces that reply. EDK2's `ArmMmCommunication.efi` does not check x3.
- A `DEBUG` StandaloneMM hits an ASSERT and stops when it receives a GUID with no registered driver, so this is tested only in `RELEASE`. The same happens if an MM driver's handler returns an error code, so put errors in the reply data instead.

### Required protections

`./run.sh test` rewrites registers while each component below is running, makes the CPU execute the hijacked instruction, and checks for the expected exception. The test fails if any of these is turned off:

| Component | PAuth: return to an unsigned address | BTI: indirect branch to an invalid target | XN: execute data on the stack |
|---|---|---|---|
| TF-A BL31 (EL3, 4 CPUs) | Must be blocked | Must be blocked | Must be blocked |
| Hafnium (S-EL2, 4 CPUs) | Must be blocked | Must be blocked | Must be blocked |
| StandaloneMM (S-EL0, MM Core and MM driver) | Must be blocked | Must be blocked | Must be blocked |
| UEFI | Not enabled | Not enabled | Must be blocked |
| Test secure partitions | Not enabled | Not enabled | Not enabled |

The items that are not enabled do not affect the result, but every test run prints them. UEFI has no PAuth or BTI because this EDK2 version sets up neither the keys nor the page tables for them. TF-A BL1 and BL2, and the strength of the keys, are not tested; on the QEMU platform neither TF-A nor Hafnium uses truly random keys, so do not use them in a product.

### FF-A limitations

- The direct access test covers CPU reads and writes to the other secure partition's memory. It does not test executing code there, access by devices (DMA), or access to the memory of Hafnium, TF-A or the normal world.
- QEMU needs `virtualization=on,gic-version=3,mte=on` and a CPU with S-EL2 (`./run.sh qemu` sets these), with at most 8 CPUs; CI tests 4.
- Normal world interrupts wait while the test secure partition handles a message (`ns-interrupts-action` in its manifest). If your own secure partition runs for longer and should allow interrupts, the caller must handle `FFA_INTERRUPT` and resume it with `FFA_RUN`.
- The tests cover version discovery, partition discovery, direct messages (both kinds) and memory sharing (`FFA_MEM_SHARE`); `FFA_MEM_LEND` and notifications are not tested.
- The test secure partition handles shared memory only on the boot core, and only in the first 1 GB of QEMU's RAM (`./run.sh qemu` uses 1 GB).
- Your own DXE drivers are loaded from the Shell, not built into the firmware. Running one automatically during boot needs an FDF of your own, which is not included here; or write it as a library attached to a driver in the firmware, like `BootLogLib`.

## edk2-build environment variables

Set them on the host (`run.sh` forwards them with `--env`) or inside `./run.sh shell`:

| Variable | Default | Description |
|---|---|---|
| `EDK2_REF` | `edk2-stable202608` | Tag, branch or commit hash to use (a commit hash downloads the full history); an empty string (`EDK2_REF=`) means the default branch. Only applies on the first clone; if the existing source is at a different version, `edk2-build` prints a warning and keeps it |
| `TOOLCHAIN` | `GCC` | Use `GCC5` for older EDK2 |
| `EDK2_DIR` | `/work/edk2` | Source location, as a path inside the container. Keep it under `/work`, or it is lost when the container exits |
| `JOBS` | `nproc` | Parallel build jobs |

```bash
EDK2_REF=edk2-stable202605 ./run.sh make   # On the host
TOOLCHAIN=GCC5 edk2-build                      # Inside the container (only for older EDK2 that still has GCC5)
```

To switch EDK2 versions: delete `work/edk2` and re-run (back up your own changes first). Running `git checkout` and updating the submodules inside `work/edk2` is not reliable: going from `edk2-stable202608` to `edk2-stable202605`, the openssl submodule fails to update.

### Getting the full EDK2 history

To keep the download small, `edk2-build` first fetches only the selected version, without git history (about 2.4 GB; about 5 GB with full history). To see older commits, use `git blame` or switch branches, fetch everything with:

```bash
cd work/edk2
git remote set-branches origin '*'
git fetch --no-recurse-submodules --unshallow --tags
# History of all submodules; takes several minutes, so skip it if you only need EDK2 itself
git submodule foreach --recursive 'test "$(git rev-parse --is-shallow-repository)" = false || git fetch --no-recurse-submodules --unshallow --tags'
```

This does not change the checked-out version or your changes. It can be re-run if interrupted; if the third line reports `--unshallow on a complete repository does not make sense`, EDK2 itself is already complete, so continue with the next step.

## Troubleshooting

| Symptom | Cause / fix |
|---|---|
| `source edksetup.sh` prints Usage and exits | Script arguments were passed to `edksetup.sh`; `edk2-build` clears them with `set --` before sourcing |
| `Tool chain [GCC5] is not defined` | Newer EDK2 renamed it to `GCC` (the current default) |
| Changes to `scripts/edk2-build.sh` have no effect | The script is copied in at image build time; re-run `./run.sh build` |
| `zsh: permission denied: ./run.sh` | Execute permission was lost; run `chmod +x run.sh scripts/edk2-build.sh` |
| `permission denied` connecting to the Docker socket (Linux) | Your user cannot access Docker; see steps 4 and 5 of [Ubuntu](#ubuntu) |
| After changing the base image: `No rule to make target '/usr/lib/gcc/.../include/stddef.h'` | Leftovers from the old compiler. Run `./run.sh shell`, then `make -C /work/edk2/BaseTools clean && rm -rf /work/edk2/Build` |
| Permission or filename errors during clone/build in the mounted folder | The macOS file system is case-insensitive and shared via a mount; consider keeping the source inside the container |

## License

The scripts and documentation in this repo are licensed under the [MIT License](LICENSE).

The EDK2 source downloaded by `edk2-build` (`work/edk2`, not part of this repo) is under its own license, mainly BSD-2-Clause-Patent; see EDK2's `License.txt`.
