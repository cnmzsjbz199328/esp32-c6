# 06 · 证据记录（按阶段）

每条记录：日期、固件/提交、结果、命令、日志路径、关键摘录。日志在 `Desk/logs/`（随提交保存，已扫描不含 Wi-Fi 密码、AP 密码、令牌、配对码）。证据等级见 `00_PLAN.md`。

## 阶段 A（2026-12-06，固件 0.1.0，分支 `feat/miniapp-platform`）

### 环境

| 项 | 值 |
|---|---|
| 板子 | ESP32-C6FH8，8 MB Flash，端口 `/dev/cu.usbmodem21201` |
| 首次烧录前备份 | `build/backup/flash_before_desk_20261206.bin`（板上原为 SelfTest，8 MB，SHA-256 `b9bf47cc6f434859c4ed1a735028816b66af9096cfe1c3c9044341f2b5fa6cbf`；gitignored，未提交）。更早的 hub 固件备份 `flash_before_selftest_20261206.bin` 未动 |
| 构建 | `bash Desk/tools/build.sh`：程序 1 524 544 B（单个 OTA 槽的 58 %），全局变量 59 076 B，Chip ID 13，本项目源码 `--warnings all` 零警告 |
| 烧录 | 首次 `FULL=1`（整片 8 MB，NVS 与 appfs 清空）；之后 `bash Desk/tools/flash.sh`（只写 bootloader/分区表/otadata/app0，保留 NVS 与已安装应用） |
| 网络 | 板子 STA 连 `Laban`，IP 192.168.0.104；Mac 192.168.0.105 同网段 |

### A1 Lua 引入（E1）

- `lua-5.4.9.tar.gz`，SHA-256 `2335b6c582a52654f94612bf10d2f4672805d05329aa6568b1d8cd9e5c6fb8e6`，与 lua.org 下载页公布值一致；MIT 许可，版权声明在 `DeskOS/src/lua/LICENSE_LUA.txt`。
- 不编译：`lua.c luac.c linit.c liolib.c loslib.c loadlib.c ldblib.c`。
- 改动（全部标 `DeskOS`）：`luaconf.h` 开 `LUA_32BITS`；本地配置区定义 `LUAI_MAXCCALLS 24`、`MAXCCALLS 64`、`LUA_MAXMATCHSTEPS 500000`、`LUA_MAXFINDWORK 16M`；`lstrlib.c` 模式匹配步数计数（`gmatch` 每次迭代清零）和普通查找工作量上限。

### A2 运行时主机测试（E1）

`bash Desk/test/run_host_tests.sh` → `rt_test: 129 checks, 0 failed`、`gesture_test: 19 checks, 0 failed`、`repo_test: 191 checks, 0 failed`（UBSan，硬超时）。覆盖：语法错误、运行时错误（带行号）、非字符串错误对象、`update`/`init`/顶层死循环、`pcall` 与 `xpcall` 吞错死循环、内存耗尽（含 `pcall` 吞 OOM 循环）、`string.rep` 超大、模式匹配炸弹、普通查找炸弹、300 层括号嵌套、深递归、坐标越界、字节码拒绝、`__gc` 被拒、`__close` 死循环被终止、API 2 拒绝、入口缺失、140 KB 脚本拒绝、沙箱（`io/os/debug/load/dofile/package/string.dump/coroutine` 不存在，`require` 只能读本应用）、LED 能力开关、按键事件、存档配额与转义、失败后存档仍保存、`on_exit` 死循环 600 ms 内结束、系统堆保底、`sys.exit`、日志限速、R565 图片、暂停/恢复。

主机测试中途发现并修复：**`__gc` 终结器运行时 Lua 关闭调试钩子**（`lgc.c` GCTM 设 `allowhook = 0`），死循环的 `__gc` 无法被预算终止 → 沙箱版 `setmetatable` 拒绝带 `__gc` 的元表。

其他 E1：`~/.venvs/esp32-c6/bin/python Desk/test/tools_test.py`（3 项：Python 打包的应用能被设备安装代码接受，6 种坏包两边都拒绝）；`node Desk/test/page_pack_test.js <out>`（手机页的纯 JS SHA-256 与 Node crypto 在 9 种长度上一致，生成的包通过 `mapk.py verify` 与设备安装代码）。

### A3 真机资源测量（E2）

| 场景 | 结果 | 证据 |
|---|---|---|
| 计数器类应用 | 30 FPS；update 0.07 ms、draw 1.6 ms、flush 9.3 ms；Lua 堆 15.4 KB / 32 KB | `logs/a6_upload_measure_20261206_163055.log` |
| 模拟最重游戏帧（`test/fixtures/apps/bench`：64 列地形每列 7 次三角函数、18 物体、20 粒子、HUD） | 29.9 FPS；update 2.1 ms、draw 20.5 ms、flush 9.3 ms；Lua 堆 24 KB | `logs/a3_bench_upload_20261206_163229.log` |
| 启动一个应用 | 新建 VM + 加载 + init 19–35 ms；系统空闲堆下降约 20 KB，退出后回到原值（224 588 → 204 836 → 224 580） | `logs/a_api_test_20261206_162717.log` 的 `[RT] start/stop` |
| C 栈（loop 任务 32 KB） | 纯 Lua 递归 200 层只用约 1 KB；解析嵌套约 125 B/层；`pcall` 约 700 B/层；`gsub` 回调约 900 B/层。上限 24 时最坏（gsub 200 层请求）仍剩 8.8 KB，所有超限都变成应用错误，无重启 | `logs/a_stack_probe3_20261206_165510.log`（之前两轮：`a_stack_probe_*`、`a_stack_probe2_*`） |

### A4 上传闭环（E2；**电脑浏览器，非真实手机**）

用户要求用电脑代替手机操作网页（2026-12-06）。Mac 只有 Wi-Fi 一条上网通道，不能去连板子热点，所以配网改走 USB：`Desk/tools/devtool.py wifi --ssid Laban`（用户在对话里给出密码，经 stdin 直接写串口，不写文件/日志），板子日志 `[NET] connected, ip 192.168.0.104 rssi -53`。随后在 Mac 的 Chrome 里打开 `http://192.168.0.104/`：

1. 点 "Show code on device" → 设备显示 6 位码（串口截屏读取）→ 输入 → 配对成功，进入 Apps 页。
2. "New app" → 计数器模板，把标题改成 "WEB APP" → "Build & install"：浏览器内打包 1053 B，`[STORE] install my.counter 1.0.0: OK (1053 B, 258 ms)`，`[RT] start my.counter 1.0.0: ok init=26348 us`，页面提示 "Installed and opened on the device"。
3. 两次 A 单击（按键 API，与实体键同一路径）→ 屏幕显示 "WEB APP / 2"（`docs/device/a4_web_built_app.png`）。
4. B 长按 → 回到启动器；Apps 页 "Uninstall" → 页内对话框 "Delete data" → 列表消失，存储回到 88.0 KB。
5. 同一页面 Settings 自动识别 `Australia/Adelaide`，保存后设备时钟 16:44 与 Mac（ACDT）一致。

日志 `logs/a4_browser_upload_20261206_164308.log`。**仍缺：真实手机上的同一流程（A4 的"手机"部分、D1 的 SoftAP 配网），保留为待验。**

### A5 负面测试（E2）

`DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/test/api_test.py` → `END passed=56 expected=56`（`logs/a_final_api_result_20261206_164546.txt`，同时串口 `logs/a_final_api_serial_20261206_164540.log`：0 个复位/崩溃特征）。无串口读取方时同样 56/56（`logs/a_api_test_noserial_20261206_163953.txt`）。

| 类别 | 结果（设备未重启，回到错误页，B 可离开） |
|---|---|
| 语法错误 | `syntax: main.lua:2: ')' expected near 'this'`，0.4 s |
| 运行时异常 | `runtime: main.lua:4: attempt to index a nil value (local 't')` |
| 死循环 / pcall 吞错死循环 | `timeout: killed: update exceeded its 250 ms time budget`，0.5 s |
| 内存耗尽 / 1e8 字节字符串 | `memory: not enough memory` |
| 模式匹配炸弹 | `pattern too complex (step limit)` |
| 超大输入 | 300 KB 上传 413（不读包体）；8000 B 清单 400 `bad_header`；垃圾 400；坏校验 400 `checksum`；非法路径 400 `bad_manifest`；中途断开的上传不留下任何东西 |
| 不支持的 API 版本 | 400 `incompatible_api`：`needs API 2, this device supports API 1` |
| 授权 | 无令牌 / 错令牌 401；未开配对窗口时 `/api/pair` 被拒 |
| 合法但重的应用（150 ms/帧） | 继续运行（6 FPS），B 长按能退出 |

### A6 联网 + 上传 + 运行同时（E2）

`Desk/tools/measure_upload.py`：串口在上传前后各关闭一次 `[PERF]` 窗口，只统计上传期间。

| 前台 | 上传期间 | 证据 |
|---|---|---|
| 计数器类 | 25.9–27.4 FPS；flush 平均 15.5–18 ms、最大 33 ms；按键到画面最大 41 ms；上传平均 286 ms | `logs/a6_upload_measure_20261206_163055.log` |
| 最重游戏帧（bench） | **12.1–13.3 FPS**（空闲时 29.9）；按键最大 73–88 ms | `logs/a3_bench_upload_20261206_163229.log`、`a3_bench_upload_hwsha_20261206_163430.log` |
| 堆 | 上传 + 运行时最差 free 182–188 KB、最大连续块 160–164 KB、开机以来最低 144 KB | `a_final_api_result_*`、`[MEASURE]` 行 |

指标核对：free ≥ 60 KB ✓、最大块 ≥ 32 KB ✓、计数器类 update+draw ≤ 10 ms ✓、按键 ≤ 100 ms ✓、上传期间 ≥ 15 FPS：计数器类 ✓，**最重游戏帧 ✗（12–13 FPS）**。原因：安装（接收、SHA、写 Flash）与前台共享 CPU，Flash 擦写期间整个芯片暂停；已做两项改进（httpd 优先级 5→1 后计数器类从 12.5 升到 26 FPS；设备端 SHA 改用硬件加速，最重场景 12.1→13.3）。**未达标项如实保留**，阶段 E 在真实游戏上复测（真实游戏的地形逐列缓存后 draw 预计远低于 bench）。

### A7 运行时关口（E2）

Lua 5.4（`LUA_32BITS`）保留为运行时，API v1 冻结为 `02_APP_API.md`。依据：上面 A3/A5/A6 的数据；最终修复后的负面测试由运行时自身处理（此前深栈看门狗复位见问题 #6）；内存与时间可以精确配额。替代方案（WAMR）未实施：Lua 已满足需求，WAMR 需要另一套工具链和更大的 RAM/Flash，没有收益。已知限制：最重的帧在上传期间降到约 13 FPS。

### 阶段 A 期间在真机上发现并修复的问题

| # | 问题 | 修复 | 复测 |
|---|---|---|---|
| 1 | 屏幕一唤醒就立刻变暗：`wake()` 写入的 `millis()` 比本轮 `now` 新，无符号相减下溢 | 有符号时间差；注入的按键（串口/网页）唤醒并执行，实体键仍"第一下只唤醒" | api_test 56/56 |
| 2 | 没人读 USB 串口时，日志写入每次阻塞 100 ms，loop 变慢，按键与停止请求超时 | 4 KB 发送缓冲 + 发送超时 0（满了丢日志）；截屏时临时阻塞 | 无串口读取方 56/56 |
| 3 | 安装在清单解析前被拒时，响应 `id` 带出**未初始化的堆内存** | `begin()` 清零清单；主机测试覆盖 | 主机 + 真机 |
| 4 | 被中途拒绝的上传在请求体没读完时就回复，客户端常读不到错误信息 | 先读完丢弃（≤ 256 KB）再回复 | 真机 |
| 5 | 慢帧应用里 B 长按可能变成"松开"而不触发退出 | 处理松开边沿前按其时间戳判断长按 | 主机测试 + 真机（busy 应用可退出） |
| 6 | 合法的深嵌套脚本（55 层 pcall）**耗尽 C 栈导致整机复位**（复位原因 watchdog，启动保护正确记录 `crashed_app=test.deep` 且未自动重启该应用） | 栈 20→32 KB、`LUAI_MAXCCALLS` 64→24、匹配递归 200→64，按实测每层成本定 | stack_probe 3 轮 |
| 7 | 管理页用原生 `confirm()`：手机体验差、自动化会卡 | 页内对话框；卸载一步选"保留/删除存档" | 浏览器实测 |
| 8 | 软 AP 名称显示 `C6Desk-0000`（Wi-Fi 启动前读 MAC） | `esp_read_mac` | 开机日志 `C6Desk-CEDD` |
| 9 | `AppSpec.entry` 只有 40 字节，清单允许 64 字符入口路径 | 改为 65 字节 | 编译零警告 |

