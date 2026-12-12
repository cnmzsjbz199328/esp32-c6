# LED L2a 独立审查

日期：2026-12-08。仅审查 32 §3 / 33 §5 的 L2a 范围，未参与实现；未访问设备、串口或设备网络，未执行任何 git 操作，只修改本文。主机测试使用新短路径副本，结果与最终结论待补。

## 审查进度

已阅读 Screen 接口、长按输入/反馈、屏幕浮层、系统灯选择、Timer::total 与计时页灯语，以及 L1 层合成契约。设备脚本 r3 与 API 全套由实现者顺序运行，等待保存证据补齐。

## 首轮结论

**交接前必须修复。** 下列 M1 是新增接口与明确设计不符的可复现场景；主机既有用例全部通过不能覆盖它。实现者已同意修复，最终结论待修复后复核。

## 独立验证（首候选 E1）

新短路径副本 `/tmp/c6r2a.opj7b5/` 排除 `.git`、`build`。运行：

```sh
OUT=/tmp/c6r2a.opj7b5/hb bash /tmp/c6r2a.opj7b5/Desk/test/run_host_tests.sh
```

退出码0，`review-host.log` 保存输出。runtime157、budget_tick12002、catalog54、float_math2471236（最坏1 ULP）、games24、gesture19、led_fx50782、led_hal36、pair_window29、repo191、timer48、timezone33，全部零失败。这是首候选 E1，不代表修复后的模型或设备已验证。

## 必须修复

**M1：`Timer::total()` 读取当前配置，未保存当前阶段总时长。** 首候选 `Desk/DeskOS/src/core/timer.h:23` 直接返回 `duration()`，而 `sys/timer.cpp:99` 的设置变化会更新 config，当前 deadline/paused remaining 不变。`ui/timer_screen.cpp:25–29` 因此使用了改变后的分母。

纯主机探针 `/tmp/c6r2a.opj7b5/total_probe.cpp`（未改仓库实现）实测：

```text
running before config: total=10000000 left=8000000
running after config: total=100000000 left=8000000
paused after config: total=5000000 left=8000000
```

重现步骤：以10秒启动，2秒后把 countdown_s 改100；remaining仍8秒，灯进度从80%跳到8%。暂停后改成5秒，分母5秒小于剩余8秒，计时页又被截成满圈。这违背32 §3“当前阶段的总时长”和33 §5“剩余/总时长”，也会让暂停进度随手机设置跳变。应在阶段开始/切换时保存总时长，暂停/继续保留，后续设置仅影响下次/下阶段；补配置变化、暂停/继续及恢复用例。若快照格式扩展，应明确旧设备持久化记录的兼容处理，避免本包引入计时状态丢失。

## 其余逐项核对（首候选）

- `ui/ui.h:36` 新增 Screen::ledFx 默认false；`ui.cpp:195–205` 先读屏幕灯语，false才回 marker；`327` 每轮系统页更新。首页映射与 deliver 即时更新保留，未见提前实施 L2b 安装状态或 L3 Lua API。
- `ui.cpp:135–147` 直接用 Gesture::heldFor，200ms后开始，以600ms/1000ms为结束点；前台应用或栈深>1才启用，只读B手势，因此根页B和按住A均无反馈。提前释放/吞掉手势后置 Off 让出，不把 Raw 黑帧当作让出。
- `ui.cpp:55–59` 在B长按触发前设置 Off 底图并 Flash×1，pop()/swallow() 后不会被 s_hold_progress 清掉；返回沿用现有一层pop语义，不把所有子页面都改成直接回根。
- `ui.cpp:150–162` led_max>0时只画顶部2px细条；led_max=0保留12px背景、文字与旧进度。原屏幕最小提示250ms起步，而灯环200ms起步；计划没有要求二者必须同刻起步。未发现本包新增跨任务直接灯状态访问；依旧loop任务独占。
- TimerScreen 的 Running/Paused 选 Progress，使用 Accent 和 Focus/Dim；Idle false回slot1。该选形/档位符合；分母问题单列M1。
- 新 U4 的同层 Flash 起点间隔规则明确由 L2b统一加入HAL，本轮不把尚未实施的后包内容作为L2a阻断。

## 保存设备证据（待最终候选补齐）

首候选 `logs/l2a_device_r3_20261208.txt` END23/23：包含首页7步映射循环、根页无反馈、系统/应用部分长按、提前释放恢复、系统确认Flash、时钟长按回首页、列表跟随、计时运行递减/暂停Dim/取消marker及最终idle/home。原始串口为 `logs/led_l2a_r3_20261208.log`。仅接受所测软件注入 E2，不证明实体按键手感或光色。

已查看 `docs/device/l2a_r3_20261208_app_hold.png`：顶部两像素金条，没有系统的“HOLD B TO EXIT”字样；游戏ready页本身仍有“HOLD B: EXIT”，那是游戏内容，不是系统浮层。截图不证明 led_max=0 回退路径，该路径当前为代码证据。

