# 阶段 D 独立时间盒审查（时钟与手机配置）

日期：2026-12-06。审查快照：`/private/tmp/claude-501/-Users-tangjiang-My-project-esp32-c6/62030c50-1cbd-4b18-9164-898ec0c83889/scratchpad/d-review/`（工作区导出，含未提交的 C 与 D；`PHASE_D.diff` 是 D 相对 C 候选的 31 个文件）。本审查只读该快照：查看了源码、文档、日志和截图 `d_clock.png`，运行了现有主机测试，并在快照根目录编译运行了一个只读探针。没有访问原仓库、串口、192.168.0.104 或 c6desk.local，没有烧录，也没有做任何 git 操作。阶段 C 的内容另有审查者，本文不重复审查。

**结论：可以按时间盒带遗留提交。** 代码里没有发现必须先修改才能保存的缺陷。恢复出厂两段式流程的顺序、意图清除、认证和启动顺序，按代码阅读都没有问题，但真机执行仍为零。D2 的真机 29/29 和 D7 的锁定/401 部分证据成立。D1、D3、D4、D5 以及 D6 的真机部分，文档都如实写成 DEFERRED。下文 L1 列出五处文档表述，它们比实际证据说得更精确，或引用了错误的文件。这些只是文字修改，建议放在同一个提交里改正，不需要再审。不改也不阻塞时间盒提交，但 H 阶段汇总时不得引用原表述。

## 独立验证

- 主机测试：`OUT=<快照根>/host-build bash Desk/test/run_host_tests.sh` 全部通过。结果为 rt 157、budget_tick 12002、float_math 2471236（最坏 1 ULP）、gesture 19、pair_window 29、repo 191、timer 42、timezone 33，零失败。输出在快照根目录的 `host-tests.log`。这些都是 E1，不能替代设备证据。
- 时区校验探针 `review_tz_probe.cpp`（输出在 `review_tz_probe.log`，使用 UBSan）：
  - `Desk/web/index.html` 中 `const TZ=` 的 22 个非空预设，经脚本提取并与探针清单逐项比对一致，**全部被 `validPosixTz` 接受，没有误拒**。
  - tzdata 中常见的另外 18 个串里，只有 `PST8PDT`（不带规则）被拒绝，这是有意的设计。
  - 63 字符接受、64 字符拒绝，与 `Settings::tz[64]` 一致。
  - 把字符串放在页尾、紧跟一个 `PROT_NONE` 保护页做越界测试：714 个前缀截断串加 200 万个随机串，均未触发访问错误。逐行阅读也确认 `name/offset/rule` 在遇到 NUL 时立即返回，`number()` 一超过上限就返回，不会溢出。
- 时间与文件一致性：
  - 所有 D 固件源码的最后修改时间（最晚 21:57:43）和 `web_page.h`（22:31:41）都早于 `d_build`（22:33:07），烧录的 app 大小 1663408 B 与构建一致，因此烧录镜像与本快照源码可对应（依据是 mtime 和大小，属于 E1）。
  - `d_tz_api_test.py` 的 mtime 是 22:37:27，早于 run2，说明 run2 和 run3 用的是同一版脚本。
  - `d_pair_result` 写于 22:59:33，耗时 1246.6 s，倒推 D7 在 22:38:47 开始。`16` 中“实际收尾约 23:00”与此一致。
  - 用 Python 计算：2027-04-03T16:30Z ±120 s = 1806769680/1806769920，2027-10-02T16:30Z ±120 s = 1822494480/1822494720，与 run2/run3 串口的 `[TIME] set from phone` 完全一致。
- 秘密扫描：按 32 位十六进制的格式扫描 `Desk/logs/*` 中可能的令牌，只命中 `a_auto_sdkconfig` 里的 OpenThread/测试默认常量，D 日志中没有类似令牌的串。这只是按格式的启发式扫描（E1），不是拿真实令牌比对。
- 截图 `docs/device/d_clock.png` 已查看：标题 CLOCK，22:38，Sun 06 Dec，第三行 `09 SEC  phone`，时区 Australia/Adelaide，页脚 `A TIMER  B SETTINGS`。与 06 描述一致，来源显示为 phone，也与 run3 之后的状态一致。

## 逐项 D1–D8

