# 26 · 剩余工作执行计划（交给独立 agent）

写于 2026-12-07 18:40 Adelaide，基于 HEAD `5ea7ccf`（分支 `feat/miniapp-platform`，未 push）。执行者不需要读这份计划之前的对话；需要的事实都在本文和下列文件里。

## 0. 先读（约 10 分钟）

| 文件 | 用途 |
|---|---|
| `CLAUDE.md`（仓库根） | 板子引脚、烧录方式、SelfTest 约定（**不要调试 SD，不要改 SelfTest**） |
| `Desk/docs/00_PLAN.md` §6、§7、§10 | 阶段范围、验收矩阵（状态与证据列）、变更记录 |
| `Desk/docs/06_EVIDENCE.md` | 每阶段证据原文 |
| `Desk/docs/16_TIMEBOX_AND_RISKS.md` | 时间盒规则、全部遗留风险 R-* |
| `Desk/docs/05_TESTING.md` | 测试命令、H9 正式长测的判定标准 |
| `Desk/docs/25_HANDOFF_STATUS.md` | 上一位执行者的交接（H9 结果 10/11） |
| `Desk/docs/18_PHASE_B_REVIEW.md` | 独立审查文档的格式样例 |

## 1. 必须遵守的规则

1. **每项工作 1 小时预算**（用户规则）。到时仍未解决：在 `16` 写清证据、风险、后续测试或"建议移除该功能"，然后继续下一项，不要无限排查。不改验收指标，不把失败写成通过。
2. 每个交付按顺序：实现 → 测试并存证据（`Desk/logs/`、`Desk/docs/device/`） → **另一个独立 agent 审查**（实现者不给自己最终通过结论） → 按审查意见修正 → 在本分支提交（提交信息写证据等级 E0–E3 和遗留项）。
3. **不 push、不开 PR、不合并、不做公网部署**，除非用户明确同意。`AGENTS.md` 是用户的未跟踪文件：不改、不提交；永远不要 `git add -A` 或 `git commit -a`。
4. 设备：`/dev/cu.usbmodem21201`，Wi-Fi 地址 `192.168.0.104`。脚本一律用 `DESK_HOST=192.168.0.104`（`c6desk.local` 每次请求多约 5 s）。Python 用 `~/.venvs/esp32-c6/bin/python`。同一时间只能有一个程序占用串口；长测运行时不要烧录。
5. 设备步骤前先确认 `ls /dev/cu.usbmodem*` 和 `ping 192.168.0.104` 都正常；都不通时请用户重插（必要时按住 BOOT 插入），不要排查硬件。
6. 构建：`bash Desk/tools/build.sh`；烧录：`bash Desk/tools/flash.sh <日志名>`（只写 app0 并把 otadata 设回 app0，保留设置与应用）。记录 `build/DeskOS/DeskOS.ino.bin` 的 sha256。
7. 局域网目录服务用 `/usr/bin/python3` 运行（它在 macOS 防火墙允许列表里；venv Python 不在，会弹窗）。签名私钥 `build/catalog_key.pem` 不入库，不要输出其内容。
8. 每完成一项就更新 `00 §7` 对应行、`06`、`16`，并在 `25_HANDOFF_STATUS.md` 追加一行时间与结论。

## 2. 任务（按顺序；第 1 项与第 2–4 项可以并行）

### 任务 1：补做 G 与 H 的独立审查（只读，约 40 分钟）

原因：G（`8dd73ce`）与 H（`8dd73ce` 中的 OTA、`e380144`、`25ffa39`、`5ea7ccf`）提交时没有独立 agent 审查（原审查 agent 因额度上限中断，没有产出 `23_PHASE_G_REVIEW.md`）。

