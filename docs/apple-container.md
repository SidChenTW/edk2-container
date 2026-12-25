# Apple `container` 支援：已移除 / Removed

## 中文

- **移除日期**：2026-12-25
- **原因**：只有 Mac 能執行 Apple `container`，無法在 Linux 雲端環境或 CI 自動測試。目前先以 Docker 和 Podman 為主。
- **移除內容**（都在 `run.sh`）：
  - 使用 `container` 指令執行 `build`、`shell`、`make`、`test`
  - `build` 前自動執行 `container system start`
- **先前的驗證**：2026-11-22 在 Apple Silicon Mac、`container` 1.7.1 上通過當時的 21 項測試。最後支援它的版本是 commit `2e3a71f`。

加回時要做的事：

1. 在 `run.sh` 的 `detect_engine` 與 `ENGINE` 檢查中加入 `container`。`build`、`run` 用到的參數（`--tag`、`--file`、`--rm`、`-i`、`-t`、`--cpus`、`--memory`、`--volume`、`--env`）先前都能使用。
2. 在 `build` 前執行 `container system start`，**不要隱藏輸出**：尚未安裝預設 kernel 時，它會詢問是否安裝；隱藏後使用者只會看到 `default kernel not configured`。也可以手動執行 `container system kernel set --recommended`。
3. CPU 數量偵測與 `--user` 只適用於 Docker／Podman，要略過。
4. 在 Mac 上執行 `./run.sh build && ./run.sh make all && ./run.sh test`。

## English

- **Removed on**: 2026-12-25
- **Why**: Apple `container` runs only on a Mac, so it cannot be tested automatically on Linux or in CI. The project focuses on Docker and Podman for now.
- **What was removed** (all in `run.sh`): running `build`, `shell`, `make` and `test` with the `container` command, and the automatic `container system start` before `build`.
- **Earlier verification**: passed the 21 checks of that time on 2026-11-22 with `container` 1.7.1 on an Apple Silicon Mac. The last commit that supports it is `2e3a71f`.

To add it back:

1. Accept `container` in `detect_engine` and in the `ENGINE` check in `run.sh`. The `build` and `run` options in use worked with it before.
2. Run `container system start` before `build` and **do not hide its output**: it asks whether to install the default kernel when none is configured. `container system kernel set --recommended` does the same by hand.
3. Skip the CPU detection and `--user`, which are only for Docker and Podman.
4. On a Mac, run `./run.sh build && ./run.sh make all && ./run.sh test`.