- **D1 真实手机 SoftAP 配网：DEFERRED(用户/真实手机)，表述如实。** D 阶段没有任何配网证据，A4 当时也是电脑加 USB 配网。
- **D2 SNTP/时区/DST：E2 成立，但有一处引用错误。**
  - 支持部分：
    - run3 29/29。7 个时区当前时刻的偏移和 DST 标志与 zoneinfo 一致（比较精确到分钟加偏移）。
    - Adelaide 2027 年 DST 结束和开始两侧 ±120 s 的结果均正确，串口记录的 epoch 与边沿 ±120 s 完全吻合。
    - 4 个非法 TZ 返回 400，拒绝后 tz 不变。
  - 引用错误：SNTP 的证据**不在** run3。run3 第 1 行是 `source=phone`，因为前两轮的 `/api/time` 已把来源改为 phone。SNTP 的真机证据是 run1 第 1–2 行：`source=ntp last_sync=1796558605`，比启动日志的 kept 1796558600 晚约 5 s，偏差 −0.69 s。00_PLAN.md:243 把“SNTP 来源 ntp”挂在 run3 下，应改为引用 run1。
  - 覆盖范围：北半球规则（London、New York）只验证了 12 月的标准时，转换边沿没有在真机上测。
  - run1 和 run2 的解释与日志基本吻合，见 L1-c。
- **D3：DEFERRED(timebox)，表述如实。** 没有 `d_settings_*` 日志，脚本已写好但没有运行，属于 E0。抽查脚本：`NEW` 的键与 `settingsJson` 输出的键一致，越界值与 `INT_FIELD` 的范围一致，有 `finally` 恢复原值，H 可以直接运行。另外 run1 串口中有一条附带观察 `[UI] idle, dimmed: backlight 15%`，说明默认空闲调暗在真机上生效，但这不是通过手机设置得到的，不改变 D3 状态。
- **D4/D5：DEFERRED(用户)，表述如实。** 两项都在 R-D-NET 中有后续动作（H 合并用户步骤）。
- **D6：恢复出厂“E1”只是编译级。** 没有主机测试覆盖两段式逻辑，RESET FAILED 页也从未在设备上渲染过，失败分支只是 E0（代码阅读）。按代码阅读的结论：
  - 启动顺序正确：`settingsBegin()`（DeskOS.ino:305）在 `nvsGetU32("reset_pending")`（:317）之前创建递归锁。
  - 先格式化、后清 NVS：`fsFormat` 失败时不会清 NVS，意图保留并进入 RESET FAILED，此时 Wi-Fi、HTTP、计时器都关闭。NVS 清除失败时 appfs 已被清空，意图仍保留，下次重试是幂等的。格式化中途掉电时意图仍在，下次重试。
  - 成功时 `p.clear()` 清掉整个 `desk` 命名空间。全部 NVS 用户（tokens、wssid/wpass、appass、settings、timer、crashes、bi_removed、reset_pending）都在这个命名空间里，所以意图被清除，没有漏清。
  - `WiFi.persistent(false)` 表示驱动不会另存凭据。RTC 中的计时保留通过 `timerInvalidateRetention()` 作废。
  - `/api/factory_reset` 经过 `REQUIRE_AUTH` 校验 `X-Desk-Token` 头，不是 cookie，因此没有 CSRF 面。手机页有两次确认。路由表 21 项，小于 `max_uri_handlers` 40。
  - `fsFormat` 先 `begin(false,…,"appfs")` 再格式化，可确保 Arduino `LittleFS.format()` 使用 appfs 标签。旧实现若在挂载前调用，会用默认 "spiffs" 标签。
  - **行名中的“配网失败恢复”在 D 阶段没有任何证据**，状态列写“E1”容易被理解为整行都是 E1，见 L1-e。
- **D7：锁定与 401 是 E2；解锁和过期只观察到最终状态。**
  - 无令牌、错令牌、无令牌上传均为 401。`/api/info` 公开且 `authorized=false`。没有窗口时返回 410。
  - 第 1–4 次错码返回 403，第 5 次返回 429 locked，锁定中再提交错码或调用 start 都返回 429。
  - 日志共 **13 条 PASS**，文档写成 12/12。
  - 1067 s 时间戳：`time.sleep(62)` 之后打印的是墙钟时间。urlopen 的超时是 30 s，挂住的请求只会抛异常，不会在 1000 s 后返回 200，所以拉长只能发生在 sleep 内部，这与主机休眠的解释一致。但没有 pmset 记录或设备 uptime 佐证。
  - **第二段等待也被拉长**：计划 122 s，实际 1067.1→1246.6，约 179.5 s。文档写“120 s 后过期”，没有提到这一点。
  - 脚本没有记录设备 uptime。如果设备在这约 1000 s 内重启过，“解锁”和“过期”两项同样会 PASS，因为状态都在内存里，所以这两项不能排除设备重启这一混淆因素。
  - “只证明 ≥60 s 后解锁”的说法有歧义。准确说法是：0.3 s 时已经锁定，1067 s 时已经解锁，锁定时长的上下界都没有在真机上取样。精确的 60 s 和 120 s 只由主机 `pair_window_test`（79999 时锁定、80000 时解锁，200000 时窗口失效）以 E1 覆盖。
