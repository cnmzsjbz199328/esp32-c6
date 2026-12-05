# 01 · 待上板验证与优化清单

| 字段 | 值 |
|---|---|
| 状态 | **V1–V9 已于 2026-12-06 在真机上完成（E2）**，结果见 §2 和 §5。O1 由 V3 确认有效 |
| 来源 | 2026-12-05 与官方文档 / 原理图的核对（见 `../README.md` 中的 "Cross-check against the official docs and schematic"） |
| 基线提交 | `dde82d5`（`main`，含 O1 修复），在分支 `bench/selftest-bringup` 上编译、烧录 |
| 证据等级 | E0 = 仅设计 · E1 = 编译通过 · E2 = 单项真机验证 · E3 = 连续运行 / 异常场景验证（沿用 `esp32-amoled` 的定义） |

> 规则：只编译通过的项目只能记为 E1，**不得**写成"已验证"。每一项上板后，在下面的表里补上日期、结果和串口输出摘录。

## 1. 连接与基线

1. 板子走原生 USB-Serial/JTAG（VID `0x303A` / PID `0x1001`）。Windows 上是 `USB Serial Device (COMxx)`，macOS 上是 `/dev/cu.usbmodem*`。注意：COM19 / `0x1A86` 不是这块板子。如果端口不出现，按住 BOOT 插上 USB，等 1–2 秒后松开。
2. 工具一次性安装：`bash SelfTest/tools/setup_toolchain.sh`（macOS；版本固定为 core 3.3.11、GFX 1.6.7、FastLED 3.10.10，esptool/pyserial 装在 `~/.venvs/esp32-c6`，不动系统 Python）。
3. 编译、检查 Chip ID、烧录、录串口一步完成：
   ```sh
   bash SelfTest/tools/bench_baseline.sh                 # SelfTest，40 s 串口日志 -> SelfTest/logs/baseline_<时间戳>.log
   SKETCH_DIR=SelfTest/bench/BenchChecks LOG_PREFIX=bench bash SelfTest/tools/bench_baseline.sh   # V4–V8 测试草图
   ```
   手动等价命令：
   ```sh
   arduino-cli compile --fqbn esp32:esp32:esp32c6:CDCOnBoot=cdc,FlashSize=8M,PartitionScheme=default_8MB SelfTest --output-dir build/SelfTest
   python -m esptool --chip esp32c6 image-info build/SelfTest/SelfTest.ino.merged.bin   # 必须是 Chip ID: 13 (ESP32-C6)
   python -m esptool --chip esp32c6 --port <PORT> --baud 1152000 write-flash 0x0 build/SelfTest/SelfTest.ino.merged.bin
   ```
4. 串口用 `SelfTest/tools/serial_capture.py` 录：先开端口、再用 RTS 复位（`--no-reset` 则只监听），掉线自动重连，**一定有时限**。不要用会一直占着端口的交互式监视器。

## 2. 待验证项（V = 验证）

