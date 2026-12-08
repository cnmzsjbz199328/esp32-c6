# 阶段 C 独立时间盒审查

日期：2026-12-06（Adelaide 约 22:30–22:45）。

审查快照：`/private/tmp/claude-501/-Users-tangjiang-My-project-esp32-c6/62030c50-1cbd-4b18-9164-898ec0c83889/scratchpad/c-review/`，即 git 暂存区导出。其中 `PHASE_C.diff` 是相对 c4a86ec 的完整差异，sha256 为 `0e73770fcbb0c00e3c70c2aa9e2f962e8a7595f0f637d0639a787422bf871057`。

审查范围与限制：
- 只读该快照，实际查看了截屏，运行了主机测试和一个只读探针。
- 未访问原仓库、串口或设备网络，未烧录，未提交。
- 快照中的 `settings.*`、`bus.h`、`storage.cpp` 是 c4a86ec 版本。工作区里它们的未暂存修改属于 D，不在本审查范围。
- 暂存区与已烧录镜像是否相同，由主代理另行重建核对，本审查没有独立确认。

**结论：可以按时间盒带遗留提交。**

- C1 的 E1 成立。
- C2–C5 的软件路径 E2 在各自声明的范围内成立。
- 遗留项：LED 实体可见、完全断电恢复、真实游戏路径、断电后的参数保存，均按 DEFERRED 处理；设备计时页和提醒页的按键操作、`unknown_elapsed`、单次长测/空载等也只能算未覆盖（见 C2、C4、C5 及文档项 Doc3）。
- 未发现必须在提交前修复的代码缺陷。
- 一处中等代码问题（空闲态改设置后仍显示旧时长）建议在 D 阶段修，因为 D3 的手机改计时参数会直接触发它。
- 若干文档措辞建议随本次提交顺带修正。它们是纯文档改动、不影响固件，不阻塞。

本审查只允许按时间盒推进，不授权 push、PR 或公开部署。

## 独立验证

- **主机测试（E1）。** 在快照根执行 `OUT=<快照根>/host-build bash Desk/test/run_host_tests.sh`，全部通过：
  - runtime 157、budget_tick 12002、float_math 2471236（最坏 1 ULP）、gesture 19、pair_window 29、repo 191
  - **timer_test 42 项、0 失败**，与 `logs/c_timer_host_fix_20261206.txt` 一致
  - 输出保存在快照根 `host-tests.log`
- **只读探针。** 快照根 `review_probe_timer.cpp` / `.log`，不属于交付，只调用 `core/timer.h`：
  - P1：空闲态 countdown 300→600 s 后，显示仍为 300 s，按开始后跳到 600 s。
  - P2/P3：番茄钟到时与 start/pause 同轮时，系统层顺序是 tick → alarm()（auto_next 已进入下一段）→ toggle，结果是**下一段被暂停**。
  - P4：倒计时到时与 start 同轮时，提醒被同一次按键立即确认，回到 idle。
  - P5：最大设置 6000 s 的快照能正常恢复。
  - P6：软复位耗时超过一段时，只做一次转换（进入 alarm，completed=1），不补算后续各段。
- **日志数字复算，全部一致。**
  - 最终长测：主机 319543.881120 − 318943.925221 = **599.955898 s**；设备 (604213727 − 4213685) / 1e6 = **600.000042 s**。
  - 首轮镜像观察区间：600.007406–600.033863 s。
  - 自动转换：due − start = 60.002729 s。回归中 5 s 倒计时为 5.002045 s。
  - 暂停：30 000 000 − (25438719 − 24250684) = 28 811 965 µs，与日志完全吻合。
  - 软复位：从 resume 到 `restore=rtc` 共扣除 **1.684815 s**，即 28811965 → 27127150 µs。状态接口读数 28811 → 25111 ms 与文档一致。