- **D8：E2 部分，表述基本如实。**
  - status 和 settings 都用真实令牌比对过，不含令牌。settings 没有含 "pass" 的键名，但这是按键名检查，不是检查值。
  - 日志扫描在 22:37:55 执行，之后生成的 `d_pair_result` 等文件不在其范围内，本审查用格式扫描补查，未见类似令牌的串。
  - Wi-Fi 密码明文没有扫描，文档已如实说明，但缺少明确的后续动作，建议写明“H 由用户在本机运行扫描、经 stdin 输入密码、不落盘”。

## 缺陷（按严重程度）

没有提交前必须修改代码的项。

**中（不阻塞，写入 R-D-RESET 或 H 测试计划）**

- **M1 RESET FAILED 没有取消路径**（`Desk/DeskOS/DeskOS.ino:317-323,339-343`，`src/ui/clock_screen.cpp:10-21`）。场景：appfs 损坏或闪存故障导致 `fsFormat()` 或 `repoInitDirs` 持续失败。之后每次启动都会重试格式化，Wi-Fi、HTTP、计时器都关闭，页面上只有 A RETRY，设备端和网页都无法撤销 `reset_pending`，只能 USB 全擦除。正常路径不受影响，D6 真机本来也是 DEFERRED，所以不阻塞。建议在 R-D-RESET 中补上这一点，后续再增加撤销手段（例如 B 长按两次清除意图、串口命令，或限制重试次数）。
- **M2 D7 的解锁和过期缺少设备连续性证明**（`Desk/test/d_pair_api_test.py:44-50`）。场景见上文 D7。建议 H 重跑：用 `caffeinate -i` 防止主机休眠；前后各读一次 `/api/status` 的 `uptime_s` 确认单调；在约 55 s（应为 429）和约 65 s（应为 200）各取样；在新窗口约 115 s（应为 403）和约 125 s（应为 410）各取样。

**低**

- **L1 文档表述（建议同一提交修正，纯文字）**
  - a) `Desk/docs/00_PLAN.md:243`：“SNTP 来源 ntp”改为引用 `d_tz_result_run1_20261206.txt` 第 1–2 行，并注明 run3 的来源是 phone。
  - b) `00_PLAN.md:248`、`06_EVIDENCE.md:197`：12/12 改为 13/13；“120 s 后过期”改为“约 179 s 时已过期（第二段等待也被拉长）”；“≥60 s 后解锁”改为“0.3 s 时已锁定，1067 s 时已解除，时长上下界未在真机取样，没有设备 uptime 连续性”。建议状态写成“E2（401/锁定）；解锁/过期时长 E1”。
  - c) `06_EVIDENCE.md:195`：run2 已经改用 IP 并采用 ±120 s（脚本 mtime 22:37:27 早于 run2，run2 串口的 epoch 就是 ±120 s），它唯一的失败来自 run1 恢复时钟留下的 −5.17 s，不是“改用 IP 之后才到 run3”。run1 出自更早、未保存的脚本版本（±5 s，恢复检查不打印 delta）。run1 串口日志里没有 `[TIME] set from phone`，无法佐证 run1。“55 ms/请求”没有保存的证据。mDNS 约 5 s 的解释与 run1 的时间戳吻合：每个时区约 10 s 对应两次请求，“−5 s”样本正好落在边沿。
  - d) `06_EVIDENCE.md:196`：“B 长按回到 launcher”没有保存的日志或截图，应注明为未存证的观察，或者删去。
  - e) `00_PLAN.md:247`：注明“E1 仅为编译；失败分支与 RESET FAILED 页为 E0”，并补写“配网失败恢复：无 D 证据，DEFERRED(用户，同 D4)”。