1. 由**不参与后续修改**的 agent 执行。快照：`git archive 5ea7ccf | tar -x -C /tmp/c6r-gh`（路径要短：`games_test` 的 `app_dir` 只有 96 字节，长路径会让它误报失败）。核对快照文件数与 `git ls-files | wc -l` 一致后再开始。
2. G 审查范围：`Desk/DeskOS/src/core/catalog.*`、`src/sys/catalog.*`、`src/ui/catalog_screen.cpp`、`src/ui/store_screen.cpp` 的 "Online catalog" 行、`web.cpp` 的 `/api/catalog*`、`Desk/tools/catalog.py`、`catalog_server.py`、`Desk/test/host/catalog_test.cpp`、`test/g_catalog_test.py`、`logs/g_*`。重点：先验签后解析、seq 防回滚只在验签通过后写 NVS、以签名 SHA-256 作为安装期望值、截断/超时/非 200 处理、`setMessage` 不把外部字符串当格式串、netjob 栈（run1 8 KB 溢出 panic，run2 16 KB 余量 8264 B）。
3. H 审查范围：`src/sys/ota.*` 与 `/api/firmware`、60 s 确认窗口与回滚证据、`tools/e3_run.py` 与 `05_TESTING.md` 的判定是否与 H9 结果一致、H2 66/66、H6 预跑、`24_USER_ACCEPTANCE_CHECKLIST.md`。
4. 主机测试可在快照里跑：`OUT=/tmp/c6r-gh/host-build bash Desk/test/run_host_tests.sh`，然后 `OUT=/tmp/c6r-gh/host-build ~/.venvs/esp32-c6/bin/python Desk/test/tools_test.py -v`。审查者不碰串口、不向设备发请求、不烧录、不做 git 操作。
5. 产出 `Desk/docs/23_PHASE_G_REVIEW.md` 与 `Desk/docs/27_PHASE_H_REVIEW.md`（格式同 18）。结论二选一：可以按时间盒带遗留提交 / 提交前必须修复（文件:行号与失败场景）。审查文本边写边保存到文件，额度中断时不丢失。
6. 若有"必须修复"项：由执行者（不是审查者）修复，原审查者或新审查者复核后提交；文档类修正可在同一提交里完成。

### 任务 2：修复"慢应用拖垮手机接口"（约 1 小时）

现象（2026-12-07 已在设备上复现，未写进文档）：一个合法但每帧 150 ms 的应用（`api_test.py` 的 `test.busy`）运行时，`/api/status` 每次 2–4.5 s，偶尔超过 30 s（H2 首次全套因此中断）；应用退出后立即恢复到 84 ms。原因：HTTP 服务任务优先级 1（`web.cpp` `cfg.task_priority = 1`），低于 loop 任务的 2（`DeskOS.ino` `vTaskPrioritySet(nullptr, 2)`）；loop 每帧只让出约 5 ms。上一位执行者记为"原因未知"。

1. 先在 `16` 新增 R-H-HTTP（上述证据），在 `06` 补一段。
2. 建议修法：在 `DeskOS.ino` 的 `loop()` 中把固定让出时间改为"长帧后让出帧长的四分之一"，只在前台应用单帧 update+draw 超过 40 ms 时生效（正常游戏帧 < 15 ms，不受影响）：
   ```cpp
   uint32_t background_ms = sys::installBusy() ? 2 : 5;
   {
       const rt::Runtime &r = app::runtime();
       if (r.state() == rt::State::Running) {
           const uint32_t frame_ms = (r.stats().update_us_last + r.stats().draw_us_last) / 1000;
           if (frame_ms > 40 && frame_ms / 4 > background_ms) background_ms = frame_ms / 4;
       }
   }
   ```
   不要提高 HTTP 任务优先级（A 阶段为保护帧时间而降到 1，改它会影响 A6/H9）。
3. 验收：写 `Desk/test/h_busy_latency_test.py`：安装并运行 `test.busy`，连续 60 次 `/api/status` 记录耗时，**p95 < 500 ms 且无超时**；然后运行 `Desk/test/e_games_test.py`，两款游戏每个窗口仍 ≥ 25 FPS。证据存 `logs/h_busy_*`。
4. 独立审查 → 提交。

### 任务 3：H9 帧率不达标的分析（先只读，约 1 小时）

H9 正式 65 分钟长测：10/11 通过；只有第 11 项失败：589 个 5 s 窗口中 544 个 ≥ 25 FPS（92.36%，门槛 95%），最低 1.0 FPS。证据：`Desk/logs/h9_e3_20261207_103211/`（`serial.log`、`rounds.jsonl`、`status.csv`、`result.json`）与 `h9_formal_20261207_103211.txt`。

