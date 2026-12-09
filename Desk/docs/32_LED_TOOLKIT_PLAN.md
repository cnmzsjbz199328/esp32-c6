# 32 · 灯语工具箱执行计划（交给独立 agent）

写于 2026-12-08，基于 HEAD `9178dcd`（分支 `feat/miniapp-platform`，未 push）加上工作区里未提交的首页圆盘改动（见 §1.2）。执行者不需要读之前的对话；需要的事实都在本文、`33_LED_LANGUAGE.md` 和下列文件里。

**目标**：把 8 颗 WS2812 灯环从"一颗蓝灯 + 到点闪烁"变成设计工具箱里的正式输出通道。设计已定稿在 `33_LED_LANGUAGE.md`（词表、颜色、分层、系统用法、App API 2）。本计划只负责实现、测试和留证据；**不要在执行中修改设计**。确实需要改时，停下来在 §7 写明理由，留给用户决定。

## 0. 先读（约 15 分钟）

| 文件 | 用途 |
|---|---|
| `CLAUDE.md`（仓库根） | 板子事实、烧录方式。**不要调试 SD，不要改 `SelfTest/`** |
| `Desk/docs/33_LED_LANGUAGE.md` | 本计划要实现的设计，逐条对照 |
| `Desk/docs/00_PLAN.md` §3.4、§6、§7、§10 | 按键语义、阶段与验收矩阵格式、变更记录 |
| `Desk/docs/05_TESTING.md` | 证据等级 E0–E3、测试命令 |
| `Desk/docs/16_TIMEBOX_AND_RISKS.md` | 时间盒规则和风险表格式（R-C-ALARM 与本计划有关） |
| `Desk/docs/18_PHASE_B_REVIEW.md` | 独立审查文档的格式样例 |
| `Desk/docs/02_APP_API.md` §5 | 现有 `led` 接口（API 1） |

代码入口：`DeskOS/src/hal/leds.{h,cpp}`（分层灯环）、`src/ui/ui.cpp`（`updateSystemLeds`、`handleEdges`、`drawOverlays`）、`src/ui/screens.cpp`（首页 `Launcher`）、`src/ui/timer_screen.cpp`、`src/sys/timer.cpp:103`（提醒闪烁）、`src/app/host.cpp:119,176-211`（应用的灯层）、`src/rt/runtime.cpp:645-661,1121-1129`（Lua `led` 表、`sys.api`）、`src/rt/rt_platform.h:53`、`Desk/test/host/host_platform.h:60-92`、`DeskOS.ino`（`console()`/`lineCommand()` 串口命令、`ledsShow()` 在 loop 里调用）。

## 1. 规则

### 1.1 通用

1. **每个工作包限时 1 小时**（用户规则）。到时间仍未解决的问题，在 `16_TIMEBOX_AND_RISKS.md` 新增 `R-LED-*` 行，写清证据、风险和后续动作，然后继续下一个包。不要无限排查，也不要把失败写成通过。
2. 每个包按这个顺序：实现 → 主机测试 → 构建、烧录、真机检查并存证据（`Desk/logs/`、`Desk/docs/device/`） → **另一个 agent 独立审查** → 修正 → 在 §6 交接表登记。实现者不给自己下最终通过结论。
3. **不做任何 git 写操作**：不 add、commit、stash、checkout、reset、restore，也不建分支。版本控制在全部完成后由用户安排的人统一做。唯一例外是 §6 要求的 `git hash-object -w`：它只往对象库写入文件内容，不动索引和分支。`AGENTS.md` 是用户的未跟踪文件，不要修改。
4. **按顺序执行 L1 → L2a → L2b → L3a → L3b，不要并行修改同一个工作区。** 后面的包依赖前面的接口，§6 也需要每个包结束时的文件状态。
5. 设备：`/dev/cu.usbmodem21201`，Wi-Fi 地址 `192.168.0.104`。脚本一律用 `DESK_HOST=192.168.0.104`。Python 用 `~/.venvs/esp32-c6/bin/python`，API 令牌在 `build/desk_token`。同一时间只能有一个程序占用串口。开工前先确认 `ls /dev/cu.usbmodem*` 和 `ping -c1 192.168.0.104` 都正常；都不通就请用户重插，不要排查硬件。
6. 构建：`bash Desk/tools/build.sh`。一次构建通常 15 s，但 2026-12-08 出现过一次约 15 分钟（主机慢），**命令超时至少设 20 分钟，不要中途杀掉**。烧录：`PORT=/dev/cu.usbmodem21201 bash Desk/tools/flash.sh <日志名>`，只写 app，保留设置和应用。记录 `build/DeskOS/DeskOS.ino.bin` 的 sha256。
7. 串口工具：`SelfTest/tools/serial_capture.py <port> <log> --no-reset --seconds N`（只监听，不复位）、`SelfTest/tools/serial_screenshot.py <port> <out.png> [--keys ...]`。串口按键注入：`a`/`b` 是单击，`A`/`B` 是长按（约 1.15 s 后自动松开），`d`/`u` 是 A 按下/松开，`D`/`U` 是 B 按下/松开。**zsh 不会把 `$VAR` 拆成多个参数**，多参数命令请写成 shell 函数。
8. 需要用户亲眼判断的检查（颜色是否好看、灯效是否顺畅），不要阻塞：写进 `24_USER_ACCEPTANCE_CHECKLIST.md`，步骤要能自己控制节奏（画面或灯效保持不动，用户按键才前进），然后继续工作。

### 本阶段执行调整（2026-12-08，用户最新指示）

首要任务为完成功能；后续 L2b/L3a/L3b 不逐包重复独立审查，审查统一延期到下一阶段。功能按顺序实现，测试集中对最终候选跑一轮；明确失败只修正并复测受影响项，不重复已满足的检查。交接表如实写“功能交接，独立审查延期”，不冒充审查通过。原遗留与失败证据继续保留。

### 1.2 基线：首页圆盘改动（不要回退）

工作区已有一处未提交的改动：首页改成圆盘布局，灯标记随选择实时移动。它的文件和对象如下（已用 `git hash-object -w` 存入对象库）：

| 文件 | blob |
|---|---|
| `Desk/DeskOS/src/ui/screens.cpp` | `282d5f54c4aa64095ae9d3c93fa5e5579db9c350` |
| `Desk/DeskOS/src/ui/ui.cpp` | `df2dbde2b38acc0787582167292f100618b6cf9d` |
| `Desk/docs/device/home_ring.png` | `fed331d2b58288c88e7221c2d4170979e0bccf59` |
| `Desk/docs/device/home_ring_timer.png` | `df57d9e81a8967256f5d3cc0207996ef82ffee1b` |

保留 `Launcher::ledSlot()` 的 `kLedForItem = {0,1,3,4,5,7}` 映射，以及 `ui.cpp` 中 `deliver()` 里的 `updateSystemLeds()`；后续包可以在此基础上扩展。

### 1.3 可观测性（先于一切真机检查）

灯的状态目前无法从主机读到，2026-12-08 的一次检查只能靠用户目测。因此 L1 必须先做出 `:led` 读数（§2 L1-4），之后所有真机检查都用它留证据。

## 2. L1 · 引擎、取值与读数（1 小时）