- **时间线核对。** 用 `[TIME]` 纪元换算到 Adelaide：
  - 烧录后启动 21:51:03，回归中软复位 21:51:34。
  - 长测在约 22:01:38 到时，自动转换在约 22:02:39 到时；截屏状态栏显示 22:02。
  - 长测串口中无 `[BOOT]`，单调时钟从 4.2 s 连续走到 604.2 s，自动测试从 605.5 s 接着走到 665.5 s。
  - 因此"21:51 烧录的最终镜像上完成回归、长测和自动转换，期间没有复位或重刷"成立。
- **镜像证据。**
  - `c_final_build` 的 app 大小 1654624 B，与 `c_final_flash_result` 的 "Wrote 1654624 bytes / Hash of data verified" 一致。
  - `c_fix_build_20261206.txt`（1654640 B）是未烧录的中间构建，文档没有说明，见 Doc5。
- **截屏。** 实际查看了 `docs/device/c_focus_alarm.png`（512×512，即 128×128 放大 4 倍，sha256 2311b2c5…）：
  - 标题 TIMER FINISHED、TIME UP、完成阶段 FOCUS、页脚 A / B DISMISS。
  - 标题与时钟 22:02 紧贴，已记入 R-C-UI。
  - 另一处外观问题：圆环穿过 "TIME UP" 文字，见 L6。

## 代码审查要点（确认正确的部分）

- **`core/timer.h`**
  - 只接受单调微秒时间，没有墙钟输入。
  - `toggle()` 先 `tick()`，所以截止时刻的暂停不会留下"剩余 0 的暂停态"。
  - `restore()` 先校验 phase、state 和 ≤ 24 h 剩余时间，再改状态。
  - `cycles` 为 0 时有保护。
  - 设置在 web（`web.cpp:544-548`）和 `settings.cpp:30-34` 两处都限幅（countdown 5–6000 s、focus 1–120 min、short 1–60、long 1–90、cycle 1–12），不会出现零时长导致每轮触发 alarm 并写 NVS 的情况。
- **`sys/timer.cpp`**
  - RTC 记录有 magic `TIM2`、FNV 校验，并检查 `rtc >= r.rtc_us`。
  - 上电、掉电（brownout）、未知原因的复位不走 RTC 路径。
  - NVS 路径以 `continuous=false` 恢复为暂停，正在运行的快照置 `unknown`，不伪造流逝时间。
  - `timerCommand` 先处理到时再执行命令（:113）。
  - 设置变更只调用 `configure()`（:95），不改当前 deadline。
  - 模型只在 loop 任务里访问：bus → handleBus、UI 事件、publishStatus。
  - 计时路径只用 `esp_timer_get_time` 和 `esp_rtc_get_time_us`（后者不受 settimeofday 影响）。墙钟只用于页头显示。
- **UI**
  - `TimerAlarm::event` 在 `pop()` 之后不再访问成员。
  - `alarm()` 只在 `!alarm_shown` 时才推出提醒页，所以析构 → ack → tick → alarm 这条链不会重复推页。
  - `Runtime::pause()` 里 on_pause 失败时，`paused_` 为 false，应用进入 Failed，关闭提醒页后由 AppScreen::tick 转到错误页。
- **NVS 写频率**
  - 触发点：每条控制命令、每次到时、运行中每 60 s。
  - 磨损粗估：每次写约 40 B 记录、约 4 个条目，每页约 31 次写；20 KB NVS 在每分钟 1 次时，每页每天约擦 12 次，连续运行 20 年以上才接近 10 万次（未计其他键）。磨损不是问题。
  - 真正的风险是写 Flash 时阻塞 loop。已在 06 中声明保留 A6 风险，见 Doc6。

## 逐项判断

- **C1：E1 成立，有两处限定。**
  - 模型的主要转换都有断言：idle/running/paused/alarm、倒计时确认、专注→短休→专注→长休、auto_next 关、取消、截止边界、三种恢复、非法快照、设置只影响下一段。LongBreak→Focus 没有单独断言，但与 Short→Focus 走同一分支。
  - 限定一：`timer_test.cpp:54-58` 的"墙钟跳变"检查是空检查，`wall` 变量从未进入模型。该性质靠结构成立（模型没有墙钟入口，代码中也没有墙钟读取），不是测试证明的。
  - 限定二：系统层胶水代码（先 tick 再执行命令、`alarm_shown`、RTC/NVS 选择）没有主机测试，只有本审查的代码检查。