### 未解释的现象（如实记录）

- 16:35 左右一次复位，原因记为 `usb`，发生在测量工具结束后、api_test 期间，当时还没有修复 #2。之后打开/关闭串口各 1 次均未复位（uptime 连续），两轮完整 api_test 也未再出现。推测与串口发送缓冲长时间满有关，**未证实**，作为 H 阶段 E3 的观察项。

## 阶段 B（进行中，2026-12-06，固件 0.1.0）

| 项 | 结果 | 命令 / 证据 |
|---|---|---|
| B2 生命周期 | 30/30 次启动→按键→B 长按退出；设备稳定后退出时空闲堆 207 792 → 207 788，最小 207 764、最大 207 808，斜率 −0.1 B/次；存档跨次保留。开机后 14 s 开始的那一轮斜率 −19.3 B/次（首尾差 540 B）判为失败并保留，原因推断为开机后 Wi-Fi/DHCP/mDNS/NTP 仍在分配内存，未单独证实 | `api_test.py --only lifecycle`；`logs/b2_lifecycle_settled_*.txt`、`logs/b2_lifecycle_2*.txt` |
| B4 启动保护 | 13/13：前台运行 test.echo 时串口 `:panic`（真实 abort）→ 复位原因 panic、日志点名前台应用、重启后不重开、显示 RECOVERED、崩溃计数 1；3 次后启动需确认；开机 30 s 内连续 3 次异常复位进入 SAFE MODE（HTTP 关闭）；正常复位退出安全模式；重新安装清零计数 | `tools/crash_test.py`；`logs/b4_crash_test_*.log` |
| B6 分区 | 读回 0x8000 分区表：nvs 20K、otadata 8K、app0/app1 各 2560K、appfs 2944K、coredump 64K，与 `partitions.csv` 一致 | `esptool read-flash 0x8000 0xc00` + `gen_esp32part.py`；`logs/b6_partition_table_readback_*.txt` |
| B1/B3/B5 | 已实现（启动器、设置、错误页、存档配额、B 长按退出含忙碌应用），有 A 阶段测试覆盖，尚未单独整理成 B 阶段证据 | — |


## 阶段 A 独立初审与修复（2026-12-06，尚未验收通过）

独立 agent 只审查 `/tmp/c6desk-review.KCuF7m` 快照并跑离线测试，未打开串口、未烧录、未向设备发 HTTP 请求。结论 **NOT ACCEPTED**，报告 `07_PHASE_A_REVIEW.md`。本节覆盖原 A7 与“阶段 A 完成/API 冻结”的结论，A-GATE 仍待复验，不放宽 15 FPS 指标。

- 修复图片 userdata 元表暴露：设置受保护 `__metatable`，测试验证元表不可见、正常加载/绘图/GC/关闭。
- 配对窗口限次提取为 core 纯逻辑：重复 start 不换码、不延长期限、不清零错误次数；第五次锁定 60 s；覆盖过期与 uint32 回绕。
- Lua 宿主参数边界：随机区间采用无符号跨度与 64 位加法，颜色拒绝 NaN/Inf，GC step 限制为 0–64 KB。
- 主机测试 `logs/a_review_fix_host_20261206.txt`：runtime 131 / gesture 19 / pair_window 29 / repo 191，零失败（E1）。`tools_test.py` 3 项通过。
- 性能窗口不再使用 `now+600000` 魔法时间戳；明确 force 参数、零帧/短于 1 s 的窗口不输出，64 位帧率分子，并记录 frames/window_ms。新验收只纳入上传开始/结束间的完整窗口，历史异常零帧与短窗不作证据。
- 试验 loopTask 持续 priority 2：`logs/a6_review_priority2_20261206.log`。前台短时改善，但 654 B 安装耗时 9–10 s，HTTP 响应劣化；测量由操作者中止。该试验已撤回，不作为通过证据。后续试验采用安装期间完整前台帧 + 有界后台时间。
- flash.sh 去掉 esptool 失败的 `|| true`，刷写失败必须返回错误。默认脚本实际写 bootloader/分区表/otadata/app0，保留 NVS/appfs，不能称其只写 app 区。


### A 候选固件真机复测（2026-12-06，独立终审前）

- 最终候选构建：`logs/a_review_final2_build_20261206.txt`，app 1,525,344 B，Chip ID 13；merged SHA-256 `67afed50d36ecdfc6805e94b46446f307ecfb5db3d8ed2fcd16fa60c0aa3d5ed`；源码/应用镜像 SHA-256 在 `logs/a_candidate_hashes_20261206.txt`。烧录日志 `logs/a_review_final2_20261206_172424.log`。NVS、appfs 保留。
- 调度修复：loopTask priority 2，输入 priority 3，HTTP priority 1；每轮至少让出 5 ms。持续 priority 2 + 1 tick 的试验导致 HTTP 进度差；动态切优先级 + 2 ticks 的试验帧率达标但按键最差 124 ms，亦判失败，保留 `a6_review_balanced_20261206.log`。最终方案不改 benchmark、不降低指标。
- 同一最重脚本（初审快照与候选 `main.lua` SHA-256 均为 `51a3c02fbbfb1872cb35d8e2a905db6bc0588bae823c065af60ddee0c5611f72`），10 次上传+卸载，31.7 s：上传完整窗口 **19.4–26.2 FPS**，按键样本最大 **51 ms**；free 最低 152,100 B、max_alloc 最低 124,916 B、开机 min_free 140,424 B。上传平均 1,771 ms、最大 2,117 ms。原始 `logs/a6_candidate_bench_20261206.log`。
- 最重脚本有一次 flush 最大 **118,591 us**（同窗 FPS 19.5），如实保留，不能据按键样本 51 ms 推断所有时刻都无长帧；H 的连续测试需要继续观察 Flash 写入期间长帧。当前按键证据是固件注入边沿→flush，并非实体键电气边沿的外部仪器测量。
- 计数器同样 10 次上传+卸载，7.1 s：上传窗口 **23.7–24.5 FPS**，update+draw 平均 **1.87–1.92 ms**，按键最大 **28 ms**，free 最低 170,928 B、max_alloc 139,252 B。上传平均 395 ms、最大 476 ms。`logs/a6_candidate_counter_20261206.log`。
- 采样规则：`p` 关闭旧窗口，保留原始串口与主机上传开始/结束标记；评估上传期间的 ≥1 s、frames>0 窗口，排除前置 idle 窗口。周期窗约 5 s，末窗可不足 5 s。输出异步到达使边界最多存在一个前台帧的延迟，不能据此宣称逐包瞬时最低 FPS。
- 补充修复：顶层/解析和 init 共用 1 s 启动预算（主机覆盖 600 ms 顶层 + 600 ms init 被截断）；store.get 缺失键无默认值返回 nil，避免内部表成为意外返回值。主机测试现在 runtime 135 / gesture 19 / pair 29 / repo 191，零失败。


### A6 贯穿上传的输入任务测量（失败，2026-12-06）

独立复审 `09_PHASE_A_CANDIDATE_REVIEW.md` 指出：旧测量顺序为 key→install，且在 loop 消费 HTTP 消息后才打边沿时间戳；不能用其 51 ms 声称覆盖上传期间。旧值保留，仅作有限样本。

- 新设施：经认证 `/api/key?period_ms=25&count=400`，输入 priority-3 任务按预先确定的单调时间生成 A 点击；计划 due 时间戳保留至 flush，保守计入输入任务延迟、队列、脚本、绘图和 flush。`measure_stop=1` 停止；每轮独立 ID；`INPUT_TEST` 输出入队/丢失，`KEYLAT` 输出已 flush 的批次。它是**软件计划边沿→flush**，不冒充实体去抖/物理像素测量。
- 工具对账：逐 session queued 等于全部 KEYLAT count、唯一 summary、零 dropped、逐上传输入覆盖，跨 receiving/done 边界批次保守计入最坏值；首尾覆盖与持续时间检查，安装/卸载响应必须成功。缺证据即失败。离线 `test/measurement_test.py` 六项通过；独立方法审查在 `10_INPUT_MEASUREMENT_REVIEW.md`、`11_INPUT_MEASUREMENT_RECHECK.md`。
- 真机：`measure_upload.py ... --app test.bench --uploads 10 --input-stress`；`logs/a6_input_bench_20261206.log` 与 `a6_input_bench_result_20261206.txt`。10 轮完整安装与卸载，所有 session 发送/消费计数相符，无丢事件；**最坏响应 258 ms**，多轮超过 100 ms，A6 明确失败。FPS 仍高于 15，但不能抵销按键失败。A7 仍 DOING，不提交。
- 深栈复测：`logs/a_input_stack_result_20261206.txt` + `a_input_stack_20261206.log`。parse20 成功；parse300/pcall200/gsub200 分别由运行时拒绝；最低 loop 剩余栈 25,792 / 14,128 / 8,848 B，无意外复位。
- 同版本 API 全套曾跑 64/66，`logs/a_candidate_api_result_20261206.txt`：两个失败是 cycle 计数混入先前 lifecycle 的旧按键日志，测试已改为从当前 echo init n=0 后计数，待复跑；存档隔离/配额/更新保留均通过。不得把 64/66 写成通过。
- 只读器件确认：`logs/a_chip_revision_20261206.txt` 为 C6 v0.2；`a_flash_id_20261206.txt` 为 JEDEC 0x204017；`a_flash_sfdp_20261206.txt` 的 SFDP[0x32]=0xf9。IDF v5.5.5 `spi_flash_chip_generic_get_caps()` 在厂商 0x20 且该字节 bit3=1 时声明 suspend 能力，不需要 FORCE_ENABLE_XMC_C_SUSPEND。所有 esptool 读取后的 USB 复位均为工具明确触发。
- 当前 Arduino SDK 的 `sdkconfig` 明确未开启 CONFIG_SPI_FLASH_AUTO_SUSPEND；正于忽略目录 `build/toolchains`（实际 `/tmp/c6desk-toolchains`，避开工程路径空格）准备隔离定制 SDK，尚未烧入 auto-suspend 固件、尚无改善证据。源码固定 lib-builder ee57070、IDF v5.5.5 b774170f、Arduino 0d7a8614、TinyUSB 53f8c53c2；配置候选 `tools/sdkconfig.desk` 禁止强制绕过芯片/Flash 能力检查。