1. **纯逻辑** `Desk/DeskOS/src/core/led_fx.{h,cpp}`，只依赖 `<stdint.h>`、`<string.h>`，不用浮点：
   - `struct Rgb { uint8_t r, g, b; }`；§2 的颜色和亮度取值写成 `constexpr`。
   - `enum class Fx : uint8_t { Off, Raw, Marker, Progress, Busy, Flash, Alert, Breathe }`。
   - `struct FxSpec { Fx fx; Rgb color; uint8_t level; uint8_t slot; uint16_t frac_q15; uint16_t period_ms; uint8_t count; uint32_t start_ms; }`，其中 `frac_q15` 的 32768 表示 1.0。
   - `bool fxRender(const FxSpec &s, uint32_t now_ms, Rgb out[8])`：按 33 §3 的图形输出 8 个 UI 槽位（0 = 12 点，顺时针），颜色已乘上 level。一次性的 Flash 播完后返回 false，此时 out 全灭。
   - `const char *fxName(Fx)`，供日志使用。
2. **驱动层** `hal/leds`：
   - 新增 `LED_FEEDBACK` 层，层序为 APP 0 < SYSTEM 1 < FEEDBACK 2 < ALERT 3。把 `s_active` 等数组扩到 4 层，并检查 `ui.cpp`、`host.cpp`、`timer.cpp` 里所有的层引用。
   - 每层有两部分：底图（Raw 缓冲，或一个持续的 `FxSpec`）和可选的一次性 Flash。新增接口：
     - `ledFx(layer, spec)`：设置持续灯语；
     - `ledFlash(layer, spec)`：叠加一次性灯语；
     - `ledsDim(num, den)`：对 APP、SYSTEM、FEEDBACK 三层按比例缩放，ALERT 不受影响。
     
     对某层调用 `ledSet/ledFill/ledClear` 时，结束该层的持续灯语、回到 Raw；`ledFlash` 不结束底图。
   - `ledsShow(now_ms)`：渲染最高的活动层，最多每 20 ms 一次，**只在输出变化时**调用 `FastLED.show()`。记录 `show()` 的耗时（最近一次、最大值、次数）。同步修改 `DeskOS.ino` 里的调用。
3. **接入现有代码**：
   - `updateSystemLeds()` 的标记改用 `kLedSelect` 和 `kLvlFocus`，替换写死的 `(0,25,60)`。
   - `sys/timer.cpp` 的提醒改为在 `alarm_shown` 变化时设置一次 `Alert` 灯语，删掉每轮循环 `ledFill` 的做法（同时解决 R-C-ALARM L3，在 16 中注明）。
   - `ui.cpp` 的 `setDimmed()` 调用 `hal::ledsDim(dim_level, brightness)`，唤醒时恢复为 1/1。
4. **串口调试**（加入 `help()` 文本）：
   - `:led`：打印一行 `[LED] top=<app|system|feedback|alert|none> fx=<name> out=RRGGBB×8`，按 UI 槽位顺序，输出的是乘过亮度上限之后的值。另起一行 `[LED] show_us last=N max=N count=N`。
   - `:ledfx <marker N | progress P | busy | flash ok|bad | alert | breathe | off>`：在 FEEDBACK 层显示并保持该灯语，直到 `:ledfx off` 或任意一次实体按键。P 取 0–100。打印 `[LED] debug fx=...`。
5. **主机测试** `Desk/test/host/led_fx_test.cpp`，首行写 `// SOURCES: DeskOS/src/core/led_fx.cpp`，`run_host_tests.sh` 会自动发现。至少覆盖：
   - Progress 在 frac 为 0、1/16、1/2、1 时的输出（含最前一颗的小数亮度）；
   - Busy 头部在 0、250、999、1000 ms 的位置和尾巴亮度；
   - Flash 的 n=1、3 时的开关时序，以及结束后返回 false；
   - Alert 的占空比；
   - Breathe 不越界，且周期被截到 600–10000；
   - level=0 时全灭，Marker 的槽位越界会被拒绝；
   - `now` 回绕不会崩溃。
6. **真机检查（E2）**：
   - 启动日志里 `[MEM] ready free` 与基线 192204 的差值不超过 2 KB；
   - 用 `:ledfx` 逐个显示 7 种灯语，并用 `:led` 读回，与预期一致；
   - 记录 `show_us`（预期不超过 1000 µs，超过就记入 R-LED-PERF，不要硬优化）；
   - 用 30 s 倒计时验证提醒：`:led` 显示 top=alert，且亮灭交替；
   - 屏幕变暗后读 `:led`，输出按比例降低，ALERT 不变；
   - `~/.venvs/esp32-c6/bin/python Desk/test/h3_smoke_test.py` 结果 PASS；
   - 首页截图与 `docs/device/home_ring.png` 一致（界面没有被误改）。

## 3. L2a · 系统反馈：长按、计时、屏幕接口（1 小时）

1. `Screen` 新增 `virtual bool ledFx(desk::FxSpec *out, uint32_t now) const { return false; }`。`updateSystemLeds()` 先问 `ledFx`，返回 false 时再用 `ledSlot()` 的标记。`ui::loop()` 对系统界面每轮都调用 `updateSystemLeds()`（成本很低，输出由 `ledsShow` 限频）。
2. 按 33 §5 实现长按 B 的灯环反馈：
   - 系统界面在栈深大于 1 时，按住 200 ms 后开始，600 ms 填满；
   - 应用内按住 200 ms 后开始，1000 ms 填满；
   - 触发时 FEEDBACK 层 Flash 一次，提前松手立刻熄灭；
   - 首页按住 B、以及按住 A 都没有灯反馈。

   进度时间用 `desk::Gesture::heldFor()` 计算。
3. 应用内的退出提示：灯开着（`led_max > 0`）时，`drawOverlays()` 只画 2 px 顶部进度条，不写 "HOLD B TO EXIT"；`led_max == 0` 时保持现有完整提示。
4. 计时页 `TimerScreen::ledFx()`：按 33 §5 实现运行、暂停时的进度，空闲时返回 false（继续用标记 1）。在 `core/timer.h` 加一个公开的 `uint64_t total() const`（当前阶段的总时长），并在 `timer_test.cpp` 加对应用例。
5. 新建设备脚本 `Desk/test/l_led_test.py`：只用串口按键和 `:led` 读数，外加 HTTP `/api/status` 确认当前界面。参照 `Desk/test/f_store_test.py` 的串口打开方式（不复位），每一步都打印 `[PASS]`/`[FAIL]`。L2a 部分至少覆盖：
   - 首页标记依次为 0,1,3,4,5,7，并在 6 项之间循环；
   - 应用列表的标记跟随选择；
   - 时钟页按 `D`、等 400 ms、读 `:led`：top=feedback、fx=progress、只有部分灯亮；`U` 之后回到 top=system；
   - 时钟页 `B` 长按后回到首页；
   - 用 `:launch desk.dino` 启动游戏，`D` 600 ms 后为 top=feedback；`U` 后回到 top=app；最后 `:stop`；
   - 计时页启动倒计时：fx=progress，且亮灯数随时间减少；之后取消，恢复成空闲状态。

   测试结束前把设备恢复原状：回到首页，计时空闲。
