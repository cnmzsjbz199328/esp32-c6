# 01 · 待上板验证与优化清单

| 字段 | 值 |
|---|---|
| 状态 | **等待连接设备**：以下各项都还没在真机上跑过 |
| 来源 | 2026-12-05 与官方文档 / 原理图的核对（见 `../README.md` 中的 "Cross-check against the official docs and schematic"） |
| 基线提交 | `af04486`（SelfTest 新增 Wi-Fi 扫描和 ES7210 检查），以及其后的 O1 修复（SPI 总线只初始化一次，2026-12-05）。都只编译通过过 |
| 证据等级 | E0 = 仅设计 · E1 = 编译通过 · E2 = 单项真机验证 · E3 = 连续运行 / 异常场景验证（沿用 `esp32-amoled` 的定义） |

> 规则：只编译通过的项目只能记为 E1，**不得**写成"已验证"。每一项上板后，在下面的表里补上日期、结果和串口输出摘录。

## 1. 连接与基线

1. 按住 BOOT 插上 USB，等 1–2 秒后松开。设备管理器里应出现 `USB Serial Device (COMxx)`，VID 应为 `0x303A`。注意：COM19 / `0x1A86` 不是这块板子。
2. 编译当前的 `main` 并烧录（已包含 O1 修复）：
   ```sh
   arduino-cli compile --fqbn esp32:esp32:esp32c6:CDCOnBoot=cdc,FlashSize=8M,PartitionScheme=default_8MB SelfTest --output-dir <build_dir>
   python -m esptool --chip esp32c6 --port COMxx --baud 1152000 write_flash 0x0 <build_dir>/SelfTest.ino.merged.bin
   ```
3. 以 115200 波特率保存一份完整的串口输出，作为后续对比的基线。

## 2. 待验证项（V = 验证）

| # | 项目 | 当前等级 | 怎么验证 | 预期 / 判定 | 结果 |
|---|---|---|---|---|---|
| V1 | ES7210 检查（I2C `0x40`） | E1 | 看串口里的 `[PASS] I2C` 行 | 出现 `18 40 (ES8311+ES7210 ok)`；缺任何一个都是 WARN | — |
| V2 | Wi-Fi 扫描测试 | E1 | 看串口里的 `WiFi` 行 | 有 AP 的环境下应为 PASS，并给出 AP 数量和最强 RSSI。扫描报错记为 FAIL | — |
| V3 | **SPI2 总线修复（O1）** | E1（修复已写进代码，只编译通过） | 观察 LCD：SD 测试之后的 `WiFi` / `Bat` / `LED` 三行和最底部的汇总行有没有显示出来。可选：先烧一次 `af04486`，看原问题是否出现（这几行缺失），作为对照 | 全部显示 → O1 有效，记为 E2。如果仍缺失，记下串口输出（特别是有没有 `SPI.begin() failed`），先别改 SD 代码 | — |
| V4 | LCD 偏移量（col 2 / row 3） | E2（只看过"能显示"） | 烧录一个四边各画 1px 边框的测试图案 | 四条边都完整可见，没有被裁掉或错位 | — |
| V5 | LED 环的物理顺序 | 未知 | 让 LED 0→7 依次点亮，记下每个序号在板子上的方位（从哪颗开始、顺时针还是逆时针） | 记下"序号 → 方位"的对应表。UI 的环形布局要和它对上（见 02 号文档） | — |
| V6 | 背光 PWM | 未知 | 用 LEDC 在 GPIO6 上以 5 kHz 输出 0 / 25 / 50 / 100% 占空比 | 亮度能明显分档，且不闪烁。官方 BSP 用的是 5 kHz、10 位分辨率 | — |
| V7 | 整屏刷新耗时 | 未知 | 在 32 KB 的 `Arduino_Canvas` 上调用 `flush()` 100 次，取平均耗时 | 记下 ms/帧。如果 ≤ 15 ms，就可以按 30 FPS 做动画（见 02 号文档） | — |
| V8 | 剩余堆内存 | 未知 | 分别在 Wi-Fi 扫描前后、Canvas 分配后打印 `ESP.getFreeHeap()` 和 `ESP.getMaxAllocHeap()` | 分配 Canvas 后，剩余堆仍 ≥ 120 KB | — |
| V9 | 按键边沿（`loop()` 里的监视器） | E2（只验证过空闲电平） | 依次单击、长按 BOOT 和 PLUS | 串口里 `DOWN` / `UP` 成对出现，没有抖动 | — |

## 3. 待优化项（O = 优化）

| # | 项目 | 前置条件 | 做法 | 备注 |
|---|---|---|---|---|
| O1 | **SPI2 总线的归属** | ✅ 你已明确同意（2026-12-05）。项目规则是没有你的明确要求不再调试 SD，这次只改总线归属 | **已写进代码（E1，2026-12-05）**：`setup()` 一开始调用 `spi_bus_begin()`，先把 LCD 和 SD 的 CS 都拉高，再用 SCLK=1、MISO=16、MOSI=2 启动全局 `SPI`。LCD（`Arduino_HWSPI`，共享模式，每次写入单独开一个 transaction）和 `SD.begin(PIN_SD_CS, SPI, 400000)` 都用这个对象；删掉了局部的 `SPIClass`。`pins.h` 新增 `PIN_SPI_*`，并用 `static_assert` 保证 LCD 和 SD 的 SCLK/MOSI 是同一组引脚 | 做法和官方 BSP 一致：`bsp_spi.c` 先初始化总线，LCD 和 SD 作为两个设备挂上去。核对过 core 3.3.11 源码：`SPIClass::begin()` 在总线已启动时直接返回，`SD.end()` 不会调用 `SPI.end()`。挂载逻辑（5 次、400 kHz）没动。**这是图形化 UI 的前提**；真机确认见 V3 |
| O2 | LCD 测试太弱 | O1 | 测试图案改为"边框 + 色条"，在屏幕上让人确认，不再只比较 `width()`/`height()` | 并入 02 号文档里的 LCD 详情卡 |
| O3 | 音频数据通路（I2S）没有测试 | V1 | 可以复用 `../esp32-c6-hub/spikes/es7210_bringup` 的经验（那边已在真机上验证过 ES7210 双通道采集）。先做麦克风电平条，再做喇叭提示音（PA_CTRL=GPIO15） | 放到 02 号文档的 Phase 3 |
| O4 | 合并上游 `b73e562` | 无 | 先 `git fetch upstream`，再 merge。注意上游把 `Firmware/` 改名成了 `firmware/`，CLAUDE.md 和 README 里的路径要跟着改 | 新增了官方 C6 出厂固件 `ESP32-C6-LCD-0.85_FactoryOnly_20260507.bin` |
| O5 | 图形化 UI | V3（确认 O1）、V5、V7、V8 | 见 `02_UI_REDESIGN_PLAN.md` | 界面语言已定为英文（D1） |

## 4. 已知但暂不处理（保持原样）

- **SD 挂载时好时坏**：引脚和 400 kHz 初始化频率都已在真机上确认正确，但挂载不稳定的原因没查清。**除非你明确要求，否则不再调试。** O1 只修了总线归属问题，没有追查挂载失败。O1 会在第一次总线通信前就把 SD 的 CS 拉高，所以挂载结果可能会和以前不同。如果有变化，只在 V3 的结果里记一笔，不追查。
- **电池 ADC 换算成 mV**：同样按你之前的决定，暂不处理。