1. **只读分析已归档日志，不重跑**：把每个低于 25 FPS 的 `[PERF]` 窗口按时间对齐到同一时段的事件，分类：(a) 计时提醒覆盖层使应用处于暂停（设计行为，暂停期间帧数本来就少）；(b) 游戏中安装/写 Flash（已知风险 R-A6）；(c) 计时 NVS 检查点（R-C-NVS）；(d) 启动/退出时的残缺窗口；(e) 其他。输出一张表（类别、窗口数、最低 FPS、例子时间点）存 `logs/h9_fps_analysis_20261207.txt`。
2. 按结果决策，写进 `16` 与 `00 §10` 变更记录：
   - 若低窗口主要是 (a)/(d) 这类"应用没在跑"的测量口径问题：**已归档的这次仍然是 FAIL**；可以为**之后**的运行修订判定（例如排除应用处于暂停状态的窗口，或只统计应用整窗运行的窗口），修订前写明理由与版本，不追溯改旧结果。
   - 若主要是 (b)/(c)：属于真实性能问题。在 1 小时内可选：降低游戏中安装的写入节奏，或采用 R-A6 已列的移除方案"前台应用运行时拒绝安装、退出后再装"（需在产品说明写明）。超出预算则记录并转为用户决定。
3. 如需改代码：同任务 2 的流程（测试 → 独立审查 → 提交）。

### 任务 4：H3 设备自动冒烟（约 1 小时）

矩阵 H3 要求串口输出 `END passed=N expected=N`，目前没有实现。

1. 在 `DeskOS.ino` 的串口控制台增加 `:smoke` 命令（只读或可自清理），至少检查：appfs 已挂载且有剩余空间；设置可读；两款内置游戏已安装；用内置游戏启动运行时、跑约 30 帧后停止且堆回到起点 ±1 KB；计时服务状态可读；Wi-Fi 状态；目录服务已启动；OTA 当前槽位为 valid。每项打印 `[SMOKE] PASS/FAIL 名称 细节`，最后 `[SMOKE] END passed=N expected=N`。
2. 主机脚本 `Desk/test/h3_smoke_test.py` 通过串口发送命令并解析结果，日志存 `logs/h3_smoke_*`。
3. 测试 → 独立审查 → 提交。

### 任务 5：H7/H8 的范围对照（约 30 分钟，可能无需写代码）

1. 列出已有证据能覆盖的部分：H7 生命周期（H2 中 30 次启动/退出、E5 20 次、H9 52 轮）；H8 坏包/坏脚本/资源耗尽/安装中断（A5、H2 负面组、F/G 故障注入）。
2. 对照 `00 §7` H7/H8 的要求写出缺口；若缺口可用现有脚本在 1 小时内补跑就补跑，否则标 DEFERRED 并写原因。不要把 E2 单项证据写成 E3。

### 任务 6：正式 H9 重跑（65 分钟，仅在任务 2/3 的修改提交之后）

1. 若任务 3 修订了判定，必须在开跑前写入 `05_TESTING.md` 并提交。
2. 烧录 HEAD 构建，记录 app sha256，然后 `caffeinate -i` 下运行 `DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/tools/e3_run.py --minutes 65`。期间不要烧录或占用串口。
3. 结果原样归档；无论通过与否都提交证据并更新 `00 §7 H9`。失败不自动无限重跑（最多再跑一次，且需说明改了什么）。

### 任务 7：H 收尾审查与交接（约 30 分钟）

1. 由独立 agent 审查任务 2–6 的提交与证据，产出或追加 `27_PHASE_H_REVIEW.md`。
2. 更新 `25_HANDOFF_STATUS.md`：每个矩阵项的最终状态，哪些是 E3/E2/E1，哪些 DEFERRED/TODO 以及原因。
3. 把仍需用户的项整理成一条消息交给用户（见第 3 节），不要自行代替。

### 可选任务 8：低风险遗留批量处理（每批 1 小时，任务 1–7 完成后再做）

按价值排序：R-C-M1（空闲时改计时参数后显示旧时长；修法已写在 `16`）、R-D-TZ（TZ 名称 ≤10 字符、错误提示缓冲区 48→64）、R-F-LOW（商店按 id 保持光标、`bi_removed` 读改写放进锁内）、R-G-CAT（"HTTP -1" 改为"无响应/连接中断"）、R-C-ALARM（提醒被静默确认时打日志）。每批：修复 → 主机/设备测试 → 独立审查 → 提交。

## 3. 必须由用户完成或决定的事（执行者只做准备，不代替）