| # | 项目 | 当前等级 | 怎么验证 | 预期 / 判定 | 结果 |
|---|---|---|---|---|---|
| V1 | ES7210 检查（I2C `0x40`） | **E2** | 看串口里的 `[PASS] I2C` 行 | 出现 `18 40 (ES8311+ES7210 ok)`；缺任何一个都是 WARN | **2026-12-06 PASS**。`[PASS] I2C      18 40 (ES8311+ES7210 ok)`（`logs/baseline_20261206_004344.log`，复位后的第二次运行也一样） |
| V2 | Wi-Fi 扫描测试 | **E2** | 看串口里的 `WiFi` 行 | 有 AP 的环境下应为 PASS，并给出 AP 数量和最强 RSSI。扫描报错记为 FAIL | **2026-12-06 PASS**。`[PASS] WiFi     4 networks, best -51 dBm`（同上）；BenchChecks 的 5 次扫描分别看到 4 / 6 / 5 / 5 / 5 个 AP |
| V3 | **SPI2 总线修复（O1）** | **E2** | 观察 LCD：SD 测试之后的 `WiFi` / `Bat` / `LED` 三行和最底部的汇总行有没有显示出来。可选：先烧一次 `af04486`，看原问题是否出现（这几行缺失），作为对照 | 全部显示 → O1 有效，记为 E2。如果仍缺失，记下串口输出（特别是有没有 `SPI.begin() failed`），先别改 SD 代码 | **2026-12-06 PASS**。肉眼确认屏幕上 8 行（含 SD 之后的 WiFi / Bat / LED）和底部汇总 `6P 1W 0F` 全部显示；串口没有 `SPI.begin() failed`，汇总 `=== Summary: 6 PASS, 1 WARN, 0 FAIL ===`。SD 仍是 WARN（5 次挂载都失败），按 §4 只记录、不追查。`af04486` 对照实验没有做（结果已是正向，没有必要） |
| V4 | LCD 偏移量（col 2 / row 3） | **E2** | 烧录一个四边各画 1px 边框的测试图案 | 四条边都完整可见，没有被裁掉或错位 | **2026-12-06 PASS**。BenchChecks `4`：最外圈 1 px 上红 / 右绿 / 下蓝 / 左黄四条边都完整可见，内侧白框与彩边之间的 2 px 黑缝四边均匀（肉眼确认）。偏移 col 2 / row 3 正确 |
| V5 | LED 环的物理顺序 | **E2** | 让 LED 0→7 依次点亮，记下每个序号在板子上的方位（从哪颗开始、顺时针还是逆时针） | 记下"序号 → 方位"的对应表。UI 的环形布局要和它对上（见 02 号文档） | **2026-12-06**：以屏幕文字正向的上方为 12 点，**LED 0 在 9 点，序号沿顺时针递增**，每颗 45°，LED 7 之后回到 LED 0（闭合）。对应表见 §5.2；UI 映射 `kLedForSlot[k] = (k + 2) % 8`。方法：BenchChecks `p` 步进模式（当前白、上一颗暗红，按 PLUS 前进），日志 `logs/v5_led_step_20261206_084348.log`。第一次用 1.5 s 自动轮播时的观察（绿在 9 点、红在两者之间、蓝在 12 点）当时被我判为自相矛盾而作废；**更正（2026-12-06 P2）**：灯环的颜色顺序是 RGB 而不是 GRB，红绿互换，所以那次看到的绿 = LED 0、红 = LED 1、蓝 = LED 2，与最终结果完全一致，并不矛盾 |
| V6 | 背光 PWM | **E2** | 用 LEDC 在 GPIO6 上以 5 kHz 输出 0 / 25 / 50 / 100% 占空比 | 亮度能明显分档，且不闪烁。官方 BSP 用的是 5 kHz、10 位分辨率 | **2026-12-06 PASS**。`ledcAttach(6, 5000, 10)`，占空比 1023 / 511 / 255 / 0；肉眼确认 4 档分明、无闪烁（BenchChecks `b` 步进模式，`logs/v6_backlight_step_*.log`） |
| V7 | 整屏刷新耗时 | **E2** | 在 32 KB 的 `Arduino_Canvas` 上调用 `flush()` 100 次，取平均耗时 | 记下 ms/帧。如果 ≤ 15 ms，就可以按 30 FPS 做动画（见 02 号文档） | **2026-12-06**：驱动默认时钟（请求 27 MHz，实际 20 MHz）下 **15.77 ms**（5 次启动的平均值在 15.77–15.89 之间，引用的这次 min 15.76，max 15.83），略超门槛；**LCD SPI 设为 40 MHz 后 9.16 ms**（min 9.15，max 9.31），细节图（色条 + 1 px 棋盘格 + 彩边）肉眼确认干净。结论：UI 用 40 MHz，满足 30 FPS。见 §5.3 |
| V8 | 剩余堆内存 | **E2** | 分别在 Wi-Fi 扫描前后、Canvas 分配后打印 `ESP.getFreeHeap()` 和 `ESP.getMaxAllocHeap()` | 分配 Canvas 后，剩余堆仍 ≥ 120 KB | **2026-12-06 PASS**。Canvas 后 free 330 400 / max_alloc 311 284；Wi-Fi 开启扫描后 276 620 / 258 036；`WIFI_OFF` 后 312 196 / 262 132；全程 min_free 274 164。见 §5.4 |
| V9 | 按键边沿（`loop()` 里的监视器） | **E2** | 依次单击、长按 BOOT 和 PLUS | 串口里 `DOWN` / `UP` 成对出现，没有抖动 | **2026-12-06 PASS**。BOOT 单击、BOOT 长按、PLUS 单击、PLUS 长按，串口依次 4 对 `DOWN`/`UP`，没有多余边沿（`logs/v9_buttons_20261206_075546.log`） |