6. 证据：上述脚本的日志；按住 B 时应用内的截图（只有 2 px 条）；`api_test.py` 全套通过。

## 4. L2b · 安装与目录状态（1 小时）

1. 安装发生在 web 任务或 netjob 任务里，灯在 loop 任务里画。在 `sys/appsvc` 提供一个**线程安全**的读取接口，例如 `InstallActivity { bool busy; uint32_t got, total; uint32_t seq; bool last_ok; }`，每完成一次安装 seq 加一。目录下载进度沿用 `CatalogView::job_got/job_total`。
2. SYSTEM 层的来源优先级按 33 §5：有总字节数的下载显示 Progress，其次是安装或拉取目录时的 Busy，最后才是当前屏幕自己的灯语或标记。只有系统界面在前台时才显示。
3. seq 变化时，如果系统界面在前台，就在 FEEDBACK 层 Flash 两次：成功 `kLedOk`，失败 `kLedBad`。应用在前台时只打日志 `[LED] install result ok=N (app foreground, not shown)`。
4. `l_led_test.py` 增加 L2b 部分：
   - 停在首页时，用 `/api/apps/install` 安装一个测试包（如 `Desk/test/fixtures/apps/echo`，打包方式参见 `api_test.py` 的 `build()`），同时每 100 ms 读一次 `:led`：应先出现 busy 或 progress，再出现 flash；
   - 安装一个负面样本包（如 `api_test.py` `t_bad_packages()` 里校验和损坏的包），应出现失败颜色的闪烁；
   - 卸载测试包，把设备恢复原状。
5. `f_store_test.py`、`api_test.py` 全套通过。

## 5. L3 · App API 2 与默认游戏

### L3a · 接口（1 小时）

1. `rt::kApiVersion = 2`。`led` 表按 33 §6 新增函数，参数校验风格与 `l_set` 一致（越界或类型错误用 `luaL_argerror`，数值截断）。只有声明了 `led` 能力的应用才有 `led` 表，规则不变。
2. `rt_platform.h` 增加 `ledFx(const desk::FxSpec&)` 和 `ledFlash(const desk::FxSpec&)`。`start_ms` 由平台实现填入：设备用 `millis()`，主机测试用假时钟。`app/host.cpp` 映射到 APP 层；`host_platform.h` 的测试替身记录调用。
3. `rt_test.cpp` 新增用例：
   - 新函数存在，参数截断和报错正确；
   - `set` 会结束持续灯语，`flash` 不会；
   - 没有 `led` 能力的应用没有 `led` 表；
   - `sys.api == 2`；
   - API 1 的应用照常运行；
   - `"api": 3` 的应用被拒绝，并给出清楚的提示。
4. **现有测试把 API 2 当作"不支持的未来版本"，升级后必须改成 API 3**，否则它们会失败，或者变成错误地通过：
   - `Desk/test/fixtures/apps/bad_api/app.json`：`"api": 2` → 3，名字保持 "Future API"；
   - `test/host/rt_test.cpp:141-142`：`t.api2`/`s.api = 2` → 3；
   - `test/tools_test.py:58`：`{"api": 2}` → 3；
   - `test/api_test.py:198-199`：检查名改为 "API 3 package rejected"，仍要求 `incompatible_api`。

   改完后用 `grep -rn '"api": *2\|api = 2\|API 2' Desk/test Desk/tools` 确认没有遗漏。`mapk.py`、`catalog.py`、`pkg.cpp` 只校验 1–1000 的范围，不需要改。
5. 文档：更新 `02_APP_API.md` §5 和版本说明，指向 33 §6。
6. 真机：新建测试应用 `Desk/test/fixtures/apps/ledfx/`（`app.json` 写 `"api": 2, "caps": ["led"]`），每按一次 A 换一种灯语。通过 API 安装后，用 `:led` 逐一核对。最后卸载它。

### L3b · 默认游戏接入（1 小时）

1. `Desk/apps/dino`、`Desk/apps/plane` 的版本升到 `1.1.0`，`"api": 2`，`"caps": ["led"]`。**只在状态变化时调用 `led`，不要每帧调用。**
   - dino：ready 时 `breathe` 金色慢呼吸；play 开始时 `stop` 并 `clear`；捡到蛋时 `flash` 绿色 ×1；分数每过 100 时 `flash` 金色 ×1；game over 时 `flash` 红色 ×2；暂停时 `breathe` 蓝色。
   - plane：ready、暂停同 dino；捡到金币时 `flash` 金色 ×1；坠毁时 `flash` 红色 ×3。**环境状态**：飞机离上壁或下壁小于 12 px 时，用 Raw 点亮离那一侧最近的 3 颗灯（上壁用槽位 7,0,1，下壁用 3,4,5），亮度随距离变近而升高，分 4 档。只在档位变化时更新；离开危险区时清除。
2. 灯效**不得改变游戏逻辑**：`games_test.cpp` 现有的断言必须原样通过。在此基础上，新增断言检查灯的调用确实发生、且调用次数有上限（例如每 100 帧不超过 20 次）。
3. 已装在设备上的 1.0.0 不会被新固件自动升级，内置包只在首次启动时安装（`appsvc.cpp installBuiltinsOnFirstBoot`）。真机验证时用 `Desk/tools/mapk.py` 打包，再通过 `/api/apps/install` 升级到 1.1.0。这个产品缺口按 §7 U1 记录，不要自行修改升级策略。
4. 性能：先在 L3a 固件上运行 1.0.0 游戏各 60 s，记下 `[PERF]` 的 fps 作为基线；再在 L3b 上运行 1.1.0 游戏，各 60 s。fps 下降不超过 1 才算达标；不达标就记入 R-LED-PERF。`e_games_test.py` 全套通过。
5. **不要重新发布在线目录**（公网部署需要用户同意）。

## 6. 独立审查与交接

**审查**：每个包由一个没有参与实现的 agent 只读审查，结果写进：

| 包 | 审查文件 |
|---|---|
| L1 | `Desk/docs/34_LED_L1_REVIEW.md` |
| L2a | `35_LED_L2A_REVIEW.md` |
| L2b | `36_LED_L2B_REVIEW.md` |
| L3a | `37_LED_L3A_REVIEW.md` |
| L3b | `38_LED_L3B_REVIEW.md` |

格式同 `18_PHASE_B_REVIEW.md`。结论二选一："可以按时间盒带遗留交接"，或"交接前必须修复"（附文件:行号与失败场景）。

- 审查者把工作区复制到短路径再跑主机测试，例如：
  ```sh
  rsync -a --exclude .git --exclude build ./ /tmp/c6r-l1/
  OUT=/tmp/c6r-l1/hb bash /tmp/c6r-l1/Desk/test/run_host_tests.sh
  ```
  路径必须短：`games_test` 的 app_dir 只有 96 字节，长路径会误报失败。
- 审查者不碰串口和设备，不做 git 操作。审查内容边写边保存。
- 审查对照 `33_LED_LANGUAGE.md` 逐条核对，同时检查：层引用是否全部更新、跨任务数据的线程安全、`ledsShow` 是否只在输出变化时推送、Lua 接口能否绕过预算或亮度上限。

**文档更新**（每个包都要做）：