- **C2：E2（软件路径）成立。**
  - 倒计时提醒和 ack：`c_final_timer_result`。
  - focus 1 分钟自动进入 long_break，dismiss 后仍在运行：`c_auto_result` 加截屏。
  - LED 实体可见 DEFERRED 正确。另外 LED 的软件层激活也没有任何日志，只有代码检查。
  - 未列入"未覆盖"的缺口：所有设备测试都走 `/api/timer`。设备计时页的按键（A 开始/暂停、长按 A 取消、B 切换模式）和用按键关闭提醒页，都没有设备证据，连注入按键也没有。short_break 和 auto_next=false 在设备上未测，仅有主机覆盖。
- **C3：E2（test.echo 路径）成立。**
  - test.echo 在前台时开始 5 s 倒计时，5.002 s 后到时，应用 paused，ack 后恢复 running。
  - 运行中"切页"没有专门测，但计时是全局 loop 服务，与页面无关。
  - 真实游戏 DEFERRED 正确。另需由 E 测量：游戏中 NVS 检查点造成的帧卡顿。
- **C4：软复位 E2 成立；完全断电 DEFERRED 正确。**
  - 证据：`restore=rtc`、状态 running、扣除 1.68 s，在 SW_CPU 复位后。这同时完成了 §3.9 要求的"RTC 是否跨软复位连续"的实测。
  - 断言偏弱：`timer_api_test.py:72` 的 `0 < after < before` 无法区分"扣除了重启耗时"和"没扣除"。扣除只有串口旁证。
  - NVS 恢复为暂停这条路径在设备上从未执行过（最终启动因 TIM1→TIM2 显示 `restore=none`），只有主机 `restore(continuous=false)`。
  - "POWER GAP UNKNOWN" 显示和 `unknown_elapsed=true` 没有设备证据。
- **C5：误差 E2 成立，但证据只来自主机测量。**
  - 主机 599.956 s。每条记录的到达延迟最多约 100 ms（pyserial 读超时）。start 记录在 NVS 检查点写完后才打印，会让主机测得值偏小，大致能解释那 −44 ms。即使这样，离 ±1 s 仍有约 0.8 s 余量。
  - 局限：单次样本；设备空载、屏幕已调暗；没有应用负载；不是用户可见延迟（像素/LED）。
  - **"设备单调 600.000042 s"不是第二份独立证据。** 它是设备用自己的时钟测自己的 deadline，只说明检测延迟约 42 µs，看不出晶振漂移。文档不应写成"两者均在 ±1 s"的双重确认。
  - 参数保存：矩阵写的"E1"没有对应的主机测试。但日志能当旁证：`c_final_timer_serial_20261206.log:42` 软复位后，`:50` 处 `action=cancel … left_us=30000000`。复位前设置的 countdown_s=30（默认 300）跨软复位保留了，等于有一个参数的日志旁证达到 E2。断电后的参数保存未测。

时间盒：C 从 21:12:15 开始，22:12:15 截止。最终证据在 22:02 前取得，截止后带 DEFERRED 收口，符合 §10 v1.3/v1.4。

## 缺陷与问题（按严重程度）

**必须提交前修复：无。**

**中（不阻塞，建议 D 修）**

- **M1：空闲态改设置后仍显示旧时长。**
  - 位置：`sys/timer.cpp:95` 只调用 `configure()`；`core/timer.h:27-30,37` 的 `left_` 只在 select 或从 idle 开始时刷新。
  - 场景：空闲的 5:00 倒计时，手机把 countdown_s 改成 600。计时页和 `/api/status` 仍显示 05:00 / 300000 ms，按 A 后跳到 10:00（探针 P1）。
  - 建议：在 `timerSettingsChanged()` 里，若状态为 Idle，就 `model.select(model.phase() != Countdown)` 并 `ui::dirty()`。Idle 时 completed 必为 0，所以这样做安全。