## 3. 待优化项（O = 优化）

| # | 项目 | 前置条件 | 做法 | 备注 |
|---|---|---|---|---|
| O1 | **SPI2 总线的归属** | ✅ 你已明确同意（2026-12-05）。项目规则是没有你的明确要求不再调试 SD，这次只改总线归属 | **已写进代码（2026-12-05），V3 真机确认有效（E2，2026-12-06）**：`setup()` 一开始调用 `spi_bus_begin()`，先把 LCD 和 SD 的 CS 都拉高，再用 SCLK=1、MISO=16、MOSI=2 启动全局 `SPI`。LCD（`Arduino_HWSPI`，共享模式，每次写入单独开一个 transaction）和 `SD.begin(PIN_SD_CS, SPI, 400000)` 都用这个对象；删掉了局部的 `SPIClass`。`pins.h` 新增 `PIN_SPI_*`，并用 `static_assert` 保证 LCD 和 SD 的 SCLK/MOSI 是同一组引脚 | 做法和官方 BSP 一致：`bsp_spi.c` 先初始化总线，LCD 和 SD 作为两个设备挂上去。核对过 core 3.3.11 源码：`SPIClass::begin()` 在总线已启动时直接返回，`SD.end()` 不会调用 `SPI.end()`。挂载逻辑（5 次、400 kHz）没动 |
| O2 | LCD 测试太弱 | O1 ✅ | 测试图案改为"边框 + 色条"，在屏幕上让人确认，不再只比较 `width()`/`height()` | **已完成（P2，E2，2026-12-06）**：LCD 详情卡三种图案（纯色 1 px 四边 + 色条 + 灰阶 + 1 px 棋盘格 / 32 级灰阶 / 全白），你肉眼确认四边完整、图案正常；LCD 测试改判 INFO（D4） |
| O3 | 音频数据通路（I2S）没有测试 | V1 ✅ | 可以复用 `../esp32-c6-hub/spikes/es7210_bringup` 的经验（那边已在真机上验证过 ES7210 双通道采集）。先做麦克风电平条，再做喇叭提示音（PA_CTRL=GPIO15） | **跳过（你的决定，2026-12-06）**：这台 Mac 上没有 `esp32-c6-hub`，也就没有那份 spike 代码。Audio 详情卡如实显示 `I2S NOT TESTED`；需要验证音频时用 `firmware/ESP32-C6-LCD-0.85_FactoryOnly_20260507.bin` 或 ESP-IDF `01_factory`。见 02 号文档 D6 |
| O4 | 合并上游 `b73e562` | 无 | **已完成（2026-12-06）**：添加远程 `upstream`（`waveshareteam/ESP32-C6-LCD-0.85`），`git merge --no-ff upstream/main`，无冲突。CLAUDE.md、`SelfTest/README.md` 里的 `Firmware/` 路径已改成 `firmware/`；macOS 不区分大小写，合并后确认磁盘上的目录名也是小写 | **更正**：所谓「新增」的 `ESP32-C6-LCD-0.85_FactoryOnly_20260507.bin` 其实是 `Firmware/01_factory.bin` 的原样改名（git `R100`，`Chip ID: 13`），不是新固件。`firmware/examples/` 下 4 个 bin 仍是 `Chip ID: 9 (ESP32-S3)` |
| O5 | 图形化 UI | V3 ✅、V5 ✅、V7 ✅、V8 ✅ | 见 `02_UI_REDESIGN_PLAN.md` | 界面语言已定为英文（D1）。LCD SPI 用 40 MHz（V7），LED 映射 `(k+2)%8`（V5）。**P1、P2、P4 已完成（E2，2026-12-06）；P3 按你的决定跳过**，见 02 号文档 §11 |

