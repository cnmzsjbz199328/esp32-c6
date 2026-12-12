# C6 Desk

A small desk-gadget platform for the Waveshare ESP32-C6-LCD-0.85 (128 × 128 LCD, two keys, 8-LED ring): launcher, clock, focus timer, games, an app store, and a sandboxed Lua runtime that runs mini-apps installed from a phone browser — no reflashing needed.

Status and acceptance matrix: [`docs/00_PLAN.md`](docs/00_PLAN.md). Evidence per phase: [`docs/06_EVIDENCE.md`](docs/06_EVIDENCE.md).

Two-device co-op game **Star Relay** (GAMES → CO-OP; C6 side implemented and checked on one
board with a practice bot and a USB test peer; real two-board radio play is still pending, S3 not
available): [`execution plan`](docs/40_COOP_GAME_EXECUTION_PLAN.md),
[`protocol`](docs/42_COOP_PROTOCOL.md), [`evidence`](docs/43_COOP_EVIDENCE.md),
[`S3 porting guide`](docs/41_S3_COOP_PORTING_GUIDE.md), and
[`live C6 reference links`](coop_handoff/README.md).

## Layout

| Path | What |
|---|---|
| `DeskOS/` | system firmware (Arduino sketch): `src/core` pure logic (host-tested), `src/rt` Lua sandbox, `src/hal` display/keys/LEDs, `src/sys` services (settings, Wi-Fi, HTTP API, app repository), `src/ui` screens, `src/lua` Lua 5.4.9 |
| `web/index.html` | phone management page (embedded into the firmware by `tools/gen_web.py`) |
| `apps/` | app sources (`app.json` + Lua) |
| `tools/` | `build.sh`, `flash.sh`, `mapk.py` (package tool), `devtool.py` (USB helper), measurement tools |
| `test/` | host tests (`run_host_tests.sh`), tool tests, device API test (`api_test.py`), fixtures |
| `docs/` | plan, app API, package format, flash layout, testing, evidence |

## Build, flash, test

Toolchain as for `SelfTest` (arduino-cli 1.6.0, esp32 core 3.3.11, GFX Library for Arduino 1.6.7, FastLED 3.10.10; Python tools in `~/.venvs/esp32-c6`).

```sh
bash Desk/tools/build.sh                     # -> build/DeskOS/ (checks the 2.5 MB OTA slot and Chip ID 13)
FULL=1 bash Desk/tools/flash.sh first        # first install: whole 8 MB image, erases settings and apps
bash Desk/tools/flash.sh boot                # later: app0 only, keeps settings, OTA metadata and apps
bash Desk/test/run_host_tests.sh             # host tests (E1)
~/.venvs/esp32-c6/bin/python Desk/test/tools_test.py
~/.venvs/esp32-c6/bin/python Desk/tools/devtool.py token        # test API token (hash goes over USB)
DESK_HOST=<board ip> ~/.venvs/esp32-c6/bin/python Desk/test/api_test.py   # device API test (E2)
```

## First use

1. On first start the board opens a Wi-Fi access point `C6Desk-XXXX`; the screen shows its password.
2. Join it with a phone, open `http://192.168.4.1`, tap **Show code on device**, type the 6-digit code.
3. Settings → Wi-Fi: choose your network. Afterwards open `http://c6desk.local` (or the IP shown under Settings → Wi-Fi on the device).

Keys everywhere: **B (BOOT) long = back / exit**. On system screens A click opens, B click moves to the next item, A long to the previous one. Holding PLUS while powering on enters safe mode.

Writing apps: [`docs/02_APP_API.md`](docs/02_APP_API.md).


## Phase-A SDK experiment (not accepted yet)

The stock Arduino 3.3.11 SDK blocks cached execution during flash writes. A
continuous input test found up to 258 ms from a scheduled input edge to flush,
so phase A remains pending. `docs/06_EVIDENCE.md` retains the failed trials.

`tools/build_sdk.sh` builds a separate, pinned SDK with flash auto-suspend;
it never overwrites the installed Arduino core. On macOS it requires `uv`,
`git`, `jq`, GNU sed/awk/coreutils (`gsed`, `gawk`, `grealpath`). Build tools and
SDK downloads need several GB. The work directory must have no spaces; the
default is `/tmp/c6desk-toolchains` (`DESK_SDK_WORK` overrides it).

```sh
bash Desk/tools/build_sdk.sh
bash Desk/tools/build.sh
```

The SDK path is recorded in ignored `build/desk_sdk_path`. A selected custom
SDK uses a clean, separate Arduino compilation directory; the full trace is
`build/DeskOS/compile.log`. To use the stock SDK again, remove that path file.
The experimental SDK needs C6 revision >= 0.2 and a flash model accepted by
IDF's capability checks. Neither FORCE bypass is enabled. This board's chip
revision, JEDEC ID and SFDP readback are retained in `logs/a_*`.

Default flashing writes **app0 at 0x10000 only**. `BOOTSTRAP=1` additionally
writes bootloader, partitions and OTA selection data while retaining NVS and
appfs; `FULL=1` writes the merged 8 MB image and destroys those settings/data.
Do not use either mode as a routine update. After OTA changes the active slot,
use the OTA flow rather than assuming app0 is active.

阶段 C 候选新增设备计时页与全局提醒：A 开始/暂停，长按 A 取消；空闲时 B 切换倒计时/番茄钟，长按 B 返回。时长在管理网页 Settings 修改。提醒使前台 Lua 暂停，确认后恢复；启用 auto_next 时下一段计时立即运行。断电后按最近 NVS 检查点暂停恢复，断电期间时间未知。阶段证据/待验以 docs/00_PLAN.md 与 docs/06_EVIDENCE.md 为准。
