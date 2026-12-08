# LED L1 独立审查

日期：2026-12-08。范围：当前工作区的 L1 实现及保存证据；未参与实现，也不修改实现。遵循用户限制，未执行任何 git 操作、串口访问、设备请求或烧录。主机测试快照：`/tmp/c6r-l1/`。

## 审查进度

已核对 32 §2/§6、33 全文、18 格式样例、06 的 L1 原文和 16 的 R-LED 遗留。纯逻辑、四层合成、调暗、提醒及串口入口已阅读；主机全套正在短路径副本运行。以下结论在完成代码与证据复核后补齐。

## 结论

**可以按时间盒带遗留交接。** 未发现本包必须修复后才能交接的实现缺陷；不能写成 L1 全项通过。保留 R-LED-PERF、R-LED-MEM、R-LED-VISUAL、R-LED-TIMEBOX。没有使用 git 差异识别变更，审查范围依据 06:345 的清单、32 的入口和全仓 LED 引用搜索；不对清单之外的所有未提交文件作完整审计。

## 独立验证（E1）

执行用户指定的 rsync（排除 `.git`、`build`），在短路径运行：

```sh
OUT=/tmp/c6r-l1/hb bash /tmp/c6r-l1/Desk/test/run_host_tests.sh
```

退出码 0，全部通过。输出保存在 `/tmp/c6r-l1/review-host.log`（临时快照，未向仓库新增日志）：runtime 157、budget_tick 12002、catalog 54、float_math 2471236（最坏 1 ULP）、games 24、gesture 19、led_fx 50782、led_hal 36、pair_window 29、repo 191、timer 42、timezone 33，均零失败。L1 不要求额外 tools_test。主机桩的 show 耗时不是硬件性能证据。

## 逐条核对

- **32 L1-1 / 33 §2–3，符合。** `Desk/DeskOS/src/core/led_fx.h:4` 定义颜色、档位、8 种枚举和参数；cpp 仅依赖自身头及 string.h，全部整数。`led_fx.cpp:18–62` 每次清空 8 个输出，Marker 拒绝 slot≥8，Progress 把 frac 截到 32768；Busy 默认周期 1000，尾巴为 40%/15%；Flash 截到 1–3 次、120/120 ms、结束 false 且全灭；Alert 300/300 ms；Breathe 默认 2000、截到 600–10000，三角波不超档。中间乘法均在 uint32 范围内。`now-start_ms` 用无符号减法，可跨一次 millis 回绕；这不表示持续计时可识别完整的 2^32 ms 周期。现有回绕用例覆盖 Busy，Flash/Alert/限频回绕可补用例。
- **32 L1-2 / 33 §4，符合。** `hal/leds.h:6` 明确 APP/SYSTEM/FEEDBACK/ALERT 为 0/1/2/3，状态数组按 LED_LAYERS 分配；搜索所有设备调用，未见旧数字 ALERT 索引或三层数组遗漏。`hal/leds.cpp:27–49` Raw 操作终止持续底图，Flash 独立保存；`52–95` 从最高活动层向下选整圈、隐藏 Flash 也到期，Flash 的灭相仍占层，结束后恢复底图。底图 Off 可让出；后续反馈调用者应使用 Off 底图，不能把活动 Raw 黑帧当作自动让出。
- **限频、上限与调暗，符合。** `hal/leds.cpp:53` 无符号差值实施 20 ms 限频；`85–93` 只在最终 RGB 变化时调用 show，层或 fx 改变但 RGB 不变不会推送，读取元数据仍更新。`75–83` 所有层最终乘 led_max；仅 ALERT 跳过 dim，零分母有保护；dim/brightness>1 时饱和到 led_max，不回绕。APP Raw 同样经过此路径，无法绕过上限。该饱和处理适配现有设置允许 dim_level>brightness 的情况，未发现算术溢出。
- **32 L1-3，符合。** `ui/ui.cpp:176` 使用 Select/Focus，保留首页映射和 deliver 即时更新；`43–48` 入暗/唤醒切换比例，`189–192` 设置变化同步；`sys/timer.cpp:62–68` 仅首次 alarm_shown 安装 Alert，`106` 只维护活动位，删除每轮填灯。R-C-ALARM 仅 L3 子项可视为解决，其余问题未被本包顺带宣布解决。
- **32 L1-4，符合所测范围。** `DeskOS.ino:218–243` 输出 UI 槽位最终 RGB、层/fx、show 统计，debug 参数范围与 help 一致；`ui/ui.cpp:77` 在实体边沿进入任何 wake/swallow 分支之前撤销 debug，注入边沿不撤销。Flash 按词表播完自动让出，持续灯语保持至 off 或实体键。实体取消只有代码证据，尚无人工 E2。串口读取的是最近一次渲染帧，命令与渲染之间最多存在下一轮更新延迟，测试没有把它当成同步硬件读回。
- **任务安全和应用预算，未见本包新增竞争/绕过。** LED 状态无锁的成立条件是 loopTask 独占。所有设备 LED 调用位于 setup/loop、UI、timer 与前台应用平台；web 设置/计时通过 busPost（`sys/web.cpp:672,745`）交给 `DeskOS.ino:381–382` 处理，未见 web/netjob 直接读写 LED 状态。Lua 仍只有现有 set/fill/clear（`rt/runtime.cpp:645–661`），调用是固定的 1 或 8 次缓冲写入，无 show 或阻塞循环；Lua 指令预算/受保护调用机制仍在，新增原生渲染固定 4 层×8 槽，不提供任意应用回调。API 2 属 L3a，未提前要求本包实现。
- **32 L1-5，符合。** led_fx 测试 SOURCES 声明、四档进度、Busy 位置/尾巴、Flash 1/3 次、Alert、周期边界、零档、无效槽位及回绕均存在；HAL 额外覆盖抢占、恢复、Raw 中断、隐藏 Flash 到期、物理映射、限频与亮度。建议补 frac>32768、默认周期、Flash count 0/255 及各时间边界回绕，属于提高覆盖率，不是已发现失败。