- `24_USER_ACCEPTANCE_CHECKLIST.md` 的全部步骤：真实手机配网/配对/上传（D1、H4、F2）、实体按键与 LED（C2、E3、H5）、完全断电恢复与安装中断电（C4、C5、H10）、错密码/断网（D4、D5）、恢复出厂并重新配网（D6，需要用户输入 Wi-Fi 密码）。执行者提前准备：打包 `Desk/apps/counter` 的 .mapk、启动局域网目录服务、开串口只读记录。每步由用户自行推进，不设时间窗口；用户说"通过"时先对照串口日志再记录。
- G7 公网目录部署：未经同意不做。
- push 分支、开 PR、合并到 main：需用户明确同意；PR 描述应列出每阶段证据等级与全部遗留项，不写"all accepted"。
- 交付前是否清理设备上的测试应用（`test.bench`、`demo.counter`、`test.e3counter`）。

## 4. 停下来问用户的情况

- 板子连续两次 USB 与 Wi-Fi 都不通；
- 修复需要改动验收指标本身（不是为之后的运行修订口径）；
- 需要公网、push、删除用户数据或恢复出厂；
- 任一项超出 1 小时且下一步需要在"继续投入"和"移除功能"之间做产品选择。

## 2026-12-07 22:15 接手续审进度

| 任务 | 状态 | 证据/剩余 |
|---|---|---|
| 1 G/H独立审查 | 已提交 | 3026d51，文档23/27 |
| 2 慢应用HTTP | 已提交 E2 | 9b39409，审查28 |
| 3 H9分析/未来判定v2 | 完成并复核 | 审查29；旧10/11 FAIL不变；补PF/PERF配对与逐轮覆盖 |
| 4 H3自动冒烟 | 完成并复核 E2 | 审查30；新镜像空闲11/11，提醒保留负面测试 |
| 5 H7/H8范围 | 已审查 | 审查31；H7所测路径E3，H8原始6/7 FAIL，不删异常样本；满盘E1、断电待用户 |
| 6 H9正式重跑 | 预检后启动 | 只跑一次65分钟，结果原样保留 |
| 7 收尾交接 | 等正式结果 | 真手机、实体按键/LED、断电仍待用户 |

AGENTS.md未改未提交；不push/PR/公网部署。SelfTest与SD未改。

- 2026-12-07 22:14:48 Adelaide：正式H9 v2已启动（唯一一次重跑），PID58707，caffeinate防空闲休眠；最早23:19:48结束，需完成当前轮可能稍晚。构建/烧录HEAD `8dd11b9`，app SHA256 `bb7d2d89ee4ff9eb0ef28674adcc9ba8255fb457bacf4ecc524f64405f9b62c7`。stdout `Desk/logs/h9_v2_formal_20261207_221448.txt`；证据 `Desk/logs/h9_e3_20261207_221448/`；后台元数据 `build/h9_v2_background.json`。**运行中，不代表通过；串口由捕获子进程独占，期间不要烧录或运行其他串口脚本。** 完成看END expected=12与result.json；随后按任务7独立复核结果并归档，失败不自动重跑。

## 2026-12-07 23:36 正式H9 v2结果（已结束，不重跑）

- 固件 `8dd11b9`，app SHA256 `bb7d2d89ee4ff9eb0ef28674adcc9ba8255fb457bacf4ecc524f64405f9b62c7`；证据 `Desk/logs/h9_e3_20261207_221448/` 和 `h9_v2_formal_20261207_221448.txt`。
- **原始 END 11/12，整体 FAIL**，`error=null`，uptime增加3962秒、52轮。HTTP状态3454/3454、Wi-Fi3454/3454，提醒/恢复52/52、游戏中安装52/52；退出堆184008→183904 B，斜率−0.1 B/轮，min_free88140 B。
- 已捕获窗口按v2全部达标358/358，最低调整后27.3 FPS；原始330/358、最低1.3 FPS。**仅适用于已捕获窗口，不代表整个长测性能通过。**
- 第12项串口完整性失败：PF/PERF已捕获部分配对且无内部跳号，但仅dino start/stop 28/28、plane28/27，与52轮不符，连续尾段缺失。`capture.log`为空，不能确定主机USB驱动或设备输出哪一方导致；不声称已定位。HTTP uptime单调支持无复位，但缺失段无法用串口覆盖panic/性能。
- 按R-H-CAP与任务6规则保留失败、停止自动重跑。H9保持DEFERRED；后续需要用户决定是否换USB口/线或关闭主机节能后另行投入。真实手机/实体按键与LED/完全断电等用户验收仍待24清单；H8仍为原始6/7 FAIL。未push/PR/公网部署。