官方依据（仅用于判断试验方向，不等于器件可靠性验收）：
- [Flash 并发与 auto-suspend](https://docs.espressif.com/projects/esp-idf/en/v5.5.1/esp32c6/api-reference/peripherals/spi_flash/spi_flash_concurrency.html)
- [C6 SPI-304 缺陷，v0.2 修复](https://docs.espressif.com/projects/esp-chip-errata/en/latest/esp32c6/03-errata-description/esp32c6/spi-auto-suspend.html)

- 上述 API 日志计数修复后复跑：`logs/a_input_api_result_20261206.txt` **66/66**，同时串口 `a_input_api_serial_20261206.log`，uptime 160→327 s，无意外重启；主机 `a_input_host_20261206.txt` 135/19/29/191 全过。仍不抵销 A6 输入失败。
- SFDP 实际结果 0xf9 的 bit3 为 1，对应 IDF 对支持 suspend 的 XMC-D 的识别分支；不启用 XMC-C 或早期 C6 的 FORCE 配置。SDK 构建依赖锁候选在 `tools/sdk.dependencies.lock`。


## 阶段 A 时间盒收口（2026-12-06）

用户新指示每阶段上限 1 小时，超时记录遗留并推进。A 已超时，停止追加排查；A6 原指标仍未通过，API v1 不宣称完成原 A-GATE 冻结。遗留见 `16_TIMEBOX_AND_RISKS.md`，提交是带风险的阶段交付。

最新代码候选：有界三角约减（主机 2471236 checks / C6 299 对输入均最坏 1 ULP）；C binding 预算、IO/绘图配额、字符串元表包装、零 upvalue 快路径；保守 tick 快速检查有精确 VM/IO/完成检查兜底；测量短记录避免非阻塞 USB 的 64-byte 部分写。新代码仅编译/主机测试的部分按 E1，不冒充最新真机通过。最新构建 `a_timebox_build_20261206.txt`。此前 66/66 适用于早一候选，最新候选全套真机回归待 B/H。

## 阶段 B 收口候选（2026-12-06）

- 时间盒 10:29:39–11:29:39 UTC。使用 A 时间盒提交 e5664ba 的固件，应用区烧录，NVS/appfs 保留：`logs/b_candidate_boot_20261206_210030.log`。
- B1（E2）：启动器、设置页、带 main.lua 行号的语法错误页均串口截屏；`docs/device/b_launcher.png`、`b_settings.png`、`b_error.png`；`logs/b1_ui_result_20261206.txt`。
- B2（启动/退出 E2，暂停/恢复 E1）：最新固件 30 次生命周期检查 30/30，free 206496→206512 B，范围 206464–206520 B，斜率 +0.2 B/次；存档计数跨 30 次保持。`logs/b_api_result_20261206.txt`。暂停/恢复只有主机覆盖，留给 C 提醒覆盖层补实际路径，不将整项标为 E2 完成。
- B3（E2）：私有存档不可跨应用读取、超配额拒绝、更新保留旧数据，见同一 API 日志 storage 段。
- B5（E2，软件注入）：150 ms/frame 忙应用仍运行，B 长按退出；无限循环在预算截止后受控报错，B 可离开；见同一 API 日志 busy/bad_scripts。实体手感仍待用户。
- 全套 API 首轮 64/66：仅 bad_pattern 旧断言要求 runtime/pattern too complex，而最新候选在 250 ms 截止后报告 timeout/time budget；不是设备复位或功能逃逸。原失败日志保留；测试接受这两种资源限制结果，仍不接受任意错误。负面单项复跑 `logs/b_negative_recheck_20261206.txt` 27/27，uptime 250→261，无复位。全套原串口 `logs/b_api_serial_20261206.log`，首轮 uptime 60→211。
- 最新栈布局 E2：`logs/b_stack_result_20261206.txt`、`b_stack_20261206.log`；parse20 成功，parse300/pcall200/gsub200 受控拒绝，最低余量分别 25808/14928/9648 B。reset=usb 来自明确 RTS 操作，不是自发复位；这只覆盖所测路径，不是所有栈深度保证。
- B6 沿用已回读分区表 E2，阶段内只写应用区，未改分区表。A6 仍未通过，不能据 B 功能回归替代并发性能验收。
- B4 最新候选复测（E2）：`logs/b_crash_result_20261206.txt` **13/13**，原串口 `logs/b_crash_20261206.log`。实际 abort() 记录 panic/应用，不自动重开；三次崩溃后启动需确认；连续开机 30 s 内异常复位进入安全模式且 HTTP 关闭；显式 RTS 正常复位退出安全模式；重装清零崩溃计数。测试已清理 test.echo。

## 阶段 C 候选（2026-12-06；时间盒进行中）

- C 起点 10:42:15 UTC，截止 11:42:15 UTC。新增 core/timer.h 纯单调时间状态机；主机初轮37、边界修复后42项通过，见 `logs/c_host_20261206.txt`、`c_timer_host_fix_20261206.txt`。
- （历史，已被下方"最终镜像结果"取代）首轮固件 app 1654336 B、Chip13，`logs/c_build_20261206.txt`、`c_flash_result_20261206.txt`。真机脚本 `test/timer_api_test.py`：未授权401、未知action400；echo运行时到时→paused；ack后回app/running；暂停剩余不变；HTTP软重启后运行计时继续，剩余28810→25109ms。结果 `logs/c_timer_result_20261206.txt`，串口 `c_timer_serial_20261206.log`。这补充 B2 所测全局提醒路径的暂停/恢复 E2，不代表所有应用回调无缺陷。
- （历史）600 秒测量当时进行中；网页状态发布约1Hz，不单凭首次观察alarm判定<=1s误差。主机开始请求区间与串口due行观察另存 `logs/c_drift_observer_20261206.txt`；包含USB捕获/文件轮询延迟，不是实体像素/LED仪器测量。
- 独立审查后修复：设置变更用于下一段且不改当前deadline；截止与pause同轮先处理到时；提醒保留完成阶段标题；未知断电耗时标志随RTC/NVS保存且日志明确恢复来源。TIM2候选格式不迁移开发期TIM1。修复后构建 `logs/c_final_build_20261206.txt`（`c_fix_build_20261206.txt` 1654640 B 是未烧录的中间构建），新镜像回归仍待完成，不能沿用旧镜像结果称为最终全验收。
- LED ALERT 层提醒已实现，视觉可见效果待用户；完全断电恢复为暂停尚需实体断电，不以HTTP重启代替。运行时NVS检查点仍会写Flash，A6并发风险继续保留。

### 阶段 C 最终镜像结果（2026-12-06 21:51–22:02，app 1654624 B，sha256 见 `logs/c_final_app_hash_20261206.txt`）

- 烧录与启动：`logs/c_final_flash_result_20261206.txt`（Hash of data verified），启动日志 `c_final_20261206_215105.log`。之后到 22:02 板上一直是该镜像（auto 测试 mono 605 s 与长测同一次开机），D 只构建未烧录。
- 回归（E2）：`logs/c_final_timer_result_20261206.txt` 6/6：未授权401、未知action拒绝、到时暂停前台应用、ack恢复、暂停剩余不变、软复位后继续（28811→25111 ms）。串口 `c_final_timer_serial_20261206.log`。
- 10 分钟误差（E2）：`logs/c_final_drift_result_20261206.txt` passed，主机测得 599.956 s，在 ±1 s 内（单次样本、设备空载且已调暗、无应用负载）。设备单调 600.000042 s 是设备用自身时钟测自身 deadline，只表示约 42 µs 检测延迟，不是晶振漂移的独立证据。方法为 USB 串口记录到达时刻（100 ms 读超时），不是像素/LED 实体仪器；串口 `c_final_drift_serial_20261206.log` 期间 free 稳定在 206576–206640 B。
- 自动转换（E2）：`logs/c_auto_result_20261206.txt` 专注 1 分钟到时后自动进入 long_break 并显示提醒，dismiss 后下一段仍 running；截屏 `docs/device/c_focus_alarm.png`。截屏可见标题 "TIMER FINISHED" 与状态栏时钟紧贴（外观小缺陷，记入 R-C-HARDWARE 旁的 R-C-UI，不影响功能）。
- 计时参数：countdown_s=30 跨软复位保留（`c_final_timer_serial_20261206.log:50` `left_us=30000000`），断电后保存未测。
- 未覆盖：LED 环实体可见（软件层 LED 激活也无日志）；完全断电恢复为暂停、NVS 暂停恢复路径与 `unknown_elapsed`/POWER GAP UNKNOWN 显示（设备上未执行）；真实游戏运行时到时；设备计时页按键与按键关闭提醒页（全部设备测试走 `/api/timer`）；short_break 与 auto_next=false 仅主机覆盖；设备墙钟跳变（长测开始约 2 s 的 SNTP 跳变幅度未知，不作证据）；系统层"先到时再执行命令"顺序只经代码审查。独立审查见 `19_PHASE_C_REVIEW.md`。

## 阶段 D 候选（2026-12-06 21:52–22:52；时间盒收口）

- 实现：`core/timezone.h` 严格 POSIX TZ 校验（有 DST 名必须带两条显式规则，避免依赖 libc 默认日历）；`/api/status` 增加 `local`/`dst`；时钟页 `ui/clock_screen.cpp`；`/api/factory_reset` 两段式恢复出厂与 RESET FAILED 页；`fsFormat` 显式选择 appfs 分区并返回挂载/目录结果；`settingsFactoryReset` 返回成功与否。
- 构建：`logs/d_build_20261206.txt` app 1663408 B、Chip 13；22:33 烧录 app0（保留 NVS/应用），`logs/d_flash_result_20261206.txt`、启动 `d_boot_20261206_223319.log`（547 ms ready，重连 Laban，RTC 保持时间）。
- 主机：`bash Desk/test/run_host_tests.sh` 全部通过（含 timer 42、timezone 33）。timezone 测试只验证字符串规则，DST 换算靠真机。
- D2 真机：`test/d_tz_api_test.py`，第三轮 `logs/d_tz_result_20261206.txt` 29/29。run1（`d_tz_result_run1_20261206.txt`）出自更早、未保存的脚本版本（边沿 ±5 s，恢复检查不打印偏差），用 `c6desk.local`；时间戳显示每个时区约 10 s、即每请求约 5 s（与 macOS `.local` mDNS 解析延迟吻合），"-5 s" 样本因此落在边沿之后，恢复时钟时又把板子设慢约 5 s → 1 FAIL。run1 串口没有 `[TIME] set from phone` 行，无法佐证。run2 已改用 IP 且边沿 ±120 s（脚本 mtime 早于 run2），唯一失败是继承 run1 留下的 −5.17 s；run3 全过。"按 IP 约 55 ms/请求"是当场测量，未存日志。设备端未见失败。SNTP 来源证据见 run1 第 1–2 行（source=ntp）；测试后来源为 phone，直到下一次 SNTP 同步。
- 时钟页截屏 `docs/device/d_clock.png`：22:38、Sun 06 Dec、Australia/Adelaide，A/B 页脚正确。B 长按回到 launcher 是当场 `/api/status` 观察，未存日志。
- D7 真机：`test/d_pair_api_test.py` → `logs/d_pair_result_20261206.txt` 13 条 PASS。等待 62 s 期间主机挂起（日志时间戳 1067 s），第二段 122 s 等待也被拉长到约 179 s。只能说明 0.3 s 时已锁定、1067 s 时已解除、约 179 s 时窗口已过期；时长上下界未在真机取样，也没有设备 uptime 证明期间未重启。精确 60 s/120 s 由主机 `pair_window_test` 29 项覆盖（E1）。H 按审查 20 M2 的方法重跑（`caffeinate -i`、前后 uptime、55/65 s 与 115/125 s 取样）。
- D8：同 d_tz 脚本末尾三项；Wi-Fi 密码本机未知，未扫描密码明文。
- 未做（DEFERRED）：真实手机配网 D1、D3 设置脚本（已写未运行）、错密码/AP 消失 D4、离线 D5、恢复出厂真机 D6（会清 Wi-Fi 凭据，需用户在场重配网）。

## 阶段 E 进行中（2026-12-06 23:00 起）

- 移植：`apps/dino/main.lua`、`apps/plane/main.lua` 保留原生物理常数，改为由真实 dt 驱动的 1/30 s 固定步（每帧最多追 6 步、约 200 ms，更多的积压丢弃）；B 单击暂停/继续，系统 B 长按 1 s 退出；`on_pause`（计时提醒等覆盖层）自动进入暂停；最高分存 `store`，退出时写入。
- 内存（E1，主机 64 位，数值高于设备 32 位）：首版在 48/64 KB 配额下开飞机连编译都失败、恐龙出现 OOM 事件。原因是峰值约为存活数据 2 倍（Lua 默认 GC 节奏）以及开飞机的稀疏整数键缓存。处理：开飞机山谷剖面改为 256 槽环形缓存（纯函数，无需清理）、HUD 字符串只在数值变化时重新格式化、每帧 `collectgarbage("step", 0)`。之后主机峰值 dino 67.3 KB、plane 88.9 KB（64 位），mem_kb 定为 96；设备 32 位实测峰值 dino 45047 B、plane 55745 B（见下）。未改运行时 GC 参数（避免影响 A 阶段测量）。
- 主机：`logs/e_host_20261207.txt`（最终代码重跑）全部通过，含 games_test 24/24；`e_host_20261206.txt` 是改内存前的旧结果，保留作历史。
- 原生参考（E1）：见 00 §7 E1。
- 设备：23:09 烧录前发现板子从 USB 消失且 Wi-Fi 无响应（ping 100% 丢包），E 固件未烧录；`test/e_games_test.py` 已写好未运行。可能是拔线/断电或主机休眠时 USB 口断电，需用户重插（必要时按住 BOOT 插入）。

## 阶段 F 进行中（2026-12-06 23:15 起）

- 设备商店 `ui/store_screen.cpp` 取代占位页（删除 `ui/placeholders.cpp`）；`appsvc` 新增 `builtinRemoved()`/`restoreBuiltin()`；`web.cpp` 新增 `/api/apps/install_builtin`（手机页早已调用该路径，之前会得到 404）。商店在调用卸载/恢复前先查 `installBusy()`，避免 loop 在安装互斥锁上阻塞 2 s。
- 构建 `logs/f_build_20261206.txt` app 1696352 B、Chip 13（含 E 两款内置游戏）。首次链接失败：arduino-cli 构建缓存保留了已删除的 `placeholders.cpp` 副本，导致 `makeStore` 重复定义；`tools/build.sh` 现在会清理缓存里源码已不存在的副本。
- F1：`logs/f_tools_test_20261206.txt`，见 00 §7 F1。
- （当时）板子离线，F3/F4/F5 真机项未运行；`test/f_store_test.py` 就绪（以 dino 为对象：1.0.2 更新、降级拒绝、损坏更新保留旧版、卸载保留数据后经 API 恢复内置、删除数据、设备商店列表/恢复/详情/确认页截屏）。
- 2026-12-07 08:10–08:12 板子恢复后在 G 候选镜像上运行 `test/f_store_test.py`：run1 18/19，唯一失败是脚本预期降级返回 400、设备返回 409 + `downgrade`（错误类别正确，状态码是设计选择）；修正预期后 run2 19/19（`logs/f_store_result_20261207.txt`）。商店截屏 4 张见 00 §7 F3。详情/确认页截到的是 A 阶段遗留的测试应用 test.bench：恢复后列表按 id 重排，光标索引落在 Bench 上；脚本发出的 A 长按在设备上没有生效（0.3 s 后就发单击，松开早于 600 ms 阈值），所以"上一行"未在设备上验证。

### 阶段 E 设备结果（2026-12-07 08:06–08:09，板子重新插上后）

- 23:09–次日约 08:00 板子离线（USB 与 Wi-Fi 均无），原因未知（未见复位日志；可能是拔线或主机休眠断电）。
- 烧录 G 候选镜像（含 E/F/G，E 代码自审查后未变；app sha256 记录在 `logs/g_app_hash_20261207.txt`，`flash.sh` 只烧现有构建，不重新编译）：`logs/g_flash_result_20261207.txt`、启动 `g_boot_20261207_080619.log`（两款内置游戏首启安装，1272 ms ready）。
- `test/e_games_test.py`（按审查 21 M1/M2/L5 修正：best 取最后一行启动日志、卸载只查 apps[].id、每款玩完立即检查日志）→ `logs/e_games_result_20261207.txt` 全部通过，串口 `logs/e_games_serial_*.log`。数字见 00 §7 E3–E8。
- 未覆盖：实体按键手感（按住爬升/长跳）、游戏中上传安装（R-A6）、计时运行时 NVS 检查点卡顿（R-C-NVS）、C3 真实游戏中到时提醒。

## 阶段 G（2026-12-06 23:23 起；设备测试 2026-12-07 08:12–08:15）

- 目录格式 1：`catalog.json`（≤16 KB、≤32 应用，`seq` 单调）+ `catalog.json.sig`（对 catalog.json 字节的 DER ECDSA P-256/SHA-256 签名）+ `pkgs/*.mapk`；应用 `url` 必须是目录内相对路径。设备只信任用设置里公钥验签通过的目录；同一公钥下拒绝更小的 `seq`（NVS `cat_kh`/`cat_seq`）；下载的包以签名条目里的 SHA-256 作为安装管线的期望值（`InstallSession::begin("catalog", sha)`）。
- 设备实现：`sys/catalog.*` 独立 netjob 任务（esp_http_client，8 s 超时，1 KB 分块写入安装会话），`/api/catalog`、`/api/catalog/refresh`、`/api/catalog/install`（手机页早已调用这些路径），商店首行 "Online catalog" 进入 `ui/catalog_screen.cpp`。固件从 1696352 B 增至 1833664 B（HTTP 客户端 + ECDSA，69% 槽位）。
- 主机：见 00 §7 G1。
- 设备 run1（`logs/g_catalog_result_run1_20261207.txt`、串口 `g_catalog_serial_run1_20261207.log`）：验签/列表/更新识别/篡改/回滚/错公钥均通过，但第一次目录安装时 netjob 任务 **栈保护故障重启**（8 KB 栈）。修复：栈改 16 KB、1 KB 读缓冲改为静态、每个作业后打印栈余量。run2 `logs/g_catalog_result_20261207.txt` 13/13，串口 `g_catalog_serial_20261207.log`：安装路径栈余量 8264 B（即约用 8.1 KB，原 8 KB 确实不够）。
- 参考服务用 `/usr/bin/python3` 运行（已在 macOS 应用防火墙允许列表中；venv Python 不在，会弹窗）。只在局域网 192.168.0.105:8765 运行，测试结束即停止。私钥 `build/catalog_key.pem` 不入库。
- 未覆盖：设备端浏览页的实际操作与截屏；真正拔网线/关路由的断网；手机页目录界面（真实手机）；公网部署（G7，需用户许可）。


## 阶段 H 接手（2026-12-07 10:01 Adelaide 起）

- 接手分支 `feat/miniapp-platform`，HEAD `a437326`（F）；G/H 工作区未提交。未发现 catalog_server、API 测试、串口捕获或 E3 后台进程。AGENTS.md 保持用户未跟踪文件。
- H1 E1：`logs/h1_host_resume_20261207.txt` 全过（包括 runtime 157、budget 12002、catalog 54、float 2471236、games 24、gesture 19、pair 29、repo 191、timer 42、timezone 33）；工具 `h1_tools_resume_20261207.txt` 6/6。手机打包器正确命令重跑 `h1_page_resume_fixed_20261207.txt`，生成的包经 `/tmp/desk_host_build/repo_test --install build/resume_page.mapk` 接受。首次缺少输出路径的调用日志也保留，不当作产品缺陷。
- 旧 H2 在 busy 路径 HTTP 超时，串口没有复位且忙脚本持续跑。相同旧固件单项复跑 `logs/h2_busy_resume_20261207.txt` 3/3，通过状态读取、B 长按退出、uptime 连续；尚不能解释前一轮超时，不抹除旧日志。
- 接手发现 OTA 模块尚未接入路由与主循环；补 `/api/firmware`、状态中的独立 `ota` 字段、启动报告、60 秒后确认。手机页面已有固件上传入口，补槽/状态显示。镜像检查与烧录 app.bin 的 SHA256 均记录在 flash 日志，保留 NVS/appfs。
- 首轮 OTA `logs/h11_ota_resume_20261207.txt` 失败：新镜像启动立即 valid，重置不回滚。定位 Arduino 3.3.11 的 `initArduino()` 默认确认；覆盖其 `extern "C" bool verifyRollbackLater()` 返回 true，把确认交回系统 60 秒健康窗口。首轮在已确定失败后中止，不能算完整运行。
- 修复镜像 app 1841424 B（Chip13），`logs/h_build_rollback_fix_20261207.txt`，烧录与 SHA256 见 `logs/h_flash_rollback_fix_20261207.txt`。符号表确认强符号 `T verifyRollbackLater`。OTA 真机复验结果另行追加。
- E3 脚本修复：独立 `test.e3counter`，不覆盖 demo.counter；到时必须同时满足 timer_alarm 页、对应游戏 paused；启动失败和无样本不能空通过；异常也保存结果并尽力清理。正式 ≥60 分钟结果未产生前 H9 保持 TODO。

- H11 E2 复验：`logs/h11_ota_fixed_20261207.txt` 全部通过，含错芯片/随机数据拒绝无复位、app1 pending、RTS 重置回滚 app0（串口 `h11_ota_20261207_100615_rollback_reset.log`）、66 秒时 app1 valid、确认后复位仍 app1 valid（`h11_ota_20261207_100615_confirmed_reset.log`）、最终 app0 valid。不是手机实体操作，也不是拔电回滚。

- H2 E2 最终 OTA 固件完整 API 回归：`logs/h2_api_fixed_20261207.txt` **66/66**，串口 `logs/h2_api_fixed_serial_20261207.log`；uptime 80→283，无复位。生命周期 30/30，退出堆 184044→183600 B，斜率 −6.5 B/次（门槛 >−8）；忙脚本/B 长按、10 次前台并发上传、存档隔离/配额/更新保留与负面脚本/包均通过。旧 H2 超时本轮未复现，原因仍未知。

- H6 E2 软件路径预跑：`logs/h9_preflight_20261207_101341/` 与 `logs/h9_preflight_resume_20261207.txt`。80 秒一轮，提醒页出现且游戏 paused，ack 后 running，游戏中安装成功；67/67 状态响应/联网，min_free 93416 B。短测无足够时长/堆趋势样本，且 FPS 12/13 窗口 ≥25（最低1.3），故总 7/11，不算 E3 通过。完整指标保持不变进入正式长测。
- 当前接手改动为本 agent 实施与复测，尚无新的独立 agent 验收记录，不能宣称阶段 G/H 已完成独立验收。

## H9 正式长测结果（2026-12-07，18:23 接手核验归档）

`logs/h9_formal_20261207_103211.txt` 与 `logs/h9_e3_20261207_103211/`：END passed=10 expected=11，error=null；后台进程已结束。设备 uptime 增加 3947 s（65 分 47 秒），完成 52 轮，无重启/串口 BOOT/panic，3473/3473 状态查询成功且联网。提醒覆盖游戏与恢复 52/52、游戏中安装 52/52、所有安装/卸载 API 成功。退出堆 184048→183912 B，斜率 −0.6 B/轮；min_free 90176 B。

唯一未达标项：589 个 PERF 窗口中 544 个 ≥25 FPS（92.36%，门槛≥95%），最低1.0 FPS。包含提醒/恢复窗口，遵守既定指标不排除；未进一步定位全部低帧窗口的原因，不把此结果记为完整 E3 通过。按时间盒保留性能遗留。真实手机、实体按键/LED、完全断电与安装中断电及独立验收仍未完成。

## R-H-HTTP：慢应用拖垮手机接口（任务 2，2026-12-07 19:24–19:35 Adelaide）

- 现象：H2 首次全套在 busy 段 `wait_state` 的 `/api/status` 上 30 s 客户端超时中断（`logs/h2_api_result_20261207.txt` 末尾 `TimeoutError`）。工作计划 26 记载同日曾复现每次 2–4.5 s，但没有留下日志，本文不采用这些数字。保存的修复前基线见下一条：`test.busy`（`test/fixtures/apps/busy_ok`，每帧 update 约 150 ms，低于 250 ms 预算）运行时 60 次 1483–1825 ms，退出后 60–68 ms。>30 s 在旧镜像上没有再出现（`h2_busy_resume_20261207.txt` 3/3、H2 66/66、本基线 60/60），首轮超时与本问题同因是**推断**。原因（代码分析）：HTTP 任务优先级 1 低于 loop 任务 2，loop 每帧只 `vTaskDelay` 5 ms，HTTP 只能在其中运行（DA4 为保护帧时有意降低优先级）。
- 新测试 `test/h_busy_latency_test.py`：先 10 次空闲基线，安装并启动 `test.busy`，再连续 60 次 `/api/status`（前一次返回后立即发下一次，客户端超时 10 s），判据 p95 < 500 ms 且无超时/错误、应用仍在运行、未重启；结束时 B 长按退出并卸载。
- 修复前（H2/H9 镜像 a045fc86…）：`logs/h_busy_before_20261207_192408.txt`（串口 `h_busy_before_serial_20261207_192408.log`）7/8：空闲 p95 80 ms；busy 60/60 有响应，中位 1652、p95 **1816**、最大 1825 ms；退出后 68 ms。本轮未出现 >10 s 超时。
- 修复：`DeskOS.ino` `loop()` 的让出时间在前台应用 Running 且上一帧 update+draw > 40 ms 时改为帧长的四分之一（否则仍是 2/5 ms）。HTTP 优先级不变。镜像 app 1841472 B，sha256 `05713801…`（`logs/h_busy_fix_build_20261207.txt`），`flash.sh` 只写 otadata+app0，启动日志 `h_busy_fix_boot_20261207_192642.log`。
- 修复后：`logs/h_busy_after_20261207_192650.txt`（串口 `h_busy_after_serial_20261207_192650.log`）**8/8**：busy 60/60，最小 222、中位 370、p95 **390**、最大 489 ms，无超时；空闲 p95 75 ms；B 长按 1.3 s 退出。代价：busy 应用 6.2→5.2 FPS（`[PERF] test.busy fps=5.2`；每帧让出约 37 ms，比原来的 5 ms 净多约 32 ms）。
- 审查 28 后修正测试脚本（异常一律记 FAIL；测量前等应用报告的窗口 update 平均 ≥100 ms，60 次都须如此）。首次加检查的 `logs/h_busy_after2_20261207_200128.txt` 8/9：新检查写错（状态接口的 update 是 5 s 窗口平均，启动后第一个窗口内为 0），p95 398 ms；改正后 `logs/h_busy_after3_20261207_200210.txt` **10/10**：60/60 次 update 149728–149817 µs，p95 417、最大 480 ms，无超时。这两次在任务 4 镜像 `4270b76b…` 上运行（含同一 loop 修改与 `:smoke`）。
- 游戏回归：同一镜像 `test/e_games_test.py` 全过（`logs/h_busy_games_20261207_192750.txt`，串口改名为 `h_busy_games_serial_20261207_192750.log`）：dino 每窗口 28.9–29.1、plane 28.9–29.1 FPS（4 Hz 轮询下；E6 时为 29.2–29.5，差 0.2–0.4 FPS，未单独归因），20 次启动/退出堆 183976→183964、斜率 −0.9 B/次，更新保留最高分 131。脚本修正：E4 更新版本改为"已装版本 +1 补丁号"（设备上 dino 是目录装的 1.1.0，原写死 1.0.1 会被拒为降级）。
- 等级 E2（单次设备测量）。未覆盖：接近 250 ms 预算的应用、上传大包时的 busy 应用、其他接口。

## H9 帧率不达标分析（任务 3，2026-12-07 19:30–20:00，只读日志回放 E1）

- 工具 `tools/h9_fps_analysis.py`（`--selftest` 3/3：提醒暂停可由运行时间解释→v2 通过；提醒期间真实卡顿→v2 仍失败；无提醒的低窗口与 `[PF]` 缺口照常失败）。输出 `logs/h9_fps_analysis_20261207.txt`。串口日志没有主机时间戳，按行序把每个 `[PERF]` 窗口对齐到同一应用运行中上一窗口（或 `[RT] start`）之后的事件行。
- 结果：589 窗口，低于 25 FPS 的 45 个全部归入 (a) 提醒覆盖层暂停应用（例 `serial.log:85` dino 2.5 FPS、13 帧/5011 ms，前一窗口含 `[TIMER] due`，本窗口含 `action=ack`）；(b) 游戏中安装 0（含安装的 46 个窗口最低 27.7、平均 28.0 FPS）；(c) 非提醒的计时 NVS 写入 0（30 s 倒计时不触发 60 s 周期检查点）；(d) 启动/退出边缘 0；(e) 其他 0。45 次提醒暂停 4358–5005 ms，把同一次提醒覆盖的窗口合并并扣除 due→ack 后为 28.4–29.3 FPS（中位 28.7）。
- 另发现：串口捕获在 `serial.log:2810` 处 `[PF]` 序号 311→399，缺 87 个窗口（约 605 s，状态轮询显示设备在此期间正常运行）；45 次提醒/45 次安装出现在日志里，而脚本完成 52 轮。旧第 11 项是在不完整日志上算出的（R-H-CAP）。
- 决策（写入 `16` R-H-FPS、`00 §10` v1.9、`05_TESTING.md` "Criteria version 2"）：属于测量口径问题；已归档结果仍为 FAIL 10/11，不改写；之后的运行用 v2（提醒暂停窗口按运行时间计、安装窗口不豁免）并新增"串口捕获完整"项。`tools/e3_run.py` 已改为调用同一评分函数并写 `criteria_version: 2`；v2 未在设备上跑过，正式结论待任务 6 重跑。
- 仅供参考（不作判定）：按 v2 回放归档日志为 589/589，但第 12 项（捕获完整）不通过。

## H3 设备自动冒烟（任务 4，2026-12-07 19:30–20:05）

- 实现：`DeskOS.ino` 串口控制台 `:smoke`（`smoke()`），11 项：boot（非安全模式、无 reset_failed）、appfs（已挂载且剩余 ≥64 KB）、settings（schema/亮度/TZ 可读）、builtins（`repoLoad` dino 与 plane 清单）、runtime（经 `ui::launchApp` 启动 desk.dino，命令内驱动 30 帧并刷新屏幕，`ui::home()` 退出，堆回到起点 ±1 KB；失败时额外 `app::stop` 清理；有应用打开时拒绝并判失败）、timer（状态 JSON 可读）、wifi（已连接且有 IP）、web（HTTP 服务已启动，新增 `sys::webRunning()`）、catalog（netjob 任务存在，新增 `sys::catalogRunning()`）、ota（运行槽状态 valid 或 undefined；pending/invalid 判失败）、heap（free 与 min_free ≥60 KB、max_alloc ≥32 KB）。输出期间串口发送超时临时设为 250 ms，结束恢复 0。只读，唯一副作用是 dino 一次启动/退出（会写它自己的存档）。
- 主机：`test/h3_smoke_test.py` 复用 `SelfTest/tools/serial_capture.py` 的 `open_port`（不复位芯片），发送 `:smoke`，30 s 内等 END；判据：END 到达、passed==expected、PASS/FAIL 行数与 END 一致、11 个名称各出现一次、无 `[BOOT]`/panic。
- 镜像 app 1844272 B，sha256 `4270b76b…`（`logs/h3_smoke_build_20261207.txt`，含任务 2 的让出修改）。
- 结果：`logs/h3_smoke_rerun1_20261207_194920.log`、`rerun2_…194921`、`afterreset2_…195732`（RTS 复位后 8 s）、`exitapp_…195743` 均设备 11/11、主机 5/5，耗时约 1.85 s；runtime 30 帧 1004 ms，堆差 +0 或 +32 B，Lua 峰值 45067 B。负面：有应用打开时（测试中先打开 desk.plane，`appopen_…195742`）runtime 项 FAIL "app 'desk.plane' is open"，设备 10/11、主机判失败；`--exit-app` 先发 `:home` 后 11/11。
- 主机端问题（R-H-CAP）：首轮 `h3_smoke_first_20261207_193516.log`（烧录复位后约 8 s）只收到 `[RT] start` 之前的行，30 s 内无 END，但设备之后状态为启动器、无应用、未复位；同时段只读捕获 `h3_smoke_listen_20261207_194700.log` 收到完整 11/11。`afterreset_…194937` 设备 11/11、主机 5/5，但关闭串口阻塞，总耗时 417 s。已改脚本：先写日志与结果，再在 5 s 限时线程里关闭端口后退出；改后复位场景 `afterreset2` 1.83 s 完成。原因未定位，不改 SelfTest。
- 等级 E2（单板多次运行）。未覆盖：安全模式/RESET FAILED 下的冒烟、Wi-Fi 未连接时的输出（预期 wifi 项 FAIL）。

## 2026-12-07 接手续审

- 后台H8已结束：`logs/h8_fault_20261207_200505/` 20轮800/800功能检查，原始6/7 FAIL；heap slope独立核算−24.6586 B/轮。第17轮瞬时下降后恢复，不证明持续泄漏，不删样本改分。零PF无法证明捕获完整，修正后的检查拒绝此日志。审查31。
- H9审查29修复：PF/PERF帧数与窗长逐条配对，缺PF失败；正式脚本核对每轮两个游戏start/stop，拒绝截断前缀。评分自测5/5；旧正式结果仍FAIL。
- H3审查30修复：提醒打开时拒绝runtime检查；`--exit-app`使用有提醒保护的退出命令。构建 `logs/h3_smoke_review_build_20261207.txt`；app SHA256 `bb7d2d89ee4ff9eb0ef28674adcc9ba8255fb457bacf4ecc524f64405f9b62c7`。空闲11/11，主机5/5；提醒负面测试保留alarm页、拒绝runtime检查，见 `h3_review_alarm_retry_20261207.txt`。第一次测试3秒参数被400拒绝，改用合法10秒后通过。
- 主机完整回归通过，`logs/h_remaining_host_review_20261207.txt`；工具测试6/6，`h_remaining_tools_review_20261207.txt`。

- H9 v2单轮预检 `logs/h9_review_preflight_20261207.txt`：9/12，只有时长/堆样本量三项按设计失败。67/67状态请求、提醒恢复与并发安装1/1、13/13调整后FPS窗口达标（最低27.6），PF配对/逐轮覆盖均通过。仅E2预检，不替代正式E3。

- 2026-12-07 22:14:48 Adelaide：正式H9 v2已启动（唯一一次重跑），PID58707，caffeinate防空闲休眠；最早23:19:48结束，需完成当前轮可能稍晚。构建/烧录HEAD `8dd11b9`，app SHA256 `bb7d2d89ee4ff9eb0ef28674adcc9ba8255fb457bacf4ecc524f64405f9b62c7`。stdout `Desk/logs/h9_v2_formal_20261207_221448.txt`；证据 `Desk/logs/h9_e3_20261207_221448/`；后台元数据 `build/h9_v2_background.json`。**运行中，不代表通过；串口由捕获子进程独占，期间不要烧录或运行其他串口脚本。** 完成看END expected=12与result.json；随后按任务7独立复核结果并归档，失败不自动重跑。

## 2026-12-07 23:36 正式H9 v2结果（已结束，不重跑）

- 固件 `8dd11b9`，app SHA256 `bb7d2d89ee4ff9eb0ef28674adcc9ba8255fb457bacf4ecc524f64405f9b62c7`；证据 `Desk/logs/h9_e3_20261207_221448/` 和 `h9_v2_formal_20261207_221448.txt`。
- **原始 END 11/12，整体 FAIL**，`error=null`，uptime增加3962秒、52轮。HTTP状态3454/3454、Wi-Fi3454/3454，提醒/恢复52/52、游戏中安装52/52；退出堆184008→183904 B，斜率−0.1 B/轮，min_free88140 B。
- 已捕获窗口按v2全部达标358/358，最低调整后27.3 FPS；原始330/358、最低1.3 FPS。**仅适用于已捕获窗口，不代表整个长测性能通过。**
- 第12项串口完整性失败：PF/PERF已捕获部分配对且无内部跳号，但仅dino start/stop 28/28、plane28/27，与52轮不符，连续尾段缺失。`capture.log`为空，不能确定主机USB驱动或设备输出哪一方导致；不声称已定位。HTTP uptime单调支持无复位，但缺失段无法用串口覆盖panic/性能。
- 按R-H-CAP与任务6规则保留失败、停止自动重跑。H9保持DEFERRED；后续需要用户决定是否换USB口/线或关闭主机节能后另行投入。真实手机/实体按键与LED/完全断电等用户验收仍待24清单；H8仍为原始6/7 FAIL。未push/PR/公网部署。


## 2026-12-08 · LED-L1 审查前证据（E1 / E2，不作包验收结论）

范围为 32 §2。启动时 `/dev/cu.usbmodem21201` 存在，`ping -c1 192.168.0.104` 1/1，分支 `feat/miniapp-platform`。未改 33、AGENTS、SelfTest 或 SD；无 git 写操作；未登记 32 §6 交接表。首页 `screens.cpp` 仍为基线 blob `282d5f54c4aa64095ae9d3c93fa5e5579db9c350`，保留 `{0,1,3,4,5,7}` 与 deliver 的即时更新。

实现：新增纯整数 `core/led_fx`；HAL 四层、Raw/持续底图与独立 Flash、隐蔽 Flash 也按时间到期、20 ms 限频、实际 RGB 变化才 show；读数为经过颜色档位、系统亮度和调暗比例后的 UI 槽位。物理映射仍 `(slot+2)%8`。设置允许 dim_level 高于 brightness，因此按比例计算后再饱和到 led_max，避免 uint8 回绕或越过亮度上限。仅实体边沿撤销调试；注入按键不撤销。计时提醒在 alarm_shown 第一次置位时设置 Alert，处理 R-C-ALARM L3 子项。

E1 命令与证据：

- `bash Desk/test/run_host_tests.sh`：`logs/l1_host_ratio_20261208.txt` 全套完成；led_fx 50782/50782，led_hal 36/36，runtime 157、games 24、timer 42、其余既有测试全绿。HAL 使用 FastLED/Arduino 桩覆盖四层抢占、Flash 后恢复、Raw 中断持续效果、隐蔽 Flash 到期、输出变化才 show、20 ms 限频、slot 映射、调暗/上限及零分母保护。这是 E1，不宣称硬件 FastLED 耗时。
- `perl -e 'alarm 1800; exec @ARGV' bash Desk/tools/build.sh`：`logs/l1_build_ratio_20261208.txt` 构建完成，app 1848800 B / 2621440，Chip ID 13 (ESP32-C6)，镜像校验有效。早期两次构建也保留在 `l1_build_*`，不替代最终镜像。
- `PORT=/dev/cu.usbmodem21201 bash Desk/tools/flash.sh l1_ratio_boot`：`logs/l1_flash_ratio_20261208.txt`，仅 otadata + app0，保留设置和应用，写后 hash verified。

最终 app SHA256（实际写到 0x10000 的文件）：

```text
d917536409e2dec0603347f8b9c2f9e12aabf51cca0ed8d14ad02df62504e3fa
```

merged SHA256 为 `44a355da8fa4cacca952479c6697a76762c7e871d3aff8d7d79cfd7170e19232`，不是本轮整片写入。最终启动 `logs/l1_ratio_boot_20261208_143535.log`：

```text
[MEM] ready free=194412 max_alloc=176116 min_free=194412 loop_stack_free=29348
```

相对计划基线 192204 是 +2208 B，绝对差超 2 KiB 160 B；R-LED-MEM。空闲堆更多不等于基线差值标准满足，不通过人为占堆来匹配。

E2 设备命令、原文与失败：

- `DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/test/l1_led_engine_test.py --tag ratio_20261208`，结果 `logs/l1_device_ratio_20261208.txt`，逐条原始串口 `logs/l1_led_serial_ratio_20261208.log`。逐个 :ledfx/:led 核对 Marker、Progress、Busy、Flash ok/bad、Alert、Breathe、off；通过 API 1 临时 test.l1raw 核对 Raw。覆盖 30 s 到点 top=alert 亮/灭、三个低层调暗、ALERT 不调暗、唤醒恢复、反馈覆盖并恢复 APP、静态输出 show 次数不增长。结束撤掉 debug、移除临时应用、恢复被改设置，计时 idle、回首页。
- 早期 `l1_device_first_20261208.txt` END 21/22 与 `l1_device_final_20261208.txt` END 25/26 都是 **FAIL**，各自唯一失败为 show_us ≤1000（max 2642 / 2688 µs）。名字 final 表示当时第二候选；最终候选以本节 app SHA 和 ratio 日志为准。未改指标或硬优化 FastLED。
- 第二候选 H3：`logs/l1_h3_result_20261208.txt` 与 `h3_smoke_l1_final_20261208_143324.log` 为设备 11/11、主机 5/5；最终候选结果另附于本节后续记录。
- 首页截图 `docs/device/l1_home_ring.png`（第二候选）已与基线 home_ring.png 的左上 CLOCK 512×512 区块比较；`logs/l1_home_compare_20261208.txt` 的差异 bbox `(4,4,120,32)` 仅是时间，y≥32 的像素完全一致。先用 ESP32 venv 比较失败（缺 PIL），改系统 python3 成功，没有安装依赖。目视也已核对圆盘和图标布局。
- `printf 'q\n' | ~/.venvs/esp32-c6/bin/python Desk/tools/led_visual_check.py`：`logs/l1_visual_tool_smoke_20261208.txt`，工具正常退出并撤 debug；只证明工具可运行，不构成人工视觉验收。用户自控节奏步骤见 24，R-LED-VISUAL。

最终补测结果在下方追加，独立审查前不登记交接、不自授“通过”。


最终 ratio 候选的设备结果为 **END passed=25 expected=26（FAIL）**；唯一失败是 `show duration <=1000us`，`show_us last=2356 max=2573 count=49`。其余 25 条观测成立；不能据此宣称整个 L1 通过。独立启动堆数值检查 `logs/l1_memory_check_20261208.txt` 也明确 FAIL（+2208 vs 2048）。

本包文件清单（不包含既有未提交的 screens.cpp/home_ring 基线，也不包含未修改的 32/33）：

- 设备代码：`DeskOS/src/core/led_fx.h`、`led_fx.cpp`（新增），`DeskOS/src/hal/leds.h`、`leds.cpp`、`DeskOS/src/ui/ui.cpp`、`DeskOS/src/sys/timer.cpp`、`DeskOS/DeskOS.ino`。
- 测试/工具（新增）：`test/host/led_fx_test.cpp`、`led_hal_test.cpp`、`test/host/led_stubs/Arduino.h`、`FastLED.h`、`test/l1_led_engine_test.py`、`tools/led_visual_check.py`。
- 文档：`docs/00_PLAN.md` §7/§10、`docs/06_EVIDENCE.md` 本节、`docs/16_TIMEBOX_AND_RISKS.md`、`docs/24_USER_ACCEPTANCE_CHECKLIST.md`。
- 本包日志：`logs/l1_*_20261208.txt`、`l1_*20261208*.log` 及 `h3_smoke_l1_*_20261208_*.log`；本包截图 `docs/device/l1_home_ring*.png`。较早候选、失败和缺依赖记录均保留。


最终候选补测已结束：

- `DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/test/h3_smoke_test.py --tag l1_ratio`：`logs/l1_h3_ratio_result_20261208.txt`、`logs/h3_smoke_l1_ratio_20261208_143731.log`，设备 `[SMOKE] END passed=11 expected=11`、主机 `[h3] END passed=5 expected=5`；runtime 启动 dino 30 帧、退出堆差 +0，无复位。
- 最终候选首页截图 `docs/device/l1_home_ring_ratio.png`；`logs/l1_screenshot_ratio_20261208.txt`、`logs/l1_home_ratio_prepare_20261208.txt`。系统 python3/Pillow 与基线 CLOCK 区块比较：`logs/l1_home_ratio_compare_20261208.txt` 仍仅时间差异 bbox `(4,4,120,32)`，其余像素完全一致。
- `git diff --check` 无输出；只读 hash-object 核实 screens.cpp 基线未变。未运行任何 git 写入、未改 32/33、未登记交接表。设备最终在 CLOCK 首页选择，计时 idle，test.l1raw 已卸载，亮度/调暗/LED 上限/倒计时设置恢复。

本轮在 14:26:30 Adelaide 开始，墙钟截止 15:26:30；收尾读时已为 15:31:18，超过约 5 分钟。前次 clock 为 14:37:05，最后截图时间为 15:30，中间空档原因未确定；累计 active time 约 17 分钟不替代墙钟约束。已停止进一步测试/实现，仅修正文档收口，记录 R-LED-TIMEBOX。等待另一个 agent 独立审查；所测 E1/E2 范围不替代实体颜色/流畅度（24）或 E3。最终遗留 R-LED-PERF、R-LED-MEM、R-LED-VISUAL、R-LED-TIMEBOX。


## LED-L1 审查后交接记录（2026-12-08）

审查文件 `34_LED_L1_REVIEW.md`：必须修复为零，结论“可以按时间盒带遗留交接”。无不同意或静默跳过项。逐项处置：性能、同条件内存基线、实体验收分别保留 R-LED-PERF/MEM/VISUAL；Flash 设计歧义记入 32 §7 U4 与 R-LED-DESIGN；额外边界测试因原时间盒耗尽记 R-LED-COVERAGE。R-LED-TIMEBOX 继续保留。

本轮只改文档，设备代码、测试、生成头与固件未变，因此无受影响主机/真机用例需要重跑，也未构建或烧录。沿用最终 ratio 候选：主机全套通过（led_fx 50782、led_hal 36），设备脚本 25/26 FAIL（show max 2573 µs），H3 设备11/11、主机5/5，堆差 +2208 B 的原 FAIL 保留。独立审查另在短路径全套主机测试退出0，见34；不把既有证据称作本轮新跑。

按用户授权对本包文件执行 `git hash-object -w` 并登记32 §6；包括生成头、日志、截图及审查文件。32 本身为避免自引用，登记的是写入交接行之前、已含 U4 的快照 blob；表格行明确标注，登记后32的最终文本由工作区文件保留。未执行其他 git 操作。此前“未登记/待审查”表述是原交付时状态，本节为最新状态。


## LED-L2a · 2026-12-08（审查修正候选，E1/E2）

L1 在32 §6 已交接且34/39允许带遗留继续；开工USB `/dev/cu.usbmodem21201` 与 ping `192.168.0.104` 均成功。范围仅32 §3；保留首页槽位映射和即时更新，不改33，不做git写入（最终登记时仅hash-object -w）。

实现：Screen::ledFx优先于marker，系统前台每轮更新；B长按200ms开始、系统600ms/App1000ms填满，触发Flash一次，提前松手撤进度。根首页和A无长按反馈。App灯开启时只画顶部2px金色细条，led_max=0恢复原屏幕完整提示。Timer运行/暂停分别Focus/Dim剩余进度，Idle仍marker1。

独立审查35首轮M1：total()不能直接读变化中的config。修正为当前阶段开始/切换时捕获total_，暂停恢复不变；Snapshot保存total_us，新Record使用magic v3并纳入checksum。旧RTC/NVS仍按旧checksum验证迁移。旧格式不包含原total，迁移只能以max(remaining,当前配置时长)安全重建一次，不能宣称旧百分比精确；新格式在改设置/重启后保留准确total。详见R-LED-TIMER-LEGACY。

E1：`bash Desk/test/run_host_tests.sh` 最终 `logs/l2a_host_final_20261208.txt` 全套通过，timer70（含配置变化、暂停、恢复、旧checksum样本/损坏拒绝/POD断言），led_fx50782、led_hal36、games24等均零失败。首轮48、第一次修正61的日志保留。审查者在独立新短路径另跑全套70/70，见35。

构建：`perl -e 'alarm 1800; exec @ARGV' bash Desk/tools/build.sh`，`logs/l2a_build_final_20261208.txt`：app1851984 B，Chip ID13、校验有效。`PORT=/dev/cu.usbmodem21201 bash Desk/tools/flash.sh l2a_final_boot`，`logs/l2a_flash_final_20261208.txt`：otadata+app0 hash verified，保留应用和设置。实际app SHA256：

```text
4bae1368b5e15b695f207f89d98ff1f9acf2964c22dc408b55e3a58a5cbe8287
```

`logs/l2a_final_boot_20261208_193956.log`：restore=rtc、ready free=194404；与L1同条件ready194412相差-8 B（不重新改写L1对192204的原FAIL）。

设备：`DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python -u Desk/test/l_led_test.py --tag l2a_final_20261208`，`logs/l2a_device_final_20261208.txt` 与 `logs/led_l2a_final_20261208.log`：**26/26**，核对6项循环、列表marker、首页B无反馈、时钟B部分进度/提前松手/长按Flash及返回、Dino部分进度/松手恢复APP、计时进度减少/暂停变暗/cancel恢复marker、LED=0全灭、暂停改时长后fraction不变且软重启后保持。最后计时idle、回CLOCK首页、设置恢复。

截图 `docs/device/l2a_final_20261208_app_hold.png`：顶部只有2px金条；`l2a_final_20261208_app_hold_led_off.png`：LED关闭后恢复“HOLD B TO EXIT”及屏幕进度。均已查看，不把游戏本身的说明文字当作系统overlay。实体颜色、顺畅度和暗屏首键待24用户自控步骤。

失败原样保存：首轮设备13/23，误与API并行导致相互改变前台，已停止API（进程退出143；`l2a_api_20261208.txt`为空，不能作通过证据），随后严格顺序执行；r2为22/23，早放B本应单击进入设置，脚本却假设仍在CLOCK，修正归位前提后r3为23/23。最终新增fallback和M1软重启检查后26/26。原失败日志和截图均不覆盖。

首候选API全套 `logs/l2a_api_r2_20261208.txt` **66/66**（uptime103→262，未重启），串口 `l2a_api_serial_20261208.log`；最终修正候选API正在顺序复跑，完成结果追加于下。API与灯环脚本不再并行。固件/软件证据E1/E2，不宣称E3或实体手感验收。


L2a最终修正候选API复跑完成：`logs/l2a_api_final_20261208.txt` **66/66**，uptime19→182、reset原因一致；`logs/l2a_api_final_serial_20261208.log`保留设备日志。未与灯环脚本并行。M1修正候选主机全套、26/26灯环脚本、LED开关两张截图与完整API回归均已运行，交独立审查35复核。

L2a独立审查35已完成，初审M1已关闭，最终结论“可以按时间盒带遗留交接”。本包按32§6登记最终文件与blob（32自身为登记前快照，避免自引用）；不改原失败记录。后续进入L2b。

## LED-L2b 功能实现（用户调整为功能优先、集中验证）

InstallActivity以独立短临界区提供一致快照，不等待持有整次安装的互斥锁。HTTP/内置/目录传入已知total；SYSTEM优先下载Progress，其次Busy，再屏幕灯语。seq完成时系统前台Flash两次，应用前台只日志。hal::ledFlash同层起点间隔1000ms，不足丢新请求且保留旧组；含回绕边界测试。设备l_led_test新增l2b部分，慢速上传成功/坏checksum/应用前台不干扰。此为实现记录，集中测试未跑，不预报通过；独立审查留下一阶段。

## LED-L3a 功能实现（集中验证待跑）

API2增加progress/busy/breathe/flash/stop，颜色/frac/周期/count有限值校验并截断，仍受led能力控制。设备平台填millis时间戳并映射APP层；主机替身记录调用和假时钟。set/fill/clear转Raw，flash保留底图；API1兼容，未来负例升级API3。发现mapk.py HOST_API与pkg.h kHostApi也是安装闸，已一并升2并让runtime引用同一C++常量，repo_test未来负例升3（32§7 U5）。02文档和API2测试fixture已更新；主机新增调用/错误/截断/Raw/flash/版本测试，设备l_led_test增加l3a模式。实现完成但集中测试未跑，不预报通过。


## LED-L2b / L3a / L3b · 功能优先的集中交付证据

用户在L2a交接后明确要求“首要完成功能，测试仅一轮，重复审查/测试留下一阶段”。已记入32执行调整：后续包顺序实现，集中测试；不新建36/37/38的独立通过结论。表中先登记的实现快照标“待集中验证”，收尾更新为最终功能与证据快照。除hash-object -w外无git写入，未push/部署、不改33、SelfTest或SD。

### L2b（实现19:45起，集中测试）

线程安全InstallActivity独立portMUX短临界区，读数不获取整次安装互斥锁；begin/write/done发布busy/got/total/seq/last_ok。HTTP/内置/目录传已知总量，SYSTEM优先Progress，其次Busy，再屏幕灯语；应用前台不显示系统安装状态，seq结果只日志。目录只有非空job_id的实际包下载才使用job_total，避免后续目录刷新继承旧下载总数而误显示满进度。

- `l_led_test.py --part l2b --tag l2b_20261208`：`logs/l2b_device_20261208.txt`，成功安装/坏checksum各3条PASS，串口`logs/led_l2b_20261208.log`有Progress→绿色/红色Flash。第三个前台场景因串口接收窗口80ms太短，在并发Flash写入时无即时响应而异常退出，整体该次不是PASS。
- 仅延长同一次:led请求的等待（不重发、不重置设备）；只复测受影响前台段：`--part l2b-foreground --tag l2b_fgfix_20261208`，`logs/l2b_fgfix_20261208.txt` **4/4**，所有采样top=app/raw，结果含`(app foreground, not shown)`。没有重跑已通过的安装/负例段。
- `DESK_HOST=192.168.0.104 python Desk/test/f_store_test.py --tag led_l2b_20261208`，`logs/l2b_store_20261208.txt`全套通过；四张`docs/device/led_l2b_20261208_f_store_*.png`使用新名称。脚本改为按源内置版本推导更新号，初始已装不同版本先保留数据恢复内置；不覆盖以前截图。原脚本本就包含删除Dino测试存档的场景，测试结束Dino为内置1.0.0，之后再正式升级1.1.0。
- Flash组间限制按33/39落实：同层起点间隔不足1000ms丢新请求、保留旧组、不排队；含999/1000边界与uint32回绕。集中HAL43/43；后续APP退出清理扩展后HAL46/46，见下。

### L3a（API2）

五个接口存在，finite检查与颜色/frac/period/count截断，仍需led能力；设备平台填写millis并映射APP，主机用假时钟记录。Raw操作终止持续底图，Flash保留底图，stop回保留Raw。API1兼容，未来负例改API3。实际发现额外两个安装闸（mapk.py HOST_API / pkg.h kHostApi），按32§7 U5一起升级2，runtime引用C++同一常量。新API无动态循环、仍由VM预算约束，驱动负责亮度和冷却。

- 设备`l_led_test.py --part l3a --tag l3a_20261208`，`logs/l3a_device_20261208.txt` **10/10**，原始`logs/led_l3a_20261208.log`：API2 fixture安装、progress/busy/breathe、绿/红Flash、恢复breathe、stop恢复先前Raw、clear全灭。最后卸载fixture，设置恢复、计时idle和CLOCK首页。
- 完整API在集中候选`4ef7642b0e769eabf0abccecaed5d1ef27f31b9e75718b542a0bc538182c01db`上只跑一轮：`logs/led_api_20261208.txt` **66/66**，uptime402→557，无复位；串口`logs/led_api_serial_20261208.log`。包括API3包拒绝，API1应用和存储/负载/并发安装回归。
- 工具测试`logs/led_tools_20261208.txt` **6/6**，API2新游戏包同时被Python与设备同源安装器接受；预存catalog.py未关闭文件的ResourceWarning保留，不影响本轮结果。
- 补APP所有者退出/重开时ledReset：清Raw/持续底图并取消旧一发Flash，防旧应用结果漏到新应用；不改Lua led.clear保留一次性Flash的语义。HAL46/46含清理与不清除冷却历史的断言。

### L3b（默认游戏）

两款源码1.1.0、API2、caps led；只在状态/事件/四档风险档位变化时调用LED。Dino ready金呼吸、play stop/clear、蛋绿闪、100分金闪、over红2、pause蓝呼吸。Plane相同ready/pause，金币金闪、crash清危险Raw后红3；距上下壁<12px，最近3槽分18/40/65/90四档红色，离开清除，暂停/恢复重置缓存避免漏恢复风险灯。没有改物理、随机数、计分、碰撞或绘制算法。

集中主机首轮`logs/led_final_host_20261208.txt`进程FAIL，仅新增rt用例4项失败：测试用了p/d/h/f等非设备按键，Runtime按a/b路由导致未走预期动作。改成真实A逐步驱动后只定点重跑rt（`logs/led_rt_fix_20261208.txt` **176/176**）。其余首轮组全部零失败；game相关改动只定点运行`logs/led_games_host_final_20261208.txt` **32/32**，原24个逻辑断言原样保留。HAL清理的定点`logs/led_hal_lifecycle_20261208.txt` **46/46**。没有重新跑未受影响的全套，不把原FAIL进程改写成退出0。

游戏调用测量：Dino52次、每100帧最高9；Plane692次、每100帧最高66。上限80个Lua LED函数调用/100帧（一次风险档位写3颗+clear最多4调用，约20次档位更新），拒绝每帧写灯；重启ready再跑100帧调用次数不增。Host64位Plane峰值97199/98304，设备采样65975/98304，不能把两者直接等同。

基线在L3a集中固件上、两款已装1.0.0各运行60s，`logs/led_games_before_20261208.txt`与`led_led_games_before_20261208.log`，PF连续：Dino均29.558、min29.3；Plane均29.633、min29.5。

显式API升级：`logs/led_upgrade_20261208.txt`，两包HTTP200，设备确认1.1.0/API2/led=true（原1.0.0），未改自动升级策略、未发布在线目录。升级后同样各运行60个主机单调秒，`logs/led_games_after_20261208.txt`、原始`led_led_games_after_20261208.log`：ready读数top=app/breathe。初脚本捕获均值Dino28.900（降0.658）、Plane29.328（降0.305）、捕获min≥28.3，原脚本印PASS。

**但不得把该性能结果整体写成通过**：发现PF序号缺口Dino6→178（171窗）、Plane199→274（74窗）；主机观察时间与设备时间存在空档，原因未确定。新增独立离线`logs/led_perf_capture_audit_20261208.json`，保留原文件不改分，补完整性口径后升级两款结果均FAIL。已把序号完整性检查加回perf工具；按用户只测一轮，不再自动重跑。后续R-LED-PERF-CAP，已捕获部分的FPS不代表缺失时段。

最终固件`logs/led_final_build_catalog_20261208.txt`：app1858320B/2621440、ChipID13校验有效；`logs/led_final_catalog_flash_20261208.txt`写后校验。最终app SHA256：

```text
256cde192b3f4e0b3f0296fad09785c76d84a76171664f9afe8180521c251b73
```

最后一处目录job_id判定修正只影响系统前台下载/目录Busy选择，不改应用渲染/灯效路径。完整API与API2设备证据来自前述集中候选；性能采样来自`fe5e9ae182d4df19e82402216caee647eb7b1f139f571cd3154d899065c805d5`候选，完整性失败保留。最终固件的e_games全套运行中，结果完成后追加；不冒充重复跑过完整API或性能。


最终固件游戏回归已结束：`DESK_HOST=192.168.0.104 caffeinate -i python Desk/test/e_games_test.py`，`logs/led_e_games_20261208.txt` **END all checks passed**（全套）。串口`logs/e_games_serial_20261208_203416.log`；两款各25s操控/暂停/恢复/长按退出、20次生命周期堆回归、更新保留最高分、卸载重装、并发状态轮询均完成，捕获窗口min Dino28.7/Plane28.6 FPS。该短测不替代前述缺口的60s对照，也不冒充E3。

脚本把Dino临时升级到1.1.1验证存档后，收尾保留数据恢复正式1.1.0；`logs/led_final_restore_20261208.txt`确认两款1.1.0/API2/led=true，临时LED fixture已删除，当前launcher、无前台应用、计时idle。设置恢复为原值；e_games按既定脚本会改动测试游戏存档，未触及SD。

后续包最终快照及全部对应源码/生成头/新日志/截图按32§6登记，审查栏明确“用户要求延期至下一阶段”，并非独立审查通过。L2b功能19:45起、L3a约19:49起、L3b19:57起，功能/测试及首次登记20:40左右完成；最终文档校正/映射核对时墙钟已21:19，文档收尾超过截止，记R-LED-TIMEBOX，不宣称全部收尾在一小时内；中间性能串口空档不改写为通过。最终遗留PERF（含并发安装show时延）、PERF-CAP、VISUAL、BUILTIN策略与延期独立审查。


## 2026-12-09 · 分级省电（E1 / E2，实体按键与电流待验）

用户确认：默认600秒不操作熄屏（机身Settings末项/手机可调，0关闭），熄屏后1800秒进入浅睡眠；Wi-Fi停止，保留界面，BOOT/PLUS配置为低电平唤醒。PWR无MCU控制脚，不能软件断电；C6深睡GPIO范围不包括9/18，因此按用户选择使用浅睡。运行计时器、未确认提醒、安装/目录传输阻止浅睡；提醒到时亮屏并保持可见。按键和手机计时/设置操作重置空闲；实体首次按下只唤醒。熄屏前5秒低亮蓝环收缩，休眠前10秒橙环收缩；启动蓝环/就绪短闪、唤醒蓝闪，尊重led_max=0。

实现文件：`core/idle_power.h`、`sys/settings.{h,cpp}`（schema2迁移，布局兼容）、`sys/net.{h,cpp}`（暂停/恢复）、`hal/display.{h,cpp}`、`ui/ui.{h,cpp}`、`ui/screens.cpp`、`DeskOS.ino`、`web/index.html`及生成`sys/web_page.h`。新增`test/host/idle_power_test.cpp`、`test/power_test.py`、`test/power_alarm_test.py`。构建生成器还运行了builtin_pkgs.h生成，未主动改变应用内容。

- `bash Desk/test/run_host_tests.sh` → `logs/power_host_20261209.txt`，整套exit0；新增14断言覆盖两段预告边界、关闭、抑制、活动取消与millis回绕。不重复主机全套。
- 构建日志`power_build_20261209_{r1,final,observe,release,activityfix}.txt`均成功；后续构建用于新诊断和实际修正，不是重复审查。最终app 1871728字节，C6镜像验证有效；最终SHA256：`3533fbf93e4141d3dc55515f69a2086b77e4866ff5a2669f97f37bc6576a71ac`。烧录日志`power_flash_20261209_activityfix.txt`，未清设置/应用。
- `DESK_HOST=192.168.0.104 python Desk/test/power_test.py` 首轮`logs/power_device_20261209_r1.txt`：迁移600秒、蓝/橙预告、LED全灭、唤醒蓝闪、实际入睡、网络恢复且uptime增长均有成功证据；熄屏/亮屏即时HTTP缓存断言失败，USB睡眠后旧串口句柄丢数据，睡眠返回日志断言失败并截图超时，进程exit1。原始`logs/led_power_20261209_101243.log`保留。
- 仅受影响场景`power_test.py --followup` → `logs/power_device_20261209_followup.txt`：熄屏/亮屏断言通过，重开串口后`stage=0 off=0 backlight=80 sleeps=1 result=0 cause=4`（定时唤醒）确认真实浅睡成功，恢复截图`docs/device/power_20261209_101508_resumed.png`；运行计时抑制睡眠通过。随后发现取消运行计时后可立刻入睡，导致串口再掉线，进程exit1，未掩盖。
- 修正手机TimerCmd/SettingsChanged调用wake，并防诊断定时唤醒标志在用户取消后残留；启动先读取LED上限。仅复测相关取消/提醒：`DESK_HOST=192.168.0.104 python Desk/test/power_alarm_test.py`，`logs/power_device_20261209_activityfix.txt` 4/4通过；截图`docs/device/power_alarm_20261209_101655_alarm.png`。
- 诊断`:power-status`读取上次睡眠结果/次数/原因及当前背光；`:power-test off|sleep`只加速本次空闲，不改设置；sleep测试额外设置2秒定时唤醒，不用于声称实体按键验证。普通路径没有定时唤醒。

物理BOOT/PLUS唤醒、首键不误操作、启动/预告观感、电流与续航留在24和R-PWR-*；未做独立审查、长测、SD访问、git操作。

- 机身设置定点检查`logs/power_settings_20261209.txt`：新行显示Screen off 600s（截图`docs/device/power_settings_20261209.png`），按A保存为900秒，HTTP读取验证成功，再恢复600秒；2项通过。

## 2026-12-12 开机灯环与应用内退出提示

- 开机灯环被遮住：`setup()`结尾`ledReset(LED_FEEDBACK)`让FEEDBACK层成为"开着的全黑Raw"，挡住SYSTEM标记和应用灯，直到第一次长按B或进入熄屏预告才恢复（用户报告"要返回一次灯才亮"）。改为`hal::ledBootDone()`：清空后把FEEDBACK设为Off（透明）再闪一次。主机`led_hal_test`新增开机收尾用例（旧实现3项失败，新实现51项全过）；设备上RTS复位后不按键，`:led`为`top=system fx=marker`（修复前为`top=feedback fx=raw`、8颗全黑），见`logs/hold_exit_20261212.txt`。
- 应用内按住B的2 px顶部金条：用户认为是灯环接管后遗留的屏幕提示，决定去掉（33第77行已改）。灯开着时屏幕不画退出提示，只由灯环显示；`led_max = 0`仍显示"HOLD B TO EXIT"和进度条。`Desk/test/hold_exit_test.py` 12/12（截图`docs/device/hold_exit_20261212_led_on.png`、`_led_off.png`），`home_ring_test` 28/28。
- 自定义SDK所在的`/tmp/c6desk-toolchains`被macOS定期清理清空，已用`build_sdk.sh`在`~/Library/Caches/c6desk-toolchains`重建，`build/desk_sdk_path`随之更新。

## 2026-12-12 · 双星接力 co-op P0–P5（E1 / E2，S3 双机待验）

实现、测试、烧录与全部失败记录见 [43](43_COOP_EVIDENCE.md)；协议契约 [42](42_COOP_PROTOCOL.md)；S3 指南 [41](41_S3_COOP_PORTING_GUIDE.md)；遗留风险 16 的 R-COOP-*。本节只作索引，不重复数据。附带修正：`:smoke` 的 settings 检查改为 schema 2（P-IDLE 起的陈旧断言，基线 10/11 → 11/11）。

## 2026-12-13 至 12-15 · 电源与唤醒体验（E1 / E2；与 S3 同轮）

完整证据、玩家操作表、哈希与回滚写在 S3 仓库 `docs/13_POWER_UX_EVIDENCE.md`（审核与根因在 `docs/12`），日志在 S3 仓库 `logs/power_ux_20261213/`。本节只列 C6 的要点。

- 9319345 / 33b2bd1：USB 主机（3 s 内有 SOF）在时不浅睡，只熄屏；唤醒先亮灯、亮屏，再恢复 Wi-Fi；极短唤醒按压不再吞掉下一次按键；`:power-test sleep [1-60]|idle-sleep`；启动时间线进入 `:power-status`。真实空闲 30 min 两次都被拦下（`light sleep held off`）。
- **82c8915：浅睡唤醒后背光亮、画面黑（C6-6）**。SDK 的 `CONFIG_ESP_SLEEP_GPIO_RESET_WORKAROUND=y` 在浅睡时隔离所有焊盘，LCD RST/CS 等输出因此悬空。修复：浅睡前对 LCD、背光、SD 片选和 LED 数据共 8 个输出清除 `SLP_SEL`；`:power-status` 读回 `sleep_isolated`（首次睡眠前 0xbf，睡眠后 0x00）。修复前用户 3 次目视都是黑画面（CPU、按键、LED、网页仍在工作）；修复后 1 次目视为正常桌面。**12-09 一节的“唤醒恢复”用的是画布截图，截图看不到面板，不能作为画面证据**；本文件第 120 行的无响应和 power-on 复位可能同源，未确定。
- ffc6481 `:power-test keep <hex>`（诊断，开机恢复 0xff）；17063ed 睡前 flush，使 `[POWER] light sleep` 行完整。
- 设备：`Desk/test/power_usb_test.py` r2 16/17、r3 18/19（睡前行被截断）、r4 19/19；`power_sleep_usb_trials.py` 10 次浸泡全部按时唤醒、0x00、122 ms，但串口有 2 次失效（入睡时端口断开，需要复位）；`power_wifi_resume.py` 显示唤醒后 3.04–3.10 s Wi-Fi 恢复。
- 板上 app `01ebf12efd08e4ca5240b1278905b48c6f33b85255e97e8428b6fa98704dfaa9`（17063ed）只写入 app0，回读一致，NVS 和文件系统保留。
- 待用户：自然浅睡后用 PLUS 和 BOOT 唤醒的画面目视；PWR（ECJ23001）插 USB 长按和电池下的行为（插 USB 短按无反应，1 次）。
- 用户离开后（2026-12-15，自主）：**d50b28f：浅睡后 USB 串口只收不发（C6-7）**。IDF 在浅睡中关掉 USB Serial/JTAG；Mac 有时在睡眠中复位端口、重新枚举，之后 HWCDC 已提交的包丢了 WR_DONE（`EP1_CONF.data_free=0`，IN 端点 1 为空，state 1），主机一直轮询，设备一直 NAK，只能复位。OpenOCD 在失效现场写一次 WR_DONE 即不复位恢复。固件现在检测到这一状态持续 300 ms 就自动补发，并在 `:power-status` 中计 `usj_kicks`。修复前，端口复位 6 次全部失效；修复后 58 次强制睡眠中端口复位 7 次，全部自行恢复，每次 `usj_kicks` 恰好加 1，其余 51 次计数不变。
- **10c5316**：`otaConfirmIfPending()` 原先每帧都映射、解除映射 otadata，改为每次开机只读一次。起因：一次 OpenOCD 只读探测期间出现 IDF 断言 `spi_flash_munmap: invalid handle, or handle already unmapped`（调用链来自 loopTask 栈：`loop` → `otaConfirmIfPending` → `read_otadata`），原因未确定。之后不再对运行中的 C6 挂 OpenOCD；接 GDB 时 OpenOCD 会做 JTAG CPU 复位。
- 板上 app 现为 `f80676ed3602609b02e4ad4e70c65f53aec1252d2a0c4633f09833c348ac3e52`（10c5316，只写 app0，回读一致，备份 4917a1c9…）。`power_usb_test.py` 19/19，主机测试全过。
- 用户在场（2026-12-15 18:00 至 12-16 00:25 ACDT）：自然浅睡后 PLUS、BOOT 各唤醒 1 次，“马上亮，画面正常”，`cause=7`、亮屏 122 ms、`sleep_isolated=0x00`。两次浅睡都由 Mac 睡眠引起：Mac 只睡 65 s，C6 就入睡，醒来后串口和 Wi-Fi 都没了，直到按键。12-15 23:00 拔插 USB 2 s 未复位：这块 C6 接着电池。
- **c5c3eb8 / 0b7a409：接电脑常亮（用户需求）**。USB 主机在、屏幕亮着时，每帧刷新最后操作时间：亮屏不自动熄、不浅睡；主机消失即从此刻重新计时，Mac 打盹不再让空闲已久的板子立刻浅睡；主机回来不点亮黑屏。第一版在主机回来时亮屏，Mac 睡眠时约每 15 min 的后台唤醒反复点亮屏幕，整夜大部分时间亮着，用户于是选了 0b7a409 的规则。加速空闲测试（`:power-test off|idle-sleep`）在下一次按键前不受此规则影响；`:power-status` 增加 `usb_keep_lit`。真实空闲 12.7 min 一直 `stage=0`；`power_usb_test.py` 20/20（两版各一次）。
- **主机侧发现（C6-9）**：强制睡眠中打开端口，macOS 复位端口并给睡着的 C6 分配地址，约 8 s 内失败 8 次后判定 “persistent enumeration failures”，禁用该口，直到重插；板子本身正常。固件无法修复。4800b19 把 `power_usb_test.py` 中“睡眠中跑 esptool”改为可选（`--esptool-in-sleep`），端口不回来时如实记录。
- 板上 app 现为 `652003e5786fab398a6db58caf01f2df897ccea7f26a423874d269200234aaca`（0b7a409，2026-12-16 00:20 ACDT 只写 app0，回读一致，备份 9a2a01fa…；中间版 fddf7ddc…（c5c3eb8）于 12-15 22:56 写入，备份 4e688e44…）。主机测试全过。证据目录：S3 仓库 `logs/power_ux_20261213/human-r8`、`usblit-r9`、`usblit-r10`。
- 先前记录的“串口停滞约 8 分钟后自行恢复”，以及一次 655 s 的写入，是 Mac 维护睡眠（`pmset -g log` 时刻吻合），不是 C6 的问题。