## 保存证据复核（E2 的有限范围）

1. `Desk/logs/l1_device_ratio_20261208.txt` 明确 END 25/26，唯一 FAIL 为 show duration≤1000 µs；原始 `l1_led_serial_ratio_20261208.log` 保存层/RGB/show 读数。Marker/Progress/Busy/Flash/Alert/Breathe/off、API 1 Raw、静态 count 不增长、低三层调暗/恢复、30 s 提醒 top=alert 和亮灭交替均有具体观测。ALERT 亮相 `(90,25,0)`、灭相零，与源码一致。不能用串口读数证明实际光色、槽位方向或顺畅度。
2. `Desk/logs/l1_h3_ratio_result_20261208.txt` 为设备 11/11、主机包装检查 5/5；runtime 30 帧，heap 183760→183760，支持该次 E2 smoke，不替代长期稳定性。
3. 最终启动日志为 free=194412；`l1_memory_check_20261208.txt` 如实 FAIL。与 192204 比较为 +2208 B，绝对差超 2048 B 160 B；是更多空闲堆，不是增加了 2208 B 内存占用。缺少同条件基线，不足以单独量化 L1 内存开销；不能把它报成绝对差门槛通过，也不应人为占堆凑数。
4. 已查看 `docs/device/l1_home_ring_ratio.png`，首页为 CLOCK 圆盘布局。独立用 Pillow 比较基线 `home_ring.png` 左上 512×512 区块（基线原图 1552×1032，候选 512×512），差异 bbox 为 `(4,4,120,32)`，y≥32 完全一致，支持“只差时间行”的证据。没有用它证明其他系统页或所有首页选择均无变化。
5. 06 明确区分旧候选与最终 ratio 镜像，保存最终 app SHA、构建/烧录记录；本审查只读保存记录，未重新构建或向设备验证镜像身份。证据未高报为 E3。16 如实记录约 5 分钟墙钟超时；不以 active time 替代时间盒。

## 必须修复与其余建议

**必须修复：无。** 以下可以随包交接，但不得改写成全部验收通过：

- **性能遗留**：`Desk/DeskOS/src/hal/leds.cpp:90`，变化帧执行硬件 show 时，最终记录最大 2573 µs，超过 1000 µs。计划明确要求登记 R-LED-PERF、不在 L1 硬优化；后包必须保留游戏性能对照。
- **内存可比性**：`Desk/docs/06_EVIDENCE.md:330`，启动自由堆的绝对差不满足原门槛；后续同设置、同应用/启动条件采基线，区分新增占用与更多空闲堆。本轮保留原 FAIL。
- **人工验收**：`Desk/DeskOS/src/ui/ui.cpp:77`，实体键撤销（含暗屏首键）代码路径正确，但尚未人工操作；按 24 自控步骤验颜色、槽位和流畅度，不把注入测试替代实体证据。
- **设计内部冲突**：`Desk/docs/33_LED_LANGUAGE.md:13` 要求每秒不超过 3 次闪烁，但 §3 明定 Flash 120/120 ms（连续周期约 4.17 次/秒，n≤3）。实现遵循明确时序，不能由实现者擅改；建议设计负责人澄清“每秒”按事件计数还是周期速率，并同步词表。此为设计歧义，不列为 L1 实现阻断。
- 32 §6 交接表尚未登记，属于审查后交接人的动作。本审查不执行 hash-object 或修改该表，也不授权发布。


## 复核（2026-12-08）

**最终结论：可以交接。** 此结论限于原审查允许的“带遗留交接”，不等于 L1 全项验收通过。

本轮按用户要求只复核“必须修复”项。原文明确“必须修复：无”，因此没有逐项修复对象或未关闭的阻断项；32 §6 的 L1 行、06 的审查后记录、16 的新增遗留均与此一致。性能、内存可比性、实体目测、时间盒、设计歧义及额外边界覆盖仍作为 R-LED-* 遗留保留，不将建议升级为本次阻断，也不改写原设备 FAIL。

在新的短路径副本 `/tmp/c6l1v.tISvlT/`（rsync 排除 `.git`、`build`）重新运行：

```sh
OUT=/tmp/c6l1v.tISvlT/hb bash /tmp/c6l1v.tISvlT/Desk/test/run_host_tests.sh
```

退出码 0，`host tests: all passed`。runtime 157、budget_tick 12002、catalog 54、float_math 2471236（最坏1 ULP）、games 24、gesture 19、led_fx 50782、led_hal 36、pair_window 29、repo 191、timer 42、timezone 33，全部零失败。新日志仅保存在副本 `/tmp/c6l1v.tISvlT/recheck-host.log`，未覆盖原证据或向仓库新增日志。这是本轮实际运行的 E1，不是设备重测。

本轮未访问设备、未执行任何 git 操作；仓库只追加本审查文件，未更新32的blob登记。本轮由此前参与实现/交接的同一会话执行，属于受限复核与主机复跑，不构成另一位独立审查者的新实现审计；原独立审查结论保持其原有证据边界。