**低**

- **L1：截止同轮的命令语义未写进文档**（`sys/timer.cpp:113,120-124`）。
  - 倒计时到时与 start 同轮：提醒被立即确认（P4）。
  - 番茄钟到时与 start/pause 同轮：暂停的是新开始的下一段，提醒页仍保留（P3）。
  - 两种情况都不会出现零剩余的暂停态。建议在 02_APP_API 写明。
- **L2：提醒可能被静默确认。** `timer_screen.cpp:55-56` 的析构会 ack。手机启动应用（`DeskOS.ino:202` 调 `ui::home()`）或更新正在运行的应用（`:225`）都会弹出提醒页，等于在用户没看到的情况下确认了提醒，而且没有日志。建议至少打印 `[TIMER] ack by <reason>`。
- **L3：提醒期间每轮都刷新 LED。** `sys/timer.cpp:102-103` 在提醒期间每轮 `ledFill` 都置脏，导致每次 loop 都调用 FastLED.show（约 200–500 Hz）。只需在闪烁相位变化时更新。
- **L4：软复位后丢失未确认的番茄钟提醒。** `alarm_shown` 只在 RAM、不在 RTC 记录里。auto_next 下提醒页尚未确认时软复位，提醒页和 LED 都会消失（倒计时的 alarm 不受影响，会重新弹出）。
- **L5：测试脚本问题。**
  - 软复位断言偏弱（见 C4）。
  - 墙钟检查是空检查（见 C1）。
  - `timer_drift_test.py:19-20` 写入固定的已提交证据路径，重跑会覆盖原证据。
  - `timer_auto_test.py:20,33` 写死 `/dev/cu.usbmodem21201`；截屏后没有检查 uptime，第二个 PASS 在意外复位后也可能靠 RTC 恢复而通过。
  - `timer_api_test.py` 在 finally 里调用 `command()` 并断言 202，可能掩盖原始失败。
- **L6：外观问题。**
  - 标题与时钟紧贴（已记 R-C-UI）。
  - 圆环穿过 "TIME UP"（`timer_screen.cpp:67-68`）。
  - 计时页页脚写 "B BACK"，但 B 单击实际是切换模式（`:43-44`）。

**文档（不阻塞，建议随本次提交做纯文档修正）**

- **Doc1：** `00_PLAN.md:241`（C5）。把"参数跨重启保存 E1/未单独断言"改为"软复位日志旁证 E2（countdown_s=30，`c_final_timer_serial:50`）；断电后保存 DEFERRED(用户)"。把设备单调值注明为"检测延迟，非漂移证据"。
- **Doc2：** `06_EVIDENCE.md:186` 做同样的澄清。
- **Doc3：** `06_EVIDENCE.md:188` 的"未覆盖"补充：
  - 设备计时页按键和按键关闭提醒页没有设备证据；
  - NVS 暂停恢复路径和 `unknown_elapsed` 显示没在设备上执行过；
  - 设备上未做墙钟跳变测试（长测开始约 2 s 时那次 SNTP 同步跳变幅度未知，不能当证据）；
  - 系统层同轮顺序只经过代码审查。
- **Doc4：** `06_EVIDENCE.md:178-179` 的候选阶段段落标注"历史，已被最终镜像结果取代"。其中"正在进行"和"仍待完成"是过时表述。
- **Doc5：** 在 06 说明 `c_fix_build_20261206.txt`（1654640 B）是未烧录的中间构建。
- **Doc6：** `16_TIMEBOX_AND_RISKS.md`：
  - R-B-PAUSE 更新为"echo + HTTP ack 路径真机 E2；按键关闭待验"；
  - 新增一行，或在 R-A6 下注明：计时运行时 NVS 检查点对游戏帧的阻塞，由 E/H 测量。

