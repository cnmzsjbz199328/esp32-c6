# 02 · SelfTest 图形化 UI 优化方案

| 字段 | 值 |
|---|---|
| 版本 | v0.4（2026-12-06）：P0、P1、P2、P4 均已在真机验收（E2），见 §11；P3 按你的决定跳过（D6）；后续开发参考 [Waveshare-wulu/desk-buddy](https://github.com/Waveshare-wulu/desk-buddy)（D7） |
| 证据等级 | §1–§8 是设计（E0）。`ui_mockups/*.png` 由脚本渲染，**不是**真机截图；真机截图在 `ui_device/`，由 `../tools/serial_screenshot.py` 从设备画布取得 |
| 前置条件 | `01_PENDING_BENCH_CHECKS.md` 中的 V3、V5、V7、V8 已在真机上完成（2026-12-06）。O1 由 V3 确认有效 |
| 效果图 | `ui_mockups/*.png`，由 `../tools/render_ui_mockups.py` 生成（按 128×128 绘制、颜色量化为 RGB565、4 倍最近邻放大） |

![真机截图总览](ui_device/ui_device_sheet.png)

上图是**真机截图**（设备画布经串口取出，`../tools/capture_ui_screens.sh` 一键生成，E2）。原来的设计效果图（E0）仍保留在 [`ui_mockups/ui_mockups_sheet.png`](ui_mockups/ui_mockups_sheet.png)，用于对照设计意图。

## 1. 目标与边界

**现状**：`SelfTest.ino` 的 `report()` 把结果逐行打印在屏幕上，形如 `PASS LCD`、`WARN SD`，左上角起每行 8 px，最后加一行汇总（见效果图 *Before*）。这就是"列表式界面"：只能从上往下读，看不出哪些硬件已经覆盖、哪些没有，也没有任何交互。

**目标**
1. **扫一眼就知道结果**：不读文字，也能看出几项通过、哪一项有问题、问题在什么位置。
2. **能交互**：用两个按键浏览每个模块的详情，并能在模块内触发动作，例如 Wi-Fi 重扫、切换 LED 模式。
3. **如实标注**：没有覆盖到的能力明确标为 `NOT TESTED`，没有校准的值标为 `RAW`。不显示伪造的数值。
4. **结构可复用**：主题、图标、输入和渲染层与测试逻辑分开，以后可以移植到 `esp32-c6-hub` 的启动器（见 §9）。

**不在本方案范围内**：BLE 遥控、多应用启动器（属于 `esp32-c6-hub`）；SD 挂载不稳定的排查；电池 mV 换算。

## 2. 参考项目借鉴了什么

| 来源 | 借鉴 | 不借鉴 / 调整 |
|---|---|---|
| `esp32-amoled` `docs/amoled_206_design/02_UI_SYSTEM.md` | §2 主题色 token（深黑底、少量语义高亮）；§1.1 信息节制（进入详情后不重复写应用名，提示文字只用于不可逆、难以发现或用于错误恢复的操作）；状态不能只靠颜色区分；§6：静态页面按事件重绘，动画页面先画到画布再整帧刷新，220 ms ease-out，约 30 FPS；E0–E3 证据等级 | 410×502 的栅格和圆角遮罩不适用；LVGL 方案见 §8 |
| `esp32-amoled` CLAUDE.md "四件套" | 逻辑层只用 `stdint`、不依赖 Arduino，时间由调用方传入 `now_ms`，可以在电脑上测试；渲染层只读取数据快照 | 不做 SDL 主机模拟器；用 Python 效果图加 g++ 逻辑测试代替（见 §7） |
| `esp32-lcd154` `home_carousel.cpp` | 220 ms 三次方 ease-out（`1-(1-p)^3`）；33 ms 一帧；导航方向排队（动画进行中按键不丢失）；双缓冲失败时退回直接绘制；分页点 | 该板有 PSRAM，这里没有，所以只用一块 32 KB 的单缓冲画布（§6） |
| `esp32-lcd154` `interactive_test.cpp` | 每个页面一个 `render_*()`，按键统一经 `dispatch_key()` 处理；需要定时刷新的页面在 step 中轮询；"标准输入等价原则"（本地按键和远程输入走同一条路径） | — |
| `esp32_test/boards/lcd_085`（同为 128×128、两键，经 `esp32-c6-hub` 的 `UI_LAUNCHER_BLE_PLAN.md` §3.3 转述） | 按键手势：单击 / 长按 600 ms，去抖 30 ms | **它的 `draw_list_row` 列表式界面正是本方案要替换的** |
| `esp32-c6-hub` `spikes/es7210_bringup` | ES7210 双通道采集已在真机上验证，Phase 3 的麦克风电平条直接复用 | hub 的 UI 方案（§7）为省内存选了无帧缓冲直绘；SelfTest 用途单一，内存充裕，所以选画布（§6） |

## 3. 硬件约束及其影响

| 约束 | 影响 |
|---|---|
| 0.85 英寸 128×128 ST7735 IPS，偏移 col 2 / row 3 | 文字必须大且少；以图标、形状和环形布局为主，一屏只放一个主要信息 |
| 无触摸，只有 BOOT（GPIO9）和 PLUS（GPIO18）两个键；PWR 是纯硬件键，固件读不到 | 交互只有 4 个手势（§5.2）；BOOT 是 strapping 引脚，但运行时长按没有影响 |
| 无 PSRAM，512 KB SRAM，单核 RISC-V | 一块 32 KB 画布可以接受（当前空闲约 278 KB，但 Wi-Fi 运行时会占掉一部分，见 V8）；不用双缓冲；渲染不能阻塞 |
| LCD 与 SD 共用唯一的 SPI2 | O1 已实施（E1）：总线只初始化一次，LCD 和 SD 共用全局 `SPI`。刷屏和 SD 测试仍不能交错进行 |
| **8 颗 WS2812B 呈环形排列**，SelfTest 刚好也有 **8 项测试** | 这是整个方案的设计核心（§4） |

## 4. 设计核心：8 段环

**8 项测试 ↔ 屏幕上 8 段环 ↔ 板上 8 颗环形 LED，三者一一对应。**

- 屏幕边缘是 8 段弧（半径 57–62 px），从 12 点钟方向开始顺时针排列，第 k 段对应第 k 项测试（顺序与现在的 `setup()` 一致：LCD、背光、音频 I2C、按键、SD、Wi-Fi、电池、LED）。
- 弧段内侧半径 42 px 处放该项的 15×15 图标。
- 中心区（半径 ≤ 30 px）显示当前项：扫描时显示正在运行的测试，总览时显示焦点项及其关键数值。
- 屏幕四角（环外的空白）显示 PASS / WARN / FAIL / INFO 的计数。
- 板上 LED 环与屏幕环同步显示：第 k 颗 LED 显示第 k 段的状态色，低亮度显示，焦点项稍亮。**V5 测出的"LED 序号 → 物理方位"要映射到弧段位置**（`kLedForSlot[8]`），保证屏幕上和板子上同一方位的颜色一致。

这样启动约 6 秒后，屏幕和 LED 环会同时显示结果，不用看屏幕上的字也能知道哪个位置出了问题。

### 4.1 状态编码（形状 + 颜色双通道）

| 状态 | 字形 | 颜色 token | 弧段 |
|---|---|---|---|
| PASS | ✓ | `positive` #34D399 | 实心 |
| WARN | △! | `caution` #FBBF24 | 实心 |
| FAIL | ✗ | `danger` #F87171 | 实心 |
| INFO | i | `muted` #CBD5E1 | 实心 |
| 运行中 | 图标为 `primary` 色 | `primary` #38BDF8 | 按进度扫过 |
| 未运行 | ○ | `track` #1E293B | 只画轨道 |
| 能力未覆盖 | 文字 `NOT TESTED` | `caution` | —（例如 I2S 数据通路） |

颜色全部在 `ui_theme.h` 里集中定义为 RGB565 常量。页面代码中禁止直接写颜色字面量（沿用 amoled 的 `check_amoled_ui.py` 规则，可以用 grep 实现为提交前检查）。

## 5. 页面与交互

### 5.1 页面流转

```text
上电 ─▶ Scan（逐项运行 8 项测试，弧段依次填色）
           │ 全部完成后停 600 ms，自动进入
           ▼
        Overview（环 + 焦点）  ◀── PLUS 长按 ───  Detail[k]（详情卡）
           │  PLUS 单击 ─────────────────────▶      │ BOOT 单击 / 长按：下一张 / 上一张
           │  BOOT：焦点沿环移动                     │ PLUS 单击：执行本卡动作
           │  PLUS 长按：重新运行全部测试 ─▶ Scan
```

进入 Overview 时，焦点放在**第一个 WARN 或 FAIL 项**上（INFO 视为中性，见 D4）；没有 WARN/FAIL 则放在第 0 项。

### 5.2 按键映射

| 手势 | Scan | Overview | Detail |
|---|---|---|---|
| BOOT 单击 | 忽略 | 焦点顺时针移动一格（220 ms 缓动） | 下一张卡 |
| BOOT 长按 ≥ 600 ms | 忽略 | 焦点逆时针移动一格 | 上一张卡 |
| PLUS 单击 | 忽略 | 打开焦点项的详情卡 | 执行本卡动作（§5.3） |
| PLUS 长按 ≥ 600 ms | 忽略 | 重新运行全部测试 | 返回 Overview |

去抖 30 ms。动画进行中按下的键进入方向队列（最多 8 个，沿用 lcd154 的做法），不会丢失。按键先转换成语义事件（`Next` / `Prev` / `Enter` / `Back`），以后接入 BLE 时直接复用同一套事件（标准输入等价原则）。

### 5.3 详情卡

所有详情卡共用一个外框：顶部 0–15 px 是标题栏（图标、短名称、右侧状态胶囊）；中间 18–116 px 是正文；底部 120–126 px 是 8 个分页点，每个点的颜色就是对应项的状态，所以分页点同时也是一条微型汇总。

| 卡片 | 正文（图形化） | PLUS 单击动作 | 备注 |
|---|---|---|---|
| LCD | 四边 1 px 边框 + 色条 + 灰阶 | 切换测试图案 | **替代现在形同虚设的 `width()==128` 检查**（O2），由人眼确认偏移量是否正确 |
| Light | 亮度条 + 当前档位 | 切换亮度档 0/25/50/100%（LEDC，5 kHz） | 依赖 V6 |
| Audio | I2C 拓扑图：C6 → 总线 → ES8311（0x18 DAC）/ ES7210（0x40 MIC），每颗芯片带 ✓/✗；底部 `I2S NOT TESTED` | 无（Phase 3 改为播放提示音 / 显示麦克风电平） | 见效果图 04 |
| Keys | 两个按键图形，按下时填充；显示按下次数和最近一次按下时长 | 进入按键测试模式（此时按键只做显示，不做导航；首按前 10 秒、之后 5 秒无操作自动退出，见 D8） | 解决"按键既用来导航、又要被测试"的冲突 |
| SD | 大号 SD 图标；`0/5` 次挂载成功；5 个格子分别显示每次尝试的结果；已确认的事实（pins ✓、400k ✓） | 重试挂载 | **重试只是重新跑一遍现有的挂载测试（逻辑不变）。等 V3 在真机上确认 O1 修复有效后再启用；在此之前只显示结果** |
| Wi-Fi | 大号 AP 数量、最强 RSSI、前 7 个 AP 的 RSSI 柱状图，带 −70 dBm 参考线 | 重新扫描（异步） | 见效果图 03 |
| Batt | 原始 ADC 值，标注 `RAW`；最近 60 次采样的折线 | 无 | 只显示原始值，不显示百分比或 mV（电池换算不在本方案范围内） |
| LED | 屏幕上画出 LED 环的镜像，与实物同步 | 切换模式：status → chase → R → G → B | 依赖 V5；见效果图 06 |

## 6. 视觉规范与渲染

### 6.1 128×128 布局（全部常量只在 `ui_theme.h` 中定义一次）

| 区域 | 几何 |
|---|---|
| 状态环 | 圆心 (64,64)，半径 57–62；每段 38°（45° 减去 7° 间隙）；焦点段线宽 6，其余线宽 4 |
| 图标轨道 | 半径 42；图标 15×15；焦点圈半径 11 |
| 中心区 | 半径 ≤ 30：状态字形（18×16，即 2 倍）、名称、一个关键数值 |
| 四角计数 | (2,2) PASS · (125,2) WARN · (2,116) FAIL · (125,116) INFO；计数为 0 时用 `dim` 色 |
| 详情卡 | 标题栏 y 0–15 · 正文 y 18–116 · 分页点 y 120–126 |

### 6.2 字体与图标
- 字体用 Arduino_GFX 自带的 u8g2 字体支持（官方例程 `06_gfx_u8g2_font` 已用过）。候选：标签用 `u8g2_font_6x10_tr`，名称用 `u8g2_font_helvB08_tr`，大数字用 `u8g2_font_logisoso16_tn` / `logisoso24_tn`（只含数字，体积小）。具体在 Phase 1 实测后确定。
- 界面语言**已定为英文**（D1，2026-12-05）：短标签 ≤ 6 个字符，只用上面这些 ASCII 字体，不引入中文字库。
- 图标和状态字形都是 1-bit 点阵，**以 `render_ui_mockups.py` 里的字符网格为唯一来源**。Phase 1 给脚本加上 `--emit-header`，由它生成 `ui_icons.h`，保证效果图和固件用的是同一套图标。8 个 15×15 图标总共约 240 字节。

### 6.3 渲染模型
- **一块整帧 `Arduino_Canvas`**（128×128×2 B = 32 KB，放在内部 SRAM）：每帧先画到画布，再 `flush()` 整帧推到屏幕。不会出现一边擦一边画造成的闪烁。分配失败时退回直接绘制，并关闭动画（lcd154 的做法）。
- **只在动画时按帧刷新**：焦点移动、弧段扫过时按 33 ms 一帧（约 30 FPS）刷新，持续 220 ms ease-out。静止时只在事件或数据变化时重绘一次。电池卡这类实时值最多 1 Hz 刷新。
- 刷新成本：32 KB 在 40 MHz 下理论上约 6.6 ms 传完，实际值由 V7 实测。**≤ 15 ms 才能保证 30 FPS**；如果超出，把动画降到 15 FPS，或者只刷新环所在的区域。
- **测试不能阻塞动画**：Wi-Fi 改用异步扫描（`scanNetworks(true)` 后轮询 `scanComplete()`）。其他测试都在 200 ms 内完成，测试前后各刷新一帧即可。SD 测试期间不刷屏（两者共用总线）。
- **串口输出格式保持不变**（`[PASS] LCD ...`），便于记录日志和与 `af04486` 的基线对比。

## 7. 代码结构

arduino-cli 只编译 sketch 根目录下的 `.cpp`（以及 `src/` 目录），`docs/`、`tools/`、`test/` 不参与编译。

```text
SelfTest/
  SelfTest.ino        只负责 setup/loop 的装配
  pins.h              （已有）
  hw_tests.{h,cpp}    8 项测试，返回 TestResult{status, metric, 详情数据}，不做任何绘制
  st_model.{h,cpp}    纯逻辑：页面、焦点、动画进度、方向队列、reduce(event, now_ms)；只依赖 stdint
  input.{h,cpp}       去抖、单击/长按识别 → UiEvent
  ui_theme.h          RGB565 颜色 token 和布局常量（唯一定义处）
  ui_icons.h          由 tools/render_ui_mockups.py --emit-header 生成
  ui_render.{h,cpp}   render_scan / render_overview / render_detail_*(Arduino_GFX*, 数据快照)
  led_mirror.{h,cpp}  FastLED 环形镜像，含 status/chase/RGB 模式和 kLedForSlot 映射
  tools/render_ui_mockups.py   E0 效果图生成，以及 ui_icons.h 生成
  test/st_model_test.cpp       g++ 断言测试：焦点循环、方向队列、Back/Enter 流转
```

依赖方向：`SelfTest.ino` → `hw_tests` / `input` / `led_mirror` / `ui_render` → `st_model` + `ui_theme`。`st_model` 不得引用任何 Arduino 或硬件头文件。

## 8. 为什么不用 LVGL

官方仓库有 LVGL 例程（Arduino 08/09、ESP-IDF 05），amoled 的启动器也在用 LVGL 9.5。但 SelfTest 只有 8 个固定元素、两个按键，没有 PSRAM。LVGL 本身的代码量、绘制缓冲和对象树开销（估计 flash 一两百 KB 起，未实测）换来的控件能力在这里用不上。上面这套自绘方案就是 lcd154 已经在真机上跑过的模式。**如果以后 `esp32-c6-hub` 需要列表、输入框这类复杂控件，再单独评估 LVGL。**

## 9. 分阶段实施与验收

| 阶段 | 内容 | 验收（证据等级） |
|---|---|---|
| **P0 前置** ✅ | `01_PENDING_BENCH_CHECKS.md` 中的 V1–V9（其中 V3 用来确认已写进代码的 O1 修复） | 每项都在 01 号文档里记录日期和串口摘录（E2）。**2026-12-06 完成，独立验收通过（有 7 处文档 / 工具瑕疵，已修正）** |
| **P1 框架** ✅ | `ui_theme`、`ui_icons` 生成、`input`、`st_model`（含 g++ 测试）、`ui_render` 的 Scan 和 Overview 两个页面、`led_mirror` 的 status 模式 | E1：编译通过，主机测试通过。E2：真机上 Scan→Overview 正常流转；实测帧率 ≥ 25 FPS；分配画布后剩余堆 ≥ 120 KB；屏幕弧段方位与 LED 实物方位一致（拍照为证）。**2026-12-06 全部达成，见 §11.1** |
| **P2 详情卡** ✅ | §5.3 的 8 张卡（SD 重试除外）；LCD 测试图案取代 width 检查（O2） | E2：逐卡拍照；每个 PLUS 动作都有可观察的结果。**2026-12-06 达成**：V3 已确认，所以 SD 重试也启用了；逐卡截图在 `ui_device/`，见 §11.2。第一次独立验收未通过（§11.5），修正后**独立复验通过** |
| **P3 音频** ⏭ | 移植 hub 的 ES7210 spike 做麦克风电平条；ES8311 + PA（GPIO15）播放提示音 | **跳过（D6，2026-12-06）**：这台 Mac 上没有 `esp32-c6-hub`（也就没有 `spikes/es7210_bringup`），你决定跳过这一步。Audio 卡继续如实显示 `I2S NOT TESTED` |
| **P4 打磨** ✅ | 通过串口截屏（收到 `s` 命令时把画布按 RGB565 原样输出，由 `tools/` 中的脚本转成 PNG）；空闲 60 秒后调暗背光 | 文档里的效果图逐步换成真机截图（E2）。**2026-12-06 达成**，见 §11.3；与 P2 一起独立复验通过 |

每个阶段完成后单独提交，提交信息里写明证据等级。只编译通过的内容不得写成"已验证"。

## 10. 决策与风险

| # | 问题 | 选项 | 建议 / 结论 |
|---|---|---|---|
| D1 | 界面语言 | 英文短标签（不需要额外字库）/ 中文（u8g2 的 `wqy12` GB2312 字库，估计要占 200 KB 以上 flash，未实测） | **已定（2026-12-05）：英文。** 不引入中文字库 |
| D2 | O1：为了修 SPI 总线归属，要改 SD 测试的代码 | 同意 / 不同意 | **已同意（2026-12-05），已写进代码（E1）**，见 01 号文档 O1；待 V3 真机确认 |
| D3 | 是否把 UI 组件做成 `esp32-c6-hub` 也能用的库 | 现在就做 / 先在 SelfTest 内跑通再抽出来 | **已定（你的决定，2026-12-06）：暂缓抽库。** SelfTest 内已跑通（P1/P2/P4 验收通过），代码已按纯逻辑（`st_model`、`input`）/ 硬件（`hw_tests`、`led_mirror`）/ 渲染（`ui_render`、`ui_theme`）分层，日后抽取成本低。等 hub 仓库可用、确实要复用时再做。注意：hub 的 `UI_LAUNCHER_BLE_PLAN.md` §3.1 有几处硬件事实已经过时（把 0x40 写成"未知设备"、LCD 引脚 MOSI=1/SCLK=2、"SPI 独立总线"），复用前要先同步 |
| R1 | 刷新太慢，达不到 30 FPS | — | 由 V7 决定；退路是降到 15 FPS 或只刷新环形区域 |
| R2 | LED 实物顺序与屏幕弧段对不上 | — | 由 V5 决定；用 `kLedForSlot[8]` 映射表处理，绘制代码不用改 |
| R3 | Wi-Fi 运行后堆内存不够分配画布 | — | 由 V8 决定；先分配画布，再启动 Wi-Fi |
| D4 | LCD / LED 测试的判定 | 保持 PASS / 改为 INFO | **INFO（2026-12-06，实施时决定）**：固件看不到面板和 LED，原来的 PASS 只说明"驱动跑完了"（LCD 是 `width()==128`，即 O2 说的"形同虚设"）。改为 INFO，由人在 LCD / LED 详情卡上确认。背光仍可判 PASS/FAIL（`ledcAttach` 是真实检查）。Overview 焦点落在第一个 WARN/FAIL 上，INFO 视为中性（电池恒为 INFO） |
| D5 | 字体 | u8g2 西文字体 / GFX 内置 5×7 | **内置 5×7（放大 1–3 倍）**：GFX 1.6.7 自带的 u8g2 字体只有中日韩字库，`helvB08` 这类要另装 U8g2 库（未获批准的新依赖）。需要时再评估 |
| D6 | P3 音频 | 做 / 跳过 | **跳过（你的决定，2026-12-06）**，原因见 §9 |
| D7 | 后续开发的参考 | — | **[Waveshare-wulu/desk-buddy](https://github.com/Waveshare-wulu/desk-buddy)**（你的要求，2026-12-06）。它是 ESP32-S3-Touch-AMOLED-2.16 + ESP-IDF + LVGL 的固件，硬件不同，只借方法：纯 C++ 核心层可主机测试；按键状态机（按下时刻取首次看到变化的那次轮询；P1 验收指出它记的是轮询时刻而非真实边沿，主循环阻塞时短按可能被拉长，desk-buddy 用独立的 20 ms 轮询任务避免这一点，我们这里只有 SD 重试会阻塞约 1 s，已在 `input.h` 和主机测试里写明）；实机冒烟测试走正常命令路径、以 `END passed=N expected=N` 结尾；刷新耗时日志；生成的资源进仓库；测试文档附实机检查清单；熄屏后第一次按键只唤醒 |
| D8 | 按键测试模式的超时 | 5 s 无操作退出 / 首按前放宽 | **首按前 10 s，之后仍是 5 s 无操作退出（2026-12-06）**：5 s 时 4 次实测有 3 次还没按就退出了（§11.2） |

## 11. 实施记录

### 11.1 P1（2026-12-06，E2）

代码：`st_model.{h,cpp}`、`input.{h,cpp}`、`ui_theme.h`、`ui_icons.h`（`render_ui_mockups.py --emit-header` 生成）、`hw_tests.{h,cpp}`、`ui_render.{h,cpp}`、`led_mirror.{h,cpp}`，`SelfTest.ino` 只做装配。测试方法见 `03_TESTING.md`。

| 验收项 | 结果 | 证据 |
|---|---|---|
| E1 编译 | 通过，程序 1 207 426 B（36 %），无本项目代码的警告 | `bench_baseline.sh` 输出 |
| E1 主机测试 | 101 项检查全部通过（焦点循环、方向队列、Enter/Back、600 ms 停留、缓动、去抖 / 单击 / 长按 / 延迟轮询） | `test/run_host_tests.sh` |
| E2 Scan→Overview | 开机逐项跑 8 项测试，环逐段填色，结束后进入 Overview | `ui_device/p1_overview.png`。P1 验收指出 `p1_boot_20261206_091810.log` 录到 `help` 就停了，没有进入 Overview 的那一行；P2 起日志会打印 `[UI] overview after 600 ms hold`（`logs/p2_boot_20261206_093359.log`） |
| E2 帧率 ≥ 25 FPS | 动画帧（渲染 + 40 MHz flush）平均 11.47 ms、最大 11.87 ms；按 33 ms 节拍，88 次 220 ms 动画共 537 帧，约 6.1 帧 / 次 ≈ 28 FPS | `logs/p1_smoke_20261206_091852.log` 的 `[UIBENCH]` |
| E2 堆 ≥ 120 KB | 画布 + 环查找表分配后 free 323 704，测试结束后 300 192，冒烟 120 步后 300 184（无泄漏迹象） | 同上 `[MEM]` 行 |
| E2 环与 LED 方位一致 | 你肉眼确认：LED 方位与屏幕环一致，按 BOOT 时焦点圈和高亮 LED 同步顺时针移动，动画顺滑。**§9 原定拍照为证，实际是现场肉眼确认，没有照片**。另外当时灯环颜色顺序还是 GRB（红绿互换，P2 才发现），那次的灰白 / 绿只能说明方位一致，不能说明颜色正确 | 2026-12-06 现场确认 |
| 冒烟测试 | `[SMOKE] END passed=120 expected=120 in 19891 ms`（4 轮 × 30 步，含方向队列突发 3 连按）。第一次跑时有人按了实体 PLUS，脚本如实报出 18 步偏差；之后改为冒烟期间忽略实体按键 | `logs/p1_smoke_*.log` |

实施中的偏差（相对 §1–§8 的设计）：环用开机时预算的约 2 200 个像素的角度查找表绘制，不用 `fillArc`（后者每像素浮点运算，C6 没有 FPU）；串口截屏（原 P4）提前做了，作为验收工具；串口命令 `n/p/e/b` 注入与按键相同的事件（§5.2 的"标准输入等价原则"）。

### 11.2 P2（2026-12-06，E2）

8 张详情卡全部实现，每张卡的 PLUS 动作都有可见结果。截图由 `../tools/capture_ui_screens.sh` 只通过串口命令驱动采集（`0`–`7` 直接开卡、`o` 回 Overview、`e` 触发动作），见 `ui_device/`。

| 卡片 | PLUS 动作 | 截图（设备画布） | 实物确认（你，2026-12-06） |
|---|---|---|---|
| LCD | 3 种图案循环 | `card_0_lcd`、`card_0_lcd_grey`、`card_0_lcd_white` | 四边完整、三种图案正常 |
| Light | 100 → 50 → 25 → 0 % | `card_1_light`、`card_1_light_50` | 四档亮度分明 |
| Audio | 无（P3 跳过，I2S 标 NOT TESTED） | `card_2_audio` | — |
| Keys | 测试模式：按键只显示、计数；首按前 10 s、之后 5 s 无操作退出（D8） | `card_3_keys`、`card_3_keys_test`；`card_3_keys_after_test`（x1 / x1，last 139 ms）是实体按键后单独截的，不是脚本生成的 | 4 次进入测试模式中，前 3 次都在 5 s 内没有任何按键就退出了（`p2_handson_20261206_093829.log` 两次、`p2_handson2_20261206_094723.log` 一次，均无 `Btn` 行），没有算数；第 4 次日志有 `[key] BOOT click (keys test mode)` / `PLUS click (keys test mode)`，不翻页，计数 x1 / x1。因此加了 D8 |
| SD | 重试（原挂载逻辑不变）；卡上显示 "retried xN"，否则重试成功和开机结果看起来一样 | `card_4_sd`、`card_4_sd_retried` | —（日志 `[UI] SD retry` → `[PASS] SD 29819 MB @ 400000Hz (attempt 1/5)`，`logs/p2fix_sd_retry_20261206_100918.log`） |
| Wi-Fi | 异步重扫 | `card_5_wifi`、`card_5_wifi_scanning`、`card_5_wifi_rescanned` | —（日志 `[UI] Wi-Fi rescan` → `[PASS] WiFi 5 networks, best -54 dBm`，约 2.8 s（取自录制工具的结束摘要，日志本身没有时间戳；复验实测 2.7 s），`logs/p2fix_wifi_rescan_20261206_100918.log`） |
| Batt | 无；1 Hz 采样画最近 60 个原始值 | `card_6_batt` | — |
| LED | status → chase → R → G → B | `card_7_led`、`card_7_led_chase` | **第一次不一致**：发现灯环是 RGB 顺序（见下）；修正后五种模式和屏幕镜像一致 |

- **发现并修正：灯环颜色顺序是 RGB。** 按 GRB 发送时你看到"紫 / 绿 / 品红 / 紫"，正好是红绿互换。官方 Arduino 例程用 `COLOR_ORDER RGB`，官方 BSP 用 `(g, r, b)` 对调，结论一致。现在由 `pins.h` 的 `RGB_LED_ORDER` 统一设置，SelfTest 和 BenchChecks 都改了。旧版 SelfTest 的"红→绿→蓝"整环闪烁实际显示的是绿→红→蓝。
- **冒烟回归**：`[SMOKE] END passed=120 expected=120 in 19902 ms`，动画帧平均 11.40 ms / 最大 11.76 ms，`[MEM] now free=299960`（`logs/p2_smoke_20261206_095352.log`）。
- SD 卡的 "29819 MB" 原来贴着右边缘，已移到 "OK" 下方。
- 偏离：LCD 卡第 3 种图案（全白）**不画**公共外框和分页点，整屏纯白才能检查坏点和漏光。

### 11.3 P4（2026-12-06，E2）

| 项目 | 结果 | 证据 |
|---|---|---|
| 串口截屏 | `s` → `[SHOT] 128 128 RGB565LE 32768` + 原始数据，`tools/serial_screenshot.py` 转 PNG（纯 Python，不需要 Pillow）；Wi-Fi 扫描期间也能截，所以 Scan 页也有真机截图 | `ui_device/*.png` |
| 效果图换成真机截图 | 本文开头已换成 `ui_device/ui_device_sheet.png`（`tools/make_device_sheet.py`），E0 效果图保留作对照 | 本文开头 |
| 空闲 60 s 调暗 | `[UI] idle after 60000 ms: backlight 100% -> 25%`；下一次按键只唤醒：`[UI] wake: backlight 100%` 后紧跟 `[key] PLUS click (wake only)`，再下一次才执行（`LED mode chase`）。你确认屏幕变暗、第一次按只唤醒 | `logs/p2_handson2_20261206_094723.log` |
| 不调暗的情况 | Scan、冒烟测试、Wi-Fi 重扫、按键测试模式期间都算活动 | 代码（`idle_tick`）；未单独实测 |

### 11.4 P1 独立验收提出的问题（2026-12-06，已修正）

| 问题 | 处理 |
|---|---|
| 重跑时用了阻塞前取的 `now`，无符号相减回绕，600 ms 停留被跳过 | `st_model` 改用有符号时间差，`loop()` 在可能阻塞的调用后重新取 `millis()`；主机测试覆盖；实机 `r` 重跑后日志为 `overview after 600 ms hold`（`logs/p2_rerun_20261206_093441.log`） |
| PLUS 长按在按住时就触发重跑，按键测试会把还按着的 PLUS 判成 WARN | 重跑推迟到两个键都松开 |
| "按真实边沿计时"的说法不成立 | 注释和 D7 改正，局限写进主机测试 |
| `-Wclass-memaccess`、`pins.h` 的覆盖依赖 include 顺序、颜色检查漏扫 | 已修；`--warnings all` 下项目源码零警告；检查脚本扫 6 个文件，并识别 `CRGB(r,g,b)` |
| 主机测试缺口（FAIL 先于 WARN、混合队列顺序、动画中 Back 入队、时间倒退） | 已补，共 117 项 |

### 11.5 P2/P4 第一次独立验收：未通过（2026-12-06），已修正

第一次验收（HEAD `ca910ce`）判为**未通过**，指出两个真实缺陷和几处证据问题，处理如下：

| # | 问题 | 处理与证据 |
|---|---|---|
| 1 | Wi-Fi 重扫还没结束就重跑测试：重跑删掉了扫描结果，之后的轮询报 `[FAIL] WiFi scan error -2`（验收方用 `5e1eeer` 复现） | 重跑前放弃未完成的重扫（重跑自带一次扫描）。同一序列复测：重跑结果 `[PASS] WiFi 5 networks`，之后 25 s 内没有迟到的 FAIL（`logs/p2fix_rerun_during_rescan_20261206_100756.log`） |
| 2 | 在 Light 卡调到 0 % 后用串口 `r` 重跑，亮度不恢复，Overview 一直黑屏 | 重跑前先唤醒并复位卡片状态。同一序列复测：`[PASS] BL ... 100%`（同上日志） |
| 3 | SD 重试和 Wi-Fi 重扫在 `logs/` 里没有日志；SD 重试成功后卡面和重试前一样 | 补了日志（§11.2）；SD 卡显示 "retried xN"，截图已重拍 |
| 4 | 按键测试模式的次数写错（实际 4 次里 3 次超时） | §11.2 和 03 号文档已更正；加 D8（首按前 10 s），实测 `keys test mode off after 10000 ms idle (0 + 0 presses)`（`logs/p2fix_keys_window_20261206_100918.log`） |
| 5 | Batt 卡用 `g_bat_next_ms = 0` 作哨兵，开机约 24.9 天后不再采样 | 改用布尔标志 |
| 6 | 小问题：LCD 全白图案的偏离没写进文档；01 号文档说 V6 "用过" LED；`card_3_keys_after_test` 不是脚本生成 | 都已写明 / 更正 |

修正后回归：`[SMOKE] END passed=120 expected=120 in 19898 ms`，动画帧平均 11.41 ms，`[MEM] now free=299936`（`logs/p2fix_smoke_20261206_101022.log`）；20 张截图已用修正后的固件重拍。复验结果见下一次提交。

### 11.6 P2/P4 独立复验：通过（2026-12-06）

复验对象 `4a8d0cf`。上次的 6 个问题全部确认修复：`5e1eeer` 和不按键的变体 `5eor` 都没有再出现 Wi-Fi FAIL；`1edr`（50 % → 调暗 → 重跑）先 `wake: backlight 50%` 再 `[PASS] BL ... 100%`；`3e` 后 10.0 s 出现 `keys test mode off after 10000 ms idle (0 + 0 presses)`（首按之后 5 s 那一段需要真人按键，复验方只核对了代码）。主机测试 117/117，真机冒烟 `passed=120 expected=120 in 19903 ms`，动画帧平均 11.41 ms，`free=299936`。

复验期间发现录制工具的一个问题：一次 2 s 的 `serial_capture` 在关闭串口时卡了约 640 s（macOS 关闭 tty 会等未发完的输出）。已修：关闭前丢弃输出缓冲，并对整个运行加硬超时（`serial_capture.py`、`serial_screenshot.py`）。

### 11.7 E3 稳定性（缩短版，2026-12-06）

原定连续运行 60 分钟、重跑 ≥ 30 次（`03_TESTING.md` §5，`tools/stability_run.py`）。跑到约 20 分钟时，你认为太长，问压缩到 6 分钟有没有风险。结论：只跑 6 分钟（约 10 轮）不足以看出缓慢的内存泄漏，也达不到 30 次重跑；但当时已跑满 30 轮，所以就在那里停下，按实际跑到的轮数记录，**不算作满 60 分钟**。

| 项目 | 结果 |
|---|---|
| 时长 / 轮数 | 约 19.7 分钟，32 次完整重跑，31 次 120 步冒烟（每轮另有 SD 重试、Wi-Fi 重扫、LED chase、背光 50 %） |
| 冒烟 | 31/31 均为 `passed=120 expected=120` |
| 复位 / 崩溃 | 0（`ESP-ROM`、`rst:0x`、`Guru Meditation`、`abort()`、`panic`、`Backtrace` 都没出现） |
| 测试结果 | 32 次重跑没有一行 `[FAIL]` 或 `[WARN]`（SD 每次都挂载成功，按约定只记录） |
| 堆 | `[MEM] now` 的 free 在 299 928–299 960 B（32 B 范围内波动，无趋势），max_alloc 恒为 249 844，min_free（开机以来的最低水位）从第一次读数起就是 234 664，31 次读数都一样，可能在本次运行之前就已形成；free 的线性斜率为 +0.38 B/轮 |

日志：`logs/e3_stability_20261206_104117.log`（脚本被手动终止，所以日志里没有它自己写的 `END` 行）。判定：`python SelfTest/tools/stability_run.py --analyze logs/e3_stability_20261206_104117.log --minutes 60` → **`PASS-SHORT`**（6 项稳定性检查全过，只有时长不足）。

E3 的独立核对（2026-12-06）确认上表数字都能从日志重算，但指出判定脚本过松：不看堆趋势、重跑没回到 Overview 不算失败、不查 `[FAIL]` 行、漏了不复位的看门狗告警。已修：判定改为对整份日志计算（运行结束时和 `--analyze` 用同一套标准），并用 6 份人为改坏的日志做了负面对照（看门狗、FAIL 行、冒烟 119/120、重跑未回 Overview、每轮泄漏 64 B、中途丢失 END），全部判为 FAIL；完整收尾的对照日志判为 PASS。没有覆盖：数小时以上的运行、`millis()` 回绕（约 49.7 天）、温度影响。


2026-12-06 再次独立复核发现 `6fdd724` 仍会放过 119/119、`[SMOKE] FAIL`、END/BEGIN 顺序颠倒，以及保留 MEM 或正常收尾记录的伪截断。现已按命令段验证顺序，收紧豁免为最后一次已开始且无完成证据的冒烟；未完成的重跑一律失败，并去掉时长 98% 容差。E1 回归：`stability_run_test.py` 包含原日志、15 种破坏和时长边界；`host tests: 117 checks, 0 failed`，`theme check: 6 files clean`。原日志摘录仍为 `minutes=19.7 reruns=32 smoke_end=31 cut=True ... slope=+0.38B/cycle`，60 分钟目标为 PASS-SHORT，15 分钟目标为 PASS。本次只做主机复核，未打开串口、未重跑真机 E3。独立复验记录见下。


独立复验通过（2026-12-06，E1 主机日志回放）：上述缺陷的破坏样本全部 FAIL，另测超时诊断和畸形 END 均 FAIL；完整冒烟并正常收尾的正面对照为 `PASS, cut=False`。原日志 60/15 分钟目标分别为 `PASS-SHORT` / `PASS`，§11.7 数字一致。输出存于 `logs/e3_verdict_review_20261206.txt`；回归 3 个测试方法（含 15 种破坏）全部通过。本次未新增 E2/E3 运行。