## 4. 已知但暂不处理（保持原样）

- **SD 挂载时好时坏**：引脚和 400 kHz 初始化频率都已在真机上确认正确，但挂载不稳定的原因没查清。**除非你明确要求，否则不再调试。** O1 只修了总线归属问题，没有追查挂载失败。2026-12-06 日志里的两次 SelfTest 运行（O1 之后）SD 都是 5/5 失败，结果和 O1 之前的后几次一样；只记录，不追查。
- **SD 的新观察（只记录，未追查）**：2026-12-06 09:16 和 09:18 两次 P1 开机，SD 都在第 1 次尝试就挂载成功（`29819 MB @ 400000Hz (attempt 1/5)`，`logs/p1_boot_*.log`），而当天 00:43 和 00:45 的两次是 5/5 失败。期间没有改过挂载代码，变化的只有：换了 USB 口，以及 SPI 时钟改为 40 MHz（只影响 LCD）。按约定不调试。
- **电池 ADC 换算成 mV**：同样按你之前的决定，暂不处理。（参考：2026-12-06 原始值 1410–1412。）

## 5. 上板记录（2026-12-06）

### 5.1 环境

| 项目 | 值 |
|---|---|
| 主机 | macOS（Apple Silicon），端口 `/dev/cu.usbmodem211301` |
| 芯片 | `ESP32-C6FH8 (QFN32) (revision v0.2)`，8 MB 内置 Flash，40 MHz 晶振，BASE MAC `b0:a6:04:8a:ce:dc`（`esptool flash-id`，`logs/chipinfo_20261206_090314.log`） |
| 工具 | arduino-cli 1.6.0，esp32:esp32 3.3.11，GFX Library for Arduino 1.6.7，FastLED 3.10.10，esptool 5.7.0，pyserial 3.5（Python 3.10 venv） |
| 镜像 | `SelfTest.ino.merged.bin`：`image-info` 显示 `Chip ID: 13 (ESP32-C6)`，校验有效；程序 1 171 632 B（35 %），全局变量 47 516 B |
| 烧录前 | 板上原来跑的是 `esp32-c6-hub` 的 shell 固件（`=== esp32-c6-hub shell: Gate 1 Phase 2+3 ===`，见 `logs/preflash_20261206_004109.log`）。整片 8 MB 已备份到本机 `build/backup/flash_before_selftest_20261206.bin`（被 git 忽略，未提交；SHA-256 `f9d4086962d8314a4926bae57eccb82f2a7e0afcb644fa7a49a2b0121d9eee6b`），需要时 `write-flash 0x0` 原样恢复 |

**连接上遇到的两个问题（已解决，记录备查）：**

1. 第一次经过 USB hub / AV 转接器连接时，板子能枚举、主机能发数据，但芯片发回的字节一个都收不到（`esptool --trace` 只有 `Write`，全部 `No serial data received`）。换了线 / hub 口之后正常。**连不上时先换线或换口，再怀疑固件。**
2. macOS 打开串口时会把 DTR/RTS 都拉高，pyserial 接着按"先 DTR、后 RTS"清零，中间经过 DTR=0、RTS=1，USB-Serial/JTAG 把这当成复位，所以"只监听"也会让芯片重启（作废的日志：`logs/v9_buttons_20261206_004524_void_reset_on_open.log`）。`serial_capture.py` 改为以 DTR=1、RTS=0 打开，再放开 DTR，已验证不再复位。

### 5.2 LED 环方位（V5）

以屏幕文字正向的上方为 12 点：