## 移交

- **提交范围。**
  - 只提交暂存区，禁止 `git commit -a` 和 `git add -A`。
  - 工作区里 `DeskOS.ino`、`sys/timer.cpp/.h`、`web.cpp`、`ui/placeholders.cpp`、`ui/screens.h`、`settings.*`、`bus.h`、`storage.cpp` 有未暂存的 D 修改。
  - 未跟踪的 `core/timezone.h`、`ui/clock_screen.cpp`、`test/host/timezone_test.cpp`、`logs/d_*` 和 `AGENTS.md` 不属于 C。
  - 提交前用生成 `PHASE_C.diff` 的同一命令重新导出，sha256 应为 `0e73770f…1057`。如果做了上面的文档修正，确认差异仅限于这些文档行。
- **镜像同一性。** app 大小相同只是必要条件。DeskOS 源码中没有 `__DATE__`/`__TIME__`，建议再比对重建 `DeskOS.ino.bin` 的 sha256 与 `logs/c_final_app_hash_20261206.txt`（78eb613c…）。相同即可定论；不同则需逐字节解释后才能下结论。
- **移交 D：**
  - 修 M1（D3 会触发）；
  - 运行中倒计时期间用 `POST /api/time` 或 SNTP 制造墙钟跳变，做设备 E2（D2）。
- **移交 E：** 真实游戏运行时到时；测 NVS 检查点造成的帧卡顿（A6）。
- **移交 H / 用户：**
  - LED 环可见性；
  - 实体按键操作计时页、关闭提醒页；
  - 完全断电后恢复为暂停并显示 POWER GAP UNKNOWN；
  - 断电后参数仍保留。
  - 软件复位不能代替断电。

**建议提交信息：**

```
feat(desk): phase C timer + pomodoro (E1 host 42/42; E2 sw path, timeboxed deferrals)

- core/timer.h monotonic state machine; sys timer service with RTC_NOINIT
  soft-reset restore and NVS checkpoints (power loss -> paused, unknown gap)
- global alarm overlay pauses/resumes the foreground app; /api/timer
- E2 on final image (app 1654624 B): alarm/ack, pause/resume, RTC soft-reset
  continuity, 600 s countdown host-referenced 599.956 s (USB receipt timing)
- DEFERRED: LED visibility, full power-off restore, real game path,
  on-device key operation of timer/alarm pages, param persistence after power-off
- independent review: Desk/docs/19_PHASE_C_REVIEW.md
```

本审查不授权 push、PR 或公开部署。AGENTS.md 不属于交付内容。

---

## 主代理后续处理（不属于审查者原文，2026-12-06 约 23:15）

- 镜像同一性：已逐字节核对，见 `logs/c_index_equivalence_20261206.txt`。板上 app0 读回 sha256 = `78eb613c…7643`（与最终哈希相同）；与暂存区重建相比等长，仅 68 字节不同，全部是元数据（esp_app_desc 的 ELF SHA、IDF app 描述中的编译时间字符串 "21:39:42"/"22:30:21"、镜像尾部 SHA）。源码虽无 `__DATE__`，IDF 的 `esp_app_desc` 自带编译时间，所以哈希不能直接相等。
- Doc1–Doc6 已作为纯文档修改写入暂存区（00 的 C5 行、06 的 C 段、16 的 R-B-PAUSE 与新增 R-C-* 行），`PHASE_C.diff` 因此与审查时的 sha256 不同，差异仅限这些文档行和本文件、`c_index_equivalence` 日志。
- M1 未在 C/D 中修（D 已到时间盒截止，按用户规则不重开）；修法记入 `16` 的 R-C-M1。L1–L6 记入 R-C-ALARM、R-C-TEST，R-C-NVS 由 E 测量。
- 移交 D 的墙钟跳变：D 期间在 `/api/time` 改时钟时没有运行中的倒计时，未覆盖，仍属遗留。