- `00_PLAN.md`：在 §7 加 `LED-L1`…`LED-L3b` 行（状态、证据等级），在 §10 加一条变更记录；
- `06_EVIDENCE.md`：补证据原文；
- `16_TIMEBOX_AND_RISKS.md`：记录遗留项；
- `24_USER_ACCEPTANCE_CHECKLIST.md`：加入需要用户目测的步骤（见 §1.1 第 8 条）。

**交接登记（版本控制要用，必须做）**：每个包审查修正后，对本包**新增或修改的每个文件**（包括 `builtin_pkgs.h`、`web_page.h` 等生成文件、日志和截图）运行 `git hash-object -w <file>`，再在下表追加一行。一个文件被多个包修改时，每个包都要登记它在该包结束时的 blob。

| 包 | 完成时间 | 文件 → blob | 固件 sha256 | 测试结果（主机 / 设备） | 审查结论 | 遗留 R-LED-* |
|---|---|---|---|---|---|---|
| L1 | 2026-12-08 18:50:08 Adelaide | `Desk/DeskOS/DeskOS.ino` → `b8c7288c7f87ad47f6d9a258ad69458b7968899b`<br>`Desk/DeskOS/src/core/led_fx.cpp` → `424b5a0ec0983f4446165f4c4aef96398ec8c1b2`<br>`Desk/DeskOS/src/core/led_fx.h` → `0db4d12e794ef89f5129489a759dd4c697faab00`<br>`Desk/DeskOS/src/hal/leds.cpp` → `fdc5979351e3478300eb644eeed307c79993c3bc`<br>`Desk/DeskOS/src/hal/leds.h` → `66d2ec27c8633e738ddebf81e213943557816319`<br>`Desk/DeskOS/src/sys/builtin_pkgs.h` → `b371cae7bd2f84c9f4ee3e8d4a8725c382dd3b6f`<br>`Desk/DeskOS/src/sys/timer.cpp` → `1a9daa8e0b23e1a3a80775bfc77a62a8d4cafe1a`<br>`Desk/DeskOS/src/sys/web_page.h` → `a581b06b3094019f5a069be7170fca11b497c007`<br>`Desk/DeskOS/src/ui/ui.cpp` → `d77ffa3803f27fd01bee1f7508c62e18d85bf034`<br>`Desk/docs/00_PLAN.md` → `d2f5b28a5c38c02cc8842179ef0205f2596831cd`<br>`Desk/docs/06_EVIDENCE.md` → `7f7d4812a2cbe8cf2cdf56d773ef6fbb1f090883`<br>`Desk/docs/16_TIMEBOX_AND_RISKS.md` → `632677b94593d695b901f19913659a5569ec419d`<br>`Desk/docs/24_USER_ACCEPTANCE_CHECKLIST.md` → `acc219b8260e07f16bd0ec08392746b1abfd088d`<br>`Desk/docs/32_LED_TOOLKIT_PLAN.md（登记前快照）` → `91f631fd9d96a02e9b90caf885a66170a333f56a`<br>`Desk/docs/34_LED_L1_REVIEW.md` → `1fa31505340ffa24ed3a559f04c057aa603ff5d7`<br>`Desk/docs/device/l1_home_ring.png` → `57a61f313443776ad8fc4d54a082199d34eb3ee5`<br>`Desk/docs/device/l1_home_ring_ratio.png` → `e1b0383a16d3190da2708ac97b95c007c1882080`<br>`Desk/logs/h3_smoke_l1_final_20261208_143324.log` → `d7f887574e298024160596da204189bfd23dd8dc`<br>`Desk/logs/h3_smoke_l1_ratio_20261208_143731.log` → `5e4f514d4053bc4e9f6da16e9c583aeb644b1534`<br>`Desk/logs/l1_boot_20261208_143016.log` → `8fba26e3aca4f7f9281003216e1d5bd1117458b0`<br>`Desk/logs/l1_build_20261208.txt` → `14e24818dfbddd96c1c1073f2a6bd4aaf68f650a`<br>`Desk/logs/l1_build_final_20261208.txt` → `6f844c32a104379227567089b157cec51b0b7554`<br>`Desk/logs/l1_build_ratio_20261208.txt` → `e09cf9fe1f31dfc8325d4cfc47767762c398b128`<br>`Desk/logs/l1_device_final_20261208.txt` → `0bcde3051469c938629dc1af15a6a67cfffd61a5`<br>`Desk/logs/l1_device_first_20261208.txt` → `87620cc6aa09fbdf910b15f7549996dc7cfd8414`<br>`Desk/logs/l1_device_ratio_20261208.txt` → `9dfa290b0a8b2c76f115b6a50e558207afd525a4`<br>`Desk/logs/l1_final_boot_20261208_143125.log` → `fcb21cec90f5df0cdb420759f272569213ea10ae`<br>`Desk/logs/l1_flash_20261208.txt` → `d3412a85d2e4ba7e2e38db0c6428ff4dc7dfc5ff`<br>`Desk/logs/l1_flash_final_20261208.txt` → `52ec457943d50078e2828c3c747f3ce771552f50`<br>`Desk/logs/l1_flash_ratio_20261208.txt` → `00452d162a3213dd8b0bdfbb7ff0ee4e61e92825`<br>`Desk/logs/l1_h3_ratio_result_20261208.txt` → `9b06f956c0e907d52c89dc5de4ebdea49ce5bc04`<br>`Desk/logs/l1_h3_result_20261208.txt` → `9c1b5bda4e306f60dabe4b4c26f0fbaa7032bb06`<br>`Desk/logs/l1_home_compare_20261208.txt` → `e53af6bb61b193ccc8d55c23298d3b86db538766`<br>`Desk/logs/l1_home_prepare_20261208.txt` → `8549d00501867325fb61ff9474bcdc8cd22638af`<br>`Desk/logs/l1_home_ratio_compare_20261208.txt` → `5177dad32053b7c51fefdaf44a694c9d4389d48e`<br>`Desk/logs/l1_home_ratio_prepare_20261208.txt` → `b5478f24daf61c17185e3a3dc96f824b8b21f4f0`<br>`Desk/logs/l1_host_20261208.txt` → `2d0cadd3196b5e4d897a6da2759d88bc545b70cd`<br>`Desk/logs/l1_host_final_20261208.txt` → `c3affd038ae3cb00178a8c81270d9c459cfb480e`<br>`Desk/logs/l1_host_ratio_20261208.txt` → `de17ea391b92dc3f9b288edcd0a53816c96c32fa`<br>`Desk/logs/l1_led_serial_20261208.log` → `7edb452b34ae8d503f5186b0ca4956e24f268b61`<br>`Desk/logs/l1_led_serial_ratio_20261208.log` → `5a6e661aac1c659ab3762b94b353f928bc7bdd5a`<br>`Desk/logs/l1_memory_check_20261208.txt` → `c74cff9c566d7d297a25e7821242f2551a1f3f15`<br>`Desk/logs/l1_ratio_boot_20261208_143535.log` → `8a81b7a448b9eb8b736f2ffc5721433542a97656`<br>`Desk/logs/l1_screenshot_20261208.txt` → `ba1ccc2e9e93123bb6bfd40f7d1bbe2d26a95a62`<br>`Desk/logs/l1_screenshot_ratio_20261208.txt` → `687bef8fb71cbca99c375e6f585de9595555d2c4`<br>`Desk/logs/l1_visual_tool_smoke_20261208.txt` → `d9ba3bd851141e745625adf22e7b6c307ffb65c0`<br>`Desk/test/host/led_fx_test.cpp` → `ffb42e841c367e152aaf8e9739d04b5beede9ae3`<br>`Desk/test/host/led_hal_test.cpp` → `ca820b6e772934df2834834f13c1a4bf45f3bff1`<br>`Desk/test/host/led_stubs/Arduino.h` → `5f2a462d8c11ca83a620f0f5878cd5c1170d94c9`<br>`Desk/test/host/led_stubs/FastLED.h` → `5463524fc6ca2bee92949637907eaee94cb280db`<br>`Desk/test/l1_led_engine_test.py` → `4565b800cd5f3812ac6b86fe7b5682f1c181434c`<br>`Desk/tools/led_visual_check.py` → `43b622fcf33b90886bd8d1ee8a18f962ef898a1c` | `d917536409e2dec0603347f8b9c2f9e12aabf51cca0ed8d14ad02df62504e3fa` | 主机全套通过（含独立复跑）；设备25/26 FAIL（show max2573µs）、H3设备11/11/主机5/5、堆差FAIL；本轮仅文档，无受影响用例重跑 | 可以按时间盒带遗留交接（34；必须修复：无） | R-LED-PERF、R-LED-MEM、R-LED-VISUAL、R-LED-TIMEBOX、R-LED-DESIGN、R-LED-COVERAGE |
| L2a | 2026-12-08 19:45:02 Adelaide | `Desk/DeskOS/src/core/timer.h` → `5c79f01dbf2bab44cae46616515f63bb6931c422`<br>`Desk/DeskOS/src/core/timer_record.h` → `9349a3b3832525694d132ac1aa55f78269bfabd5`<br>`Desk/DeskOS/src/sys/builtin_pkgs.h` → `b371cae7bd2f84c9f4ee3e8d4a8725c382dd3b6f`<br>`Desk/DeskOS/src/sys/timer.cpp` → `0138b24fbab4808944ccfd920244b93116308980`<br>`Desk/DeskOS/src/sys/web_page.h` → `a581b06b3094019f5a069be7170fca11b497c007`<br>`Desk/DeskOS/src/ui/timer_screen.cpp` → `46bf57e60e92c2ca44fc81e6c90970e1afd46f18`<br>`Desk/DeskOS/src/ui/ui.cpp` → `c4304ca05b56c7fe802b7c9134cc373ec9e672d2`<br>`Desk/DeskOS/src/ui/ui.h` → `bff4ab112d278b8533162711122a6b8ab6796901`<br>`Desk/docs/00_PLAN.md` → `cf49eef5cae0f6b5a8031cfbbbef3480885247e0`<br>`Desk/docs/06_EVIDENCE.md` → `496f5c9b61692671bd8a906b7fe6ed5ac36080c6`<br>`Desk/docs/16_TIMEBOX_AND_RISKS.md` → `413a34ef19bff573c1ea51c15dde6bb9084ba039`<br>`Desk/docs/24_USER_ACCEPTANCE_CHECKLIST.md` → `c34452e369366f074844ddb588ec15ece6092397`<br>`Desk/docs/32_LED_TOOLKIT_PLAN.md（登记前快照）` → `ffe999d47b782e0aed6233b5e5faf5b3d3da801a`<br>`Desk/docs/35_LED_L2A_REVIEW.md` → `8192db0d6352509a383407778ce3d53745c1213e`<br>`Desk/docs/device/l2a_20261208_app_hold.png` → `5a39b5e4f8bdaebe3656447b951f1caff09eac32`<br>`Desk/docs/device/l2a_final_20261208_app_hold.png` → `8d17cf8ed7c23b0221226fa6b6ab80e238b1f623`<br>`Desk/docs/device/l2a_final_20261208_app_hold_led_off.png` → `480cef510a2deb6e58910a990316ac8f12edf64e`<br>`Desk/docs/device/l2a_r2_20261208_app_hold.png` → `8d17cf8ed7c23b0221226fa6b6ab80e238b1f623`<br>`Desk/docs/device/l2a_r3_20261208_app_hold.png` → `cda0ac69396f562c9117277df6e5367caa68be84`<br>`Desk/logs/l2a_api_20261208.txt` → `e69de29bb2d1d6434b8b29ae775ad8c2e48c5391`<br>`Desk/logs/l2a_api_capture_20261208.txt` → `3e03e7f92610e99b2bf9e917bfa87df8d15fb910`<br>`Desk/logs/l2a_api_final_20261208.txt` → `d74ea6552e2d7b52f52b1ca4e48095fc108fc716`<br>`Desk/logs/l2a_api_final_capture_20261208.txt` → `28e609eef058a22e323b4684cbea572279dd3dbb`<br>`Desk/logs/l2a_api_final_serial_20261208.log` → `28e609eef058a22e323b4684cbea572279dd3dbb`<br>`Desk/logs/l2a_api_r2_20261208.txt` → `75519187f2d9842cf99891a9fbed85f64d8374b4`<br>`Desk/logs/l2a_api_serial_20261208.log` → `3e03e7f92610e99b2bf9e917bfa87df8d15fb910`<br>`Desk/logs/l2a_boot_20261208_193316.log` → `9612f8150e2593427cbb7bbc05ed5c8fa2c4aad5`<br>`Desk/logs/l2a_build_20261208.txt` → `63efb0e00dbd0fe9d2ddc1d7f1be2695359a3f11`<br>`Desk/logs/l2a_build_final_20261208.txt` → `1f51f323aaec79f39bf5e18fd791c60382502e08`<br>`Desk/logs/l2a_build_fix_20261208.txt` → `b6df54b997e6ea1442a4fa428931e688f760c949`<br>`Desk/logs/l2a_device_20261208.txt` → `7be5b5d7d77d072248ec48e81384b7163cc69cec`<br>`Desk/logs/l2a_device_final_20261208.txt` → `475ccab71b85bd17e21375d8ec0c94004245e625`<br>`Desk/logs/l2a_device_r2_20261208.txt` → `cdc08a4f03c39600aa7458b435f3de6a35794968`<br>`Desk/logs/l2a_device_r3_20261208.txt` → `7575733b0089cce3eb04a1d648d6aa86f177c899`<br>`Desk/logs/l2a_final_boot_20261208_193956.log` → `68b50eb250f18ec246cb9053615649bc0d942d6f`<br>`Desk/logs/l2a_flash_20261208.txt` → `444bfc5477539374b4b37a038520a91be62c5de4`<br>`Desk/logs/l2a_flash_final_20261208.txt` → `122fd9e325b53d048c5a674eefacb8f841fdf037`<br>`Desk/logs/l2a_host_20261208.txt` → `71b5fd483ae77498e9a51a2e2fab11d8558535a0`<br>`Desk/logs/l2a_host_final_20261208.txt` → `b62018f5e4400b4c38cfcb321911df46bff814e0`<br>`Desk/logs/l2a_host_fix_20261208.txt` → `3d8509f741a79d080a5766ed80715548c61b2f50`<br>`Desk/logs/led_l2a_20261208.log` → `749bce78866d89dff25f0f0026d9d6a5fe94a927`<br>`Desk/logs/led_l2a_final_20261208.log` → `f1671c2a822917762cbf30e9c000b8d8335f2ba1`<br>`Desk/logs/led_l2a_r2_20261208.log` → `ad6ed5a8a7735700987d71466d5260be51e075a7`<br>`Desk/logs/led_l2a_r3_20261208.log` → `3b49eac608c04096674f1cdd735afee326b40c8f`<br>`Desk/test/host/timer_test.cpp` → `6a6b07459670c7d0f85fa1da0e6a0d4bac40c7cb`<br>`Desk/test/l_led_test.py` → `45bc3014539fed9197c7a69cb365ebb404757467` | `4bae1368b5e15b695f207f89d98ff1f9acf2964c22dc408b55e3a58a5cbe8287` | 主机全套（timer70）；设备26/26；API66/66；首轮13/23、r2 22/23失败保留 | 可以按时间盒带遗留交接（35独立复核；初审M1已修） | R-LED-PERF、R-LED-VISUAL、R-LED-TIMER-LEGACY（L1历史MEM/TIMEBOX保留） |
| L2b | 2026-12-08 21:19:35 Adelaide | `Desk/DeskOS/src/hal/leds.cpp` → `85f88c603b0e4d4507a81ebbe8859568dcb4d1da`<br>`Desk/DeskOS/src/hal/leds.h` → `7065c5aba4985d0c92e3397faadda95845101647`<br>`Desk/DeskOS/src/sys/appsvc.cpp` → `a58838eb3a16f3ffde20026b0da5873d3ab3cf10`<br>`Desk/DeskOS/src/sys/appsvc.h` → `4725723dbab611dada710a8894c708f2e905ba93`<br>`Desk/DeskOS/src/sys/builtin_pkgs.h` → `af923876a82a1a48e5f4736f4136773afee3fdac`<br>`Desk/DeskOS/src/sys/catalog.cpp` → `a8a06011b16c6982e0b674d1f957da455fc8d77a`<br>`Desk/DeskOS/src/sys/web.cpp` → `49c95849145f938f5fdd7c3e1315ef54e085f6af`<br>`Desk/DeskOS/src/sys/web_page.h` → `a581b06b3094019f5a069be7170fca11b497c007`<br>`Desk/DeskOS/src/ui/ui.cpp` → `014a72508dd5269561e1e0a6b89f1812d031a4aa`<br>`Desk/docs/00_PLAN.md` → `8bbe88adfbe606eed1df31aa1360611b7211c666`<br>`Desk/docs/06_EVIDENCE.md` → `81bc7065ac9b5ada586d063b556f1ca7cff377c5`<br>`Desk/docs/16_TIMEBOX_AND_RISKS.md` → `704b72a2603f7b895c8b85fee3ca9e3423eb82f0`<br>`Desk/docs/24_USER_ACCEPTANCE_CHECKLIST.md` → `b0c77465b5d7c0546f7110320fcd0ddb9359d8fd`<br>`Desk/docs/32_LED_TOOLKIT_PLAN.md（登记前快照）` → `65721ac5ce372ef00d8134ee1a5755d49593e680`<br>`Desk/docs/device/led_l2b_20261208_f_store_confirm.png` → `38606a7c989902eef94b27a1bf9727f20f260c5a`<br>`Desk/docs/device/led_l2b_20261208_f_store_detail.png` → `d27a4b76776a982714c7cd292049da7348a779c8`<br>`Desk/docs/device/led_l2b_20261208_f_store_list.png` → `28f8e4bdb900147f2a91b5dafd1714d17a0c07d8`<br>`Desk/docs/device/led_l2b_20261208_f_store_restore_row.png` → `c2ed80d86a01a416f4f21b5298a198bfeb9ba4e0`<br>`Desk/logs/l2b_device_20261208.txt` → `fdfe48c9640ada8a854665b8bcbdc478853bc14c`<br>`Desk/logs/l2b_fgfix_20261208.txt` → `f9816889fff7c8939d9b34d448071aa48fca8520`<br>`Desk/logs/l2b_store_20261208.txt` → `18ee086961de1961be495a52cc2bd0dcf692fd4d`<br>`Desk/logs/led_api_20261208.txt` → `945a1fd2a65af2c8cce249922acbc4b7c59e1891`<br>`Desk/logs/led_api_capture_20261208.txt` → `0297ec9ab210801c938f79c9d60bcecbb0e3174b`<br>`Desk/logs/led_api_serial_20261208.log` → `0297ec9ab210801c938f79c9d60bcecbb0e3174b`<br>`Desk/logs/led_final_boot_20261208_200217.log` → `13682a8efdb02e25d6319507b2f1303deecf515a`<br>`Desk/logs/led_final_build_20261208.txt` → `42acaf107d9a3c3fa2d8bbf7ba7ca7890b7ae4e3`<br>`Desk/logs/led_final_build_catalog_20261208.txt` → `74597412b86d9688bf4068e0583251a08c3813b3`<br>`Desk/logs/led_final_build_r2_20261208.txt` → `0fca2cb7850f5aebd1bd0ef7e10cdc1eb5d87691`<br>`Desk/logs/led_final_build_r3_20261208.txt` → `e400ec58f0fe3891e2be8184a6de6c1811dc4ca1`<br>`Desk/logs/led_final_build_r4_20261208.txt` → `4082dd343a914114475f982d47dc1095385e8ccd`<br>`Desk/logs/led_final_catalog_boot_20261208_203358.log` → `61664d9fbf6387a525137d598007542a724c7118`<br>`Desk/logs/led_final_catalog_flash_20261208.txt` → `e5b45483446bd15bccab5065fa42280614700fb7`<br>`Desk/logs/led_final_flash_20261208.txt` → `7dc02d567821801668269e1d993c313a9cd78623`<br>`Desk/logs/led_final_host_20261208.txt` → `973887628c7c1316a9c3b27ae041bc0bdf065aa3`<br>`Desk/logs/led_final_restore_20261208.txt` → `3b637af1ebcb6b142b38d97d2a0d697c2bc90938`<br>`Desk/logs/led_hal_lifecycle_20261208.txt` → `3efe4bc6120246480764a844ded21a1535859a36`<br>`Desk/logs/led_l2b_20261208.log` → `ac7f181008d7081e3846e4a899acd40a08a8f9b7`<br>`Desk/logs/led_l2b_fgfix_20261208.log` → `0fe1b512305240cde8476e6ab73890dc1163eda9`<br>`Desk/logs/led_l2b_l3a_boot_20261208_195203.log` → `3ac58ec042173b9ad77ffa49475e09d66e9243ee`<br>`Desk/logs/led_l2b_l3a_build_20261208.txt` → `e288c6a85948d8eb5588b7e26cfdcd507c58c8dd`<br>`Desk/logs/led_l2b_l3a_flash_20261208.txt` → `115e31927ede4a0d5831cf56ceeafdbd13664124`<br>`Desk/test/f_store_test.py` → `edf653f860241a86ed9ce1cc088a75c0da1de4ed`<br>`Desk/test/host/led_hal_test.cpp` → `0204cf63fc4b44a4f43737c937ad0d7ced50a8bc`<br>`Desk/test/l_led_test.py` → `51e1d9a2de8dd77808840ac9961b8ec2b410a966` | `256cde192b3f4e0b3f0296fad09785c76d84a76171664f9afe8180521c251b73` | 成功/坏checksum安装6项PASS；首轮前台观察超时，定点补测4/4；商店全套、API66/66；HAL46/46 | 按用户要求：功能交接，独立审查延期至下一阶段 | R-LED-PERF、R-LED-VISUAL、R-LED-REVIEW |
| L3a | 2026-12-08 21:19:35 Adelaide | `Desk/DeskOS/src/app/host.cpp` → `a2a0e8311a9fc115aec5329fc795661cfbc20be6`<br>`Desk/DeskOS/src/core/pkg.h` → `17cb8a6c9c57cf58dc91c0434792e13c70e24a77`<br>`Desk/DeskOS/src/hal/leds.cpp` → `85f88c603b0e4d4507a81ebbe8859568dcb4d1da`<br>`Desk/DeskOS/src/hal/leds.h` → `7065c5aba4985d0c92e3397faadda95845101647`<br>`Desk/DeskOS/src/rt/rt_platform.h` → `9b3e9cd36715cc2f8c8fbac7137b654b8a07a78a`<br>`Desk/DeskOS/src/rt/runtime.cpp` → `585a85288b60fc7a8cfe7d6367e4fdd5f02ddded`<br>`Desk/DeskOS/src/rt/runtime.h` → `0a7ec49a9ac553af530c80249f502824b6ab9bcd`<br>`Desk/DeskOS/src/sys/builtin_pkgs.h` → `af923876a82a1a48e5f4736f4136773afee3fdac`<br>`Desk/DeskOS/src/sys/web_page.h` → `a581b06b3094019f5a069be7170fca11b497c007`<br>`Desk/docs/00_PLAN.md` → `8bbe88adfbe606eed1df31aa1360611b7211c666`<br>`Desk/docs/02_APP_API.md` → `027fbf2b6fee47e12725d0964bf6223370ba021a`<br>`Desk/docs/06_EVIDENCE.md` → `81bc7065ac9b5ada586d063b556f1ca7cff377c5`<br>`Desk/docs/16_TIMEBOX_AND_RISKS.md` → `704b72a2603f7b895c8b85fee3ca9e3423eb82f0`<br>`Desk/docs/24_USER_ACCEPTANCE_CHECKLIST.md` → `b0c77465b5d7c0546f7110320fcd0ddb9359d8fd`<br>`Desk/docs/32_LED_TOOLKIT_PLAN.md（登记前快照）` → `61e3087c1c54ac44e9c51a0fb4f2f3f147209b12`<br>`Desk/logs/l3a_device_20261208.txt` → `b88e9863b865448f1c66e3fc63d766957b09a400`<br>`Desk/logs/led_api_20261208.txt` → `945a1fd2a65af2c8cce249922acbc4b7c59e1891`<br>`Desk/logs/led_api_capture_20261208.txt` → `0297ec9ab210801c938f79c9d60bcecbb0e3174b`<br>`Desk/logs/led_api_serial_20261208.log` → `0297ec9ab210801c938f79c9d60bcecbb0e3174b`<br>`Desk/logs/led_final_boot_20261208_200217.log` → `13682a8efdb02e25d6319507b2f1303deecf515a`<br>`Desk/logs/led_final_build_20261208.txt` → `42acaf107d9a3c3fa2d8bbf7ba7ca7890b7ae4e3`<br>`Desk/logs/led_final_build_catalog_20261208.txt` → `74597412b86d9688bf4068e0583251a08c3813b3`<br>`Desk/logs/led_final_build_r2_20261208.txt` → `0fca2cb7850f5aebd1bd0ef7e10cdc1eb5d87691`<br>`Desk/logs/led_final_build_r3_20261208.txt` → `e400ec58f0fe3891e2be8184a6de6c1811dc4ca1`<br>`Desk/logs/led_final_build_r4_20261208.txt` → `4082dd343a914114475f982d47dc1095385e8ccd`<br>`Desk/logs/led_final_catalog_boot_20261208_203358.log` → `61664d9fbf6387a525137d598007542a724c7118`<br>`Desk/logs/led_final_catalog_flash_20261208.txt` → `e5b45483446bd15bccab5065fa42280614700fb7`<br>`Desk/logs/led_final_flash_20261208.txt` → `7dc02d567821801668269e1d993c313a9cd78623`<br>`Desk/logs/led_final_host_20261208.txt` → `973887628c7c1316a9c3b27ae041bc0bdf065aa3`<br>`Desk/logs/led_final_restore_20261208.txt` → `3b637af1ebcb6b142b38d97d2a0d697c2bc90938`<br>`Desk/logs/led_l3a_20261208.log` → `adce758ecf214690b7bfb6088e5144a66b8759e8`<br>`Desk/logs/led_rt_fix_20261208.txt` → `efb5abf3bdef66001022f7ddb010957eda2a2548`<br>`Desk/logs/led_tools_20261208.txt` → `22fe6c3de3a2c03d19f5fb9a2d6f2ea87035b309`<br>`Desk/test/api_test.py` → `9c01e2be47926f254984ff04d6540b1eb39e8a2e`<br>`Desk/test/fixtures/apps/bad_api/app.json` → `f5716ed3defb8239797c16ecf177561305042663`<br>`Desk/test/fixtures/apps/ledfx/app.json` → `957fa52b684c63c06b3a5f40206d2d326c4da565`<br>`Desk/test/fixtures/apps/ledfx/main.lua` → `d9906d9b6b348370d02221998ba9725d383097d9`<br>`Desk/test/host/host_platform.h` → `0b82c9cae134febfc4406df189043b9c5b75bd15`<br>`Desk/test/host/repo_test.cpp` → `71f970839afae93ab801ea0b61122f9de7cd1ad5`<br>`Desk/test/host/rt_test.cpp` → `55c72557ef1942892fbfac5136284b52d4987fc8`<br>`Desk/test/l_led_test.py` → `51e1d9a2de8dd77808840ac9961b8ec2b410a966`<br>`Desk/test/tools_test.py` → `749f696531015ddd1b0684a4c55cb27c57f5755f`<br>`Desk/tools/mapk.py` → `72cb7d302c068835de098fc39284ceabc035bb39` | `256cde192b3f4e0b3f0296fad09785c76d84a76171664f9afe8180521c251b73` | API2设备10/10、API66/66、工具6/6；主机首轮rt4断言FAIL，修测试后rt176/176；其余组初轮绿 | 按用户要求：功能交接，独立审查延期至下一阶段 | R-LED-VISUAL、R-LED-REVIEW；性能历史遗留保留 |
| L3b | 2026-12-08 21:19:35 Adelaide | `Desk/DeskOS/src/sys/builtin_pkgs.h` → `af923876a82a1a48e5f4736f4136773afee3fdac`<br>`Desk/DeskOS/src/sys/web_page.h` → `a581b06b3094019f5a069be7170fca11b497c007`<br>`Desk/apps/dino/app.json` → `497aaededb9ab27b15942129e325e20dd2c12e02`<br>`Desk/apps/dino/main.lua` → `888c8ba8022ca4f7745e27e626adad85be847461`<br>`Desk/apps/plane/app.json` → `8aefd39a715744af258566508461c315a6a179b0`<br>`Desk/apps/plane/main.lua` → `1451678ad8ac53923a52ade0e873067e546fe6ff`<br>`Desk/docs/00_PLAN.md` → `8bbe88adfbe606eed1df31aa1360611b7211c666`<br>`Desk/docs/06_EVIDENCE.md` → `81bc7065ac9b5ada586d063b556f1ca7cff377c5`<br>`Desk/docs/16_TIMEBOX_AND_RISKS.md` → `704b72a2603f7b895c8b85fee3ca9e3423eb82f0`<br>`Desk/docs/24_USER_ACCEPTANCE_CHECKLIST.md` → `b0c77465b5d7c0546f7110320fcd0ddb9359d8fd`<br>`Desk/docs/32_LED_TOOLKIT_PLAN.md（登记前快照）` → `e4e36fa76d89df8a8285a8283d699253201f1df6`<br>`Desk/logs/e_games_serial_20261208_203416.log` → `ad0da1eed54663b0a20d4e8b501c79d34570a03c`<br>`Desk/logs/led_e_games_20261208.txt` → `12a482f7c55c64f51c0f00b9962feaac55aa5b29`<br>`Desk/logs/led_final_boot_20261208_200217.log` → `13682a8efdb02e25d6319507b2f1303deecf515a`<br>`Desk/logs/led_final_build_20261208.txt` → `42acaf107d9a3c3fa2d8bbf7ba7ca7890b7ae4e3`<br>`Desk/logs/led_final_build_catalog_20261208.txt` → `74597412b86d9688bf4068e0583251a08c3813b3`<br>`Desk/logs/led_final_build_r2_20261208.txt` → `0fca2cb7850f5aebd1bd0ef7e10cdc1eb5d87691`<br>`Desk/logs/led_final_build_r3_20261208.txt` → `e400ec58f0fe3891e2be8184a6de6c1811dc4ca1`<br>`Desk/logs/led_final_build_r4_20261208.txt` → `4082dd343a914114475f982d47dc1095385e8ccd`<br>`Desk/logs/led_final_catalog_boot_20261208_203358.log` → `61664d9fbf6387a525137d598007542a724c7118`<br>`Desk/logs/led_final_catalog_flash_20261208.txt` → `e5b45483446bd15bccab5065fa42280614700fb7`<br>`Desk/logs/led_final_flash_20261208.txt` → `7dc02d567821801668269e1d993c313a9cd78623`<br>`Desk/logs/led_final_host_20261208.txt` → `973887628c7c1316a9c3b27ae041bc0bdf065aa3`<br>`Desk/logs/led_final_restore_20261208.txt` → `3b637af1ebcb6b142b38d97d2a0d697c2bc90938`<br>`Desk/logs/led_games_after_20261208.txt` → `1d9c123f4006fc205acf203c823d4bc2d09d3797`<br>`Desk/logs/led_games_after_20261208_result.json` → `84067dd258b8a4157f0e0b6c087e024f36bbd158`<br>`Desk/logs/led_games_before_20261208.txt` → `b04b3a3ed3f88e51375081484e4e952d9b8b266a`<br>`Desk/logs/led_games_before_20261208_result.json` → `0cc043dd230931a6a8e9e1a5c45c53f97fc1b12f`<br>`Desk/logs/led_games_host_final_20261208.txt` → `fa1b22b89961243ef48fa6f2307c47d5870b8c49`<br>`Desk/logs/led_games_host_fix_20261208.txt` → `9e38101e39e16e1eb905ba4326119f2c5354e99c`<br>`Desk/logs/led_led_games_after_20261208.log` → `36ec5c4688ef4eb8865c16256c879e641d2f1196`<br>`Desk/logs/led_led_games_before_20261208.log` → `c711c0f1d6d4d989afe5a53cd7445b693bdbe00d`<br>`Desk/logs/led_perf_capture_audit_20261208.json` → `9db2a7d710615a3b2829daaabbdc1316a21e3b2a`<br>`Desk/logs/led_upgrade_20261208.txt` → `2e2dc106e6b9f5188c2783ddb7e1496964288f95`<br>`Desk/test/host/games_test.cpp` → `62df495dfcba1120834a530f60980bb45fc92368`<br>`Desk/test/l_led_perf.py` → `bae714d731aef7cbe879683a279cb4cc2c284f4a` | `256cde192b3f4e0b3f0296fad09785c76d84a76171664f9afe8180521c251b73` | games32/32（原24不变）；最终e_games全套通过；两款升级1.1.0；60s对照PF缺口审计FAIL，不重跑 | 按用户要求：功能交接，独立审查延期至下一阶段 | R-LED-PERF、R-LED-PERF-CAP、R-LED-VISUAL、R-LED-BUILTIN、R-LED-REVIEW |