r1 13/23与r2 22/23失败记录应保留。r1运行时API测试曾并发操作设备，不能据此认定LED功能失败；r2的提前B松手按原语义进入Clock的Settings，随后一次长按只回Clock，并非首页，脚本前置条件需要重新归位。r3已修正脚本前置条件。API全套及修复候选设备证据待实现者补齐。

## M1 代码修复复核与独立主机复跑

实现者已将当前阶段总时长存为 `Timer::total_`，仅 select、Idle start、ack切阶段时捕获；暂停/继续不重置。Snapshot 新增 total_us，恢复新快照使用原总时长，避免设置改变分母。新 `core/timer_record.h` 保留旧字段序列checksum并提供LegacyRecord迁移，新magic `0x54494d33`；`sys/timer.cpp` 对RTC和按长度读取的NVS记录均有旧格式回退。旧记录没有原始总时长，只能以 `max(remaining, 当前配置duration)` 构造安全分母；这是旧格式信息不足的限制，不伪称能精确恢复旧百分比。新Record/Snapshot均保持trivial、无字段默认初始化，RTC启动不会因新增构造器覆盖保留字节。

在全新副本 `/tmp/c6r2af.PKkIG6/` 复跑全套：

```sh
OUT=/tmp/c6r2af.PKkIG6/hb bash /tmp/c6r2af.PKkIG6/Desk/test/run_host_tests.sh
```

退出码0，日志 `/tmp/c6r2af.PKkIG6/review-host.log`，全部通过；timer由48增至70 checks，其余计数与首轮相同。新增用例实际覆盖running时改配置、paused时改配置、恢复/继续保留总时长、阶段结束使用新配置、旧snapshot分母重建、total<remaining拒绝、固定旧checksum样本迁移/损坏拒绝和RTC类型trivial断言。M1的主机复现场景已由断言覆盖并消除；最终设备证据与文档待补齐后再落最终交接结论。

## 最终候选设备证据补核对

最终候选 app SHA256（实现者构建/烧录日志）`4bae1368b5e15b695f207f89d98ff1f9acf2964c22dc408b55e3a58a5cbe8287`。已用逐文件 cmp 确认修复复跑副本中的 timer.h、timer_record.h、sys/timer.cpp、ui.cpp、timer_screen.cpp 与 timer_test.cpp 均与实现者声明稳定的最终源一致。

`logs/l2a_device_final_20261208.txt` END26/26，原始 `logs/led_l2a_final_20261208.log`：增加了LED上限0时全黑检查；暂停后修改countdown配置的LED RGB逐颗不变；经软件复位后同一暂停进度RGB仍不变。后两项直接覆盖M1设备表现，属于保存证据的E2，不由本审查者访问设备重跑。

已查看最终 `docs/device/l2a_final_20261208_app_hold.png` 与 `_app_hold_led_off.png`：前者仅顶部两像素金色进度，无系统退出文字；后者有“HOLD B TO EXIT”与完整屏幕进度，支持LED关闭时的回退。游戏ready内容中的“HOLD B: EXIT”仍在，未误认为系统浮层。

最终API全套与06证据汇总尚待实现者完成；此处不预报其结果。

## 最终复核结论

**可以按时间盒带遗留交接。** 首轮唯一必须修复项M1已修复并通过独立主机复跑及保存的设备针对性证据核对；没有尚未关闭的L2a实现阻断项。本节取代首轮“交接前必须修复”的当前结论，首轮记录保留作为历史。

M1关闭依据：最终 `core/timer.h:24,31,39,56,61–68` 将当前总时长冻结、传入快照并恢复；`core/timer_record.h` 与 `sys/timer.cpp` 保留旧记录兼容校验路径；独立短路径全套主机退出0、timer70/70。最终 `l2a_device_final_20261208.txt` 26/26，包含paused修改设置与软复位后RGB百分比不变。`l2a_api_final_20261208.txt` 66/66，uptime19→182，reset原因一致；对应原始串口为 `l2a_api_final_serial_20261208.log`。本审查仅阅读这些E2保存证据，没有设备操作。

已核对00的L2a矩阵/变更、06新增候选SHA与完整测试/原失败记录、16的旧记录百分比限制、24的用户自控步骤。06对最终候选与旧候选、软件注入与人工视觉、首轮13/23和r2 22/23失败均有明确区分，没有把缺失或失败写成通过。

交接继续保留：R-LED-PERF及原L1数值门槛的历史FAIL；R-LED-VISUAL实体颜色/流畅度/暗屏首键；R-LED-TIMER-LEGACY（旧格式缺少total无法还原精确旧百分比）。新快照准确保留total的E1/E2成立，不扩大为所有断电/任意旧记录的E3保证。Flash跨组冷却按32 §7 U4由下一包L2b统一实现，不在本包提前改设计或硬优化驱动。

实现者可按32 §6登记本包最终文件/blob、固件 `4bae1368b5e15b695f207f89d98ff1f9acf2964c22dc408b55e3a58a5cbe8287`、本节审查结论和遗留。登记、git对象写入及发布不属于本审查者操作；本轮仓库仅修改本审查文件。