- **L2 错误信息被截断**（`Desk/DeskOS/src/sys/web.cpp:541,564`）：49 字符的提示写入 `char bad[48]`，手机端会看到 “…explicit DST rul”。可以缩短文字或把缓冲区扩到 64。
- **L3 校验规则比 newlib 宽**（`Desk/DeskOS/src/core/timezone.h:14-22,38`）。审查者依据 newlib `tzset_r.c` 中 `%10[...]` 的解析方式判断，没有在设备上验证：
  - 不加引号的名称没有长度上限，超过 10 字符的名称会通过校验，但 newlib 解析失败后会**保留旧规则**，而 status 显示的是新字符串。
  - 规则时间允许带符号、最大 167 h，这是 POSIX.1-2024 的扩展，newlib 是否支持未验证。
  - 只有 Custom 手填才会触发，预设都不受影响。建议名称限制为 ≤10 字符；规则时间在真机验证前限制为 0–24 h、不带符号；在主机测试中加入 ≥64 字符和长名称的用例。
- **L4 意图清除依赖整个命名空间的 clear**（`Desk/DeskOS/src/sys/settings.cpp:73-81`）。`nvs_erase_all` 删除各键的顺序没有保证。如果在中途掉电，可能已删除 `reset_pending` 而 Wi-Fi 或令牌还在，留下不完整的重置且不会重试。建议先清除其他键，最后显式删除 `reset_pending`，并打日志。
- **L5**（`DeskOS.ino:214`）：NVS 写入意图失败时，手机已经收到 202 “Restarting…”，设备只弹出 toast，手机端误以为正在重置。
- **L6**：启动时格式化 2.9 MB appfs，期间只显示启动画面，耗时和看门狗行为都没有测过，应纳入 D6 的 E2 测试项。

**信息**

- I1：恢复出厂是逻辑擦除（LittleFS 格式化加 NVS erase_all），闪存上可能还残留旧数据，不是安全擦除。如果设备要转手，需要 USB 全擦除，建议写进 R-D-RESET 的说明。
- I2：`clockApplyTz`（setenv/tzset）在 HTTP 任务中执行，而 loop 任务每秒调用 `localtime_r`（时钟页、状态栏），存在竞态。这在 D 之前就有，D 只是增加了读取方。建议改为在 loop 收到 SettingsChanged 时再应用 TZ。
- I3：`d_flash_result` 记录的是 merged.bin 的哈希，实际写入的是 app.bin，两者只能靠大小和 mtime 关联。下次请记录 app.bin 的 sha256。
- I4：§6 D 要求“触控 ≥44 px”，但没有对应的矩阵行和 D 证据。CSS 中有 3 处 `min-height:44px`，留给 H 用真实手机验证。

## 移交与建议提交信息

移交 H 的内容：D1/D4/D5 和 D6 真机（需要用户在场，并提供 Wi-Fi 密码重新配网）；运行 D3 脚本；按 M2 的方法重跑 D7；D8 的密码明文扫描；北半球 DST 边沿；M1、L3、L4 的处理决定。D6 真机验收至少应确认以下几点：
- 串口出现 `[SYS] factory reset complete`。
- 进入 ApOnly，AP 密码是新的，应用只剩内置应用，tz 为 UTC0，计时器为 idle，旧令牌返回 401。
- **再重启一次不会再次格式化**，以证明意图已清除。
- 记录格式化耗时，确认没有看门狗复位。

先提交 C（已暂存），再提交 D。D 的范围是 `PHASE_D.diff` 中的 31 个文件，其中 `MM` 文件要包含未暂存的 D 部分。`AGENTS.md`、`host-build/`、本审查的探针文件不属于交付内容。建议的提交信息：

`feat(desk): phase D clock + tz/DST + factory reset (D2/D7 E2, D6 E1 compile-only, D8 partial; D1/D3/D4/D5/D6-device deferred)`

不要写 “all accepted”。本审查只允许按时间盒推进到下一阶段，不授权 push、PR 或公开部署。

---

## 主代理后续处理（不属于审查者原文，2026-12-06 约 23:20）

- L1 a–e 已在同一提交中修正：00 §7 D2/D6/D7 行、06"阶段 D 候选"的 D2/截屏/D7 段。
- M1、L4、L5、L6、I1 并入 `16` 的 R-D-RESET；L2、L3、I2 与北半球 DST 记为 R-D-TZ；M2、D8 密码扫描、I3、I4 记为 R-D-TEST。按用户时间盒规则，D 期间不再改代码。
- 提交范围：只含 D 文件与文档中 D 部分。工作区里同时存在 E（游戏、gen_builtin、games_test 等）与 F（appsvc 恢复内置、store_screen）的未提交改动，未纳入本提交。