| LED 序号 | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| 钟点 | 9:00 | 10:30 | 12:00 | 1:30 | 3:00 | 4:30 | 6:00 | 7:30 |
| UI 弧段 k（12 点起顺时针） | 6 | 7 | 0 | 1 | 2 | 3 | 4 | 5 |

LED 0 的方位和"顺时针、相邻、闭合"由肉眼确认；中间各颗的钟点按 8 颗等距推出。`kLedForSlot[k] = (k + 2) % 8`。

**颜色顺序（P2 实测，2026-12-06）**：灯环是 **RGB**，不是 WS2812B 惯用的 GRB。按 GRB 发送时天蓝显示为紫、红显示为绿、绿显示为品红；改成 RGB 后五种模式都和屏幕镜像一致（肉眼确认，`logs/p2_handson2_20261206_094723.log`）。官方 Arduino 例程 `03_ws2812b_example` 用的就是 `COLOR_ORDER RGB`，官方 BSP 则以 `led_strip_set_pixel(strip, i, g, r, b)` 做同样的对调。V5 用的是白灯加单色标记（标记色会被红绿互换，但判断是相对的），V6 的档位指示灯是蓝色（不受红绿互换影响），两项结论都不变。`pins.h` 的 `RGB_LED_ORDER`。

### 5.3 刷新耗时（V7）

| LCD SPI 时钟 | 平均 | 最小 | 最大 | 理论上限 FPS | 画面 |
|---|---|---|---|---|---|
| 驱动默认（`Arduino_ST7735` 请求 27 MHz，实际 20 MHz） | 15.77 ms | 15.76 | 15.83 | 63 | 正常（V3/V4） |
| 40 MHz | 9.16 ms | 9.15 | 9.31 | 109 | 细节图干净（肉眼） |

原因（2026-12-06 P0 验收时更正，查自 core 3.3.11 源码；未用示波器测）：C6 的 SPI 时钟由 40 MHz 晶振分频（`APB_CLK_FREQ` = 40 MHz），而且分频结果不会超过请求值，所以请求 27 MHz 实际是 20 MHz，40 MHz 就是上限（请求更高也只有 40 MHz）。按每帧约 2.6 ms 的固定开销加 32 KB 传输时间（20 MHz 时 13.1 ms，40 MHz 时 6.55 ms），两组实测都能对上。之前写的「时钟源是 80 MHz」是错的。40 MHz 只是单次会话的肉眼确认（E2），长时间稳定性属于 E3，没有验证。

### 5.4 堆内存（V8）

| 阶段 | free | max_alloc | min_free |
|---|---|---|---|
| 启动 | 366 956 | 344 052 | 361 968 |
| gfx begin 后 | 366 512 | 344 052 | 361 912 |
| FastLED 后 | 363 284 | 344 052 | 361 912 |
| Canvas 分配后 | 330 400 | 311 284 | 330 400 |
| Wi-Fi 扫描前 | 330 136 | 311 284 | 330 024 |
| 扫描后（Wi-Fi 仍开） | 276 620 | 258 036 | 274 164 |
| `WIFI_OFF` 后 | 312 196 | 262 132 | 274 164 |

先分配 Canvas 再开 Wi-Fi（R3），全程余量都在 250 KB 以上。

### 5.5 工具与日志

- `tools/setup_toolchain.sh`：一次性安装，版本固定，不覆盖已有配置。
- `tools/bench_baseline.sh`：编译 → 检查 Chip ID 13 → 烧录 → 录串口；`SelfTest/bench/` 下的草图会自动加上 `pins.h` 的 include 路径。
- `tools/serial_capture.py`：有时限的串口录制，可发送命令（`--send`，2026-12-06 起会在日志里记一行 `[host] sent ...`；之前的日志只能从回显反推发了什么命令）、遇到指定文本提前结束（`--until`）。
- `bench/BenchChecks/`：V4–V8 测试草图，串口命令 `4 5 6 7 8 w f d p b n q h`（见文件头）。
- `logs/`：本次所有串口原始日志。