## 7. 需要用户决定的事（不阻塞执行；默认做法如下）

- **U1 内置应用升级**：新固件里的内置应用版本更高时，是否自动升级已安装的旧版本？现在只在首次启动时安装。默认：本计划不改，记为 R-LED-BUILTIN，等用户决定。
- **U2 颜色与亮度定稿**：33 §2 的数值以用户目测为准。执行者只把验收步骤写进 `24`，不要自行反复调色。
- **U3 在线目录**：是否把 dino、plane 1.1.0 发布到目录？默认不发布。
- **U4 Flash 频率歧义（2026-12-08，审查 34）**：33 §1 要求每秒不超过 3 次闪烁，§3 Flash 明定 120/120 ms（约 4.17 周期/秒，单次事件最多 3 闪）。保留明确的 120/120 ms 实现，不改 33；请设计负责人澄清限制按事件计数还是周期速率。关联 R-LED-DESIGN。**已决定（2026-12-08，设计负责人，见 39）**：按任意 1 秒窗口内亮起的次数计（WCAG 2.3.1 口径），120/120 ms × n≤3 符合，保留现有时序。另加一条规则：同一层两组 Flash 的起点至少相隔 1000 ms，不足时丢弃新请求。L2b 是第一个由事件触发 Flash 的包，由它在 `hal::ledFlash` 中统一实现这条规则，并补主机测试。33 §1、§3 已同步。
- **U5 API版本闸遗漏（2026-12-08）**：L3a范围原文称打包器只做范围校验，但当前 `mapk.py:HOST_API` 与 `core/pkg.h:kHostApi` 还各有API1上限，`repo_test`也用API2作未来版本。不更新会导致API2包不能安装。按设计意图升到2、repo负例升到3；runtime版本引用pkg.h同一常量，未改33设计。
- 执行中如果发现 33 的设计无法实现或明显不合理，写在这里：日期、问题、证据、建议，然后按原设计中最接近的可行做法继续。

## 8. 本计划不做

- Wi-Fi 连接中的灯效、OTA 进度灯、开机动画、按住 A 的灯反馈（理由见 33 §5）；
- 灯的功耗测量（没有仪器，按 `led_max` 上限控制）；
- 修改 `SelfTest/`、调试 SD 卡、push、开 PR、公网部署。
