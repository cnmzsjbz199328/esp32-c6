# 44 · 双星接力 P0–P5 独立审查

日期：2026-12-12（Adelaide）。审查者：独立 agent，未参与 40 的实现。范围：分支 `feat/miniapp-platform`（基线 `19fde80`）工作区中 P0–P5 的全部改动：`core/coop/`、`sys/coop_link.*`、`ui/coop_screen.cpp`，以及 `net`/`ota`/`ui`/`screens`/`DeskOS.ino` 的改动；主机测试、`coop_peer.py`、`coop_device_test.py`；42、43（含新增 §0）、41，以及 05/06/16/README 的增补。审查依据是计划 40 的 §1–§7（重点是 §5 协议约束和 §6 完成标准）。

## 结论

**可以提交，带遗留。** 必须修复：无。

- 43 中的证据声明都已按原始日志逐条核对，数字一致。失败和中止的轮次都保留了原样，没有改判。所有模拟、练习伙伴、USB 测试链路和注入按键都如实标为 E1/E2，没有出现双机或 duo 成绩：所有 co-op 日志中 `record=duo` 都是 0 次。
- **P6（真实 S3 双机）仍为 PENDING。** 本次没有任何空中接收，r3 的无线模式下 `rx_queued=0`，所以不能写成联机通过。最终状态只能写"C6 已验证范围 + S3 待验"。
- 代码审查发现 4 项**建议修复**（F1–F4），都已在主机上用未修改的核心复现。它们都不会导致崩溃、状态分叉或数据损坏，主控也都会收敛；但 F2 和 F4 违背了 40 §5 的"不因丢包判玩家失败、来不及就冻结/重同步"，F3 会把实体按键在窗口末端的有效按下判成 MISS。F1–F4 涉及共享核心或 C6 输入时序，**应在 P6 开始前（S3 复用核心之前）修复**；F3 还应在用户实体试玩之前修复。

## 交接核对

- 工作区与交接清单一致：13 个已跟踪文件被修改；新增 `core/coop/` 10 个文件、2 个适配层文件、3 个主机测试、fixture、2 个工具、42/43、截图和日志。`AGENTS.md`、`coop_handoff/`、40、41、`tools/link_coop_s3.py` 在 P0 时就已存在且未跟踪（43 §1 有记录）。
- `logs/coop_hashes_20261212.txt` 中的值逐一复算一致：核心树 `39407dfe…cad76da`、10 个核心文件、fixture `57d8706c…`、3 个适配层文件。也就是说，审查时的源码就是 r3 固件的源码。
- 40 中执行者只在文首追加了一行"执行状态"，正文未动。那一行写着"尚无独立复核"，可在本审查后更新。
- `coop_handoff/` 中的 5 个相对软链接都有效。41 和 README 都明确写了 P6 待验。

## 独立验证

| 项 | 命令 / 方法 | 结果 | 证据 |
|---|---|---|---|
| 主机测试（E1） | `bash Desk/test/run_host_tests.sh` | 全部通过，用时 19.5 s。coop_wire 167、coop_game 96、coop_session 289，0 失败。故障矩阵 100/100 通关（3 局安全暂停），突发断网 20/20（16 局安全暂停）；哈希核对 0/7887、0/2614 不一致；配置哈希 `de6629fd` | `logs/coop_review_host_tests_20261212.txt` |
| 第二套解码器（E1） | `python3 Desk/tools/coop_peer.py --selftest` | 15 个正样例 + 7 个负样例，0 失败 | `logs/coop_review_build_selftest_20261212.txt` |
| 构建可复现（E1） | `OUT=<scratch> bash Desk/tools/build.sh`（不覆盖 `build/DeskOS`） | app SHA-256 `ad85ee58…0d0ec1`，**与 r3 逐字节一致**；Chip ID 13，1 942 640 B，占 0x280000 槽的 74%；0 条告警；生成器未改动任何已跟踪文件 | 同上 |
| P0 基线与备份 | 比对 `build/backup/coop_p0_20261212/` | app0 备份的前 1 871 856 B 与 `baseline_app_19fde80.bin` 相同（`54bf2760…`）；r3 备份 image-info 显示 Chip ID 13、校验有效；分区表中 app0/app1 都是 0x280000 | — |
| 烧录与启动 | 读日志 | otadata 与 app0 写入，两次 "Hash of data verified"；从 app0 启动，619 ms；ready 时空闲堆 172 448 B | `coop_p5_flash_r3_*.txt`、`coop_p5_r3_boot_*.log` |
| 练习 #5 长测 | 自写解析脚本，直接读 `serial.log`，不读 cpf.json | 540 个 `[CPF]` 窗口，序号 0–539 连续；全部窗口 ≥29.1 FPS，中位 30.4。纯游戏窗口 255 个（RELAY 30、BRIDGE 225），全部 ≥29.1。游戏窗口 render 最大 2.54 ms，flush 最大 11.4 ms。19 局成绩（RELAY 10、BRIDGE 9），全部为 practice；无复位；最大块 143 348 B 不变；主机侧最长间隔 40 s | `coop_p5_r3_soak5_20261212/serial.log` |
| 练习 #1–#4 | 同上 | #2 的缺口确实存在（515→588、611→613）。测试脚本对 #2 打印了 PASS，43 改判为"不作为帧率证据"，处理正确。#1 只有 RELAY（31 局）。#3、#4 的主机侧停顿分别为 973 s 和 1027 s，属实 | 各 `soak*/serial.log` |
| 20 次进退 | 读 cycles.json 与串口日志 | 20 条记录，每条都是 free 159 800、最大块 143 348、最低 133 868；`start`/`stop` 各 21 次（含一次热身），退出都用 `:coop stop` | `coop_p5_r3_soak_20261212/` |
| USB 测试对端 | 读 result.txt | 27/27 | `coop_p4_peer_r3_20261212/result.txt` |
| 无线借出与归还 ×5 | 读串口日志 | 5 次都是先"lent ch 6 country 01 (1-11)"，再"returned"，然后重连 Laban 成功；r3 未打开配网 AP。r2 的失败（`failed: Laban: timeout` 后打开 AP）保留在 `coop_p5_dev_20261212_c` | `coop_p5_r3_dev_20261212/serial.log` |
| 提醒覆盖与退出 | 读串口日志 | 提醒页覆盖后："covered" → "pause requested (alert)" → paused；提醒页关闭后显示"visible again"，再经准备继续（准备由 autoplay 与练习伙伴完成）。B 长按显示 `stop … why="B hold: leave"`；安装忙时拒绝开始 | 同上，第 443–521、677 行 |
| 既有回归 | 读日志 | 首页圆环 28/28；B 长按退出 12/12；`:smoke` 11/11；dino/plane 全部通过 | `coop_p5_r3_{home_ring,hold_exit,e_games}*`、`h3_smoke_coop_p5_r3_*` |
| smoke 断言改动 | 读 `settings.cpp` | schema 从 `0e1fc07`（P-IDLE）起就是 2，所以断言原本已经过期，这次修正合理 | — |
| **设备只读检查（E2）** | `h3_smoke_test.py --tag coop_review`；随后被动监听 70 s（不发送、不复位） | **设备无应答**：`:smoke` 在 30 s 内没有任何输出（3 项中只通过"无复位"）；监听 70 s 收到 0 字节，连每 60 s 一次的 `[MEM] periodic` 都没有。最后一次自动化操作在 12:21，本次检查在 18:05，与空闲规则的浅睡阶段相符，也可能是 R-COOP-HANG，无法区分。按要求没有复位，也没有唤醒，所以**没有跑** `coop_peer.py run` | `logs/h3_smoke_coop_review_20261212_180516.log`、`logs/coop_review_listen_20261212.log` |
| 问题复现（E1） | 草稿程序：复用 `coop_session_test.cpp` 的模拟链路，编译未修改的核心 | F1–F4 都复现，见下表 | `logs/coop_review_repro_20261212.txt`（含输出和场景源码） |

## 问题

### 建议修复（P6 前处理；F3 在用户实体试玩前处理）

| # | 位置 | 问题与失败场景 | 复现 / 依据 | 建议 |
|---|---|---|---|---|
| F1 | `ui/coop_screen.cpp:196` | 邀请中按 B 取消时只调用了 `s.reset()`，**没有发 BYE**。核心的 `leave()` 本来会在 Inviting 状态发 BYE。结果是：被邀请方最多还会显示 15 s 的"INVITE FROM"；如果此时按 A 接受，就会进入一个死会话：大厅里显示 PARTNER OFFLINE，不会收到 PartnerLeft，只能 B 长按退出，或等 5 分钟空闲退出 | 复现：取消 2 s 后对方仍处于 invited；接受 8 s 后对方仍在 lobby，`linkLost=1`，`partnerLeft=0`；取消方的 `wrong_session` 达 107 | 在核心增加"取消邀请"接口：向对方发 BYE，然后回到 Discover，供界面调用。补一条主机测试 |
| F2 | `core/coop/coop_session.cpp:1211`（冻结在 677） | 客户端因断链进入 `frozen_` 后，PING 里的 `horizon` 仍按 `gameTick−4` 前进。如果是**单向丢包**（主控发往客户端的包丢失，反方向正常），主控照常收到 PING，就会在客户端被冻结、无法跳跃时确认这些 tick，并**判客户端跑者掉落**。这违背了 40 §5 中 BRIDGE 一条"来不及就冻结/重同步"。暂停和 SyncReq 引起的冻结受 `rel_upto` 保护，只有断链引起的冻结没有保护 | 复现（BRIDGE，客户端为跑者）：单向丢包 2.6 s 后，主控提交 FALL，此时客户端 `frozen=1`、`linkLost=1`，主控始终没有暂停；对照组为双向断网，主控先同步暂停、再断链暂停，没有判失败。现有测试里的断网都是双向的 | 在 `frozen_`/`link_lost_` 期间不推进 horizon（发 0 或保持旧值）。补单向丢包测试（`World::drop` 已经支持） |
| F3 | `core/coop/coop_session.cpp:19`；`DeskOS.ino:607–608` | `kInputDelayTicks=4`（40 ms）的前提是"按键边沿最多晚约 30 ms 到达 loop"（42 §5）。这只算了去抖和轮询（25 ms + ≤5 ms），漏掉了 loop 周期：`vTaskDelay` 5 ms、render 约 2.5 ms、flush 约 11.5 ms、灯带 show 约 2–2.6 ms。而且 `coopLoop`（其中做 RELAY 的到期判定、PING 水位、主控确认）在 `ui::loop` 处理按键**之前**执行。按代码估算，实体按键从边沿到进入会话最坏约 50–55 ms。后果：RELAY 中 dt 约 +165…+180 ms 的有效按下会被先判 MISS；BRIDGE 中最后时刻的跳跃可能在主控已确认掉落之后才到达 | 复现：dt=+170 的按下，30 ms 后到达会话判 GOOD，45 ms 判 GOOD，**55 ms 判 MISS**。设备证据走的是注入按键或 autoplay，绕过了去抖，所以没有覆盖到；43 报告的 11 ms 延迟也只是注入路径 | 让按键在 `coopLoop` 之前处理（调整顺序，或在 coop 页先取边沿）；把余量提高到能覆盖去抖、轮询和一个 loop 周期的程度（例如 ≥6–7 tick），并把这个常量纳入配置哈希或版本；在主机测试中给按键加 50–60 ms 的边沿延迟。练习模式用实体按键时同样受影响 |
| F4 | `core/coop/coop_session.cpp:1003–1006` | 客户端的建桥请求如果比主控当前 tick 晚 40 tick 以上，会被**静默丢弃**，只把计数加一。按 120 ms 重发间隔算，连续丢 3–4 次就会发生。结果是桥不出现，主控跑者掉落，网络延迟变成了玩家失败，而且没有同步暂停 | 复现：请求延迟 450 ms 后主控判 FALL，`too_old_inputs=1`，`sync_pauses=0` | 改为 `doPause(Why::Sync)`；或在跑者尚未到达缺口时按 `tick+3` 补交。补测试 |

### 低

| # | 位置 | 说明 |
|---|---|---|
| L1 | `core/coop/coop_game.h:81`；`coop_session.cpp:1061–1063`、`1274–1276` | 每轮跳跃表 48 项，空中的连按也会计入。一段约 10 s，连打（≥5 次/秒）就会写满，引发同步暂停，计数还记在 `too_old_inputs` 上，名称误导。不会导致掉落。可以只登记实际起跳的按下，或加大容量并单独计数 |
| L2 | `sys/coop_link.cpp:89–95` | `SerialLink` 的行缓冲在 n=250 时会多写 1 字节（`line[520]`）。目前最大包是 63 B，属于潜在问题，只影响 USB 测试链路 |
| L3 | `sys/coop_link.cpp:300–301` | 被提醒覆盖时，大厅中的客户端在收到新 STATE 之前，每次 `coopLoop` 都会再发一条可靠的 LobbyReady(off)。链路差时可能占满 16 项发件箱（`rel_overflow`）。消息幂等，但会挤占通道，应按 epoch/seq 只发一次 |
| L4 | `core/coop/coop_session.cpp:679–684`（配合 806） | 主控在 LevelClear 的 1.5 s RunEnd 展示期间断链超过 5 s：双方回到大厅，停在最后一段，已经判定的通关不记录，`clears` 和 `cleared` 都不更新 |
| L5 | `sys/coop_link.cpp:69–80` | 一次无线会话中，ESP-NOW 对端表只增不删（上限 20）。每回复一个陌生邀请方就加一项，加满后无法再加新伙伴，直到退出 co-op |
| L6 | `sys/net.cpp:283` 与 `292–293` | 先检查"安装/OTA 忙"，再调用 `WiFi.disconnect/mode`。后者可能让出 CPU，给优先级 1 的 HTTP 任务开始上传，留下一个检查与切换之间的竞争窗口。上传路径断开后会干净中止，影响很小 |
| L7 | `sys/coop_link.cpp:47–59` 与 `253–265` | `s_ls` 计数由 Wi-Fi 任务和 loop 任务同时做 `++`，没有用原子操作。只影响统计 |
| L8 | `sys/coop_link.cpp:34`、`109` | ready 时空闲堆从 P0 的 183 456 B 降到 r3 的 172 448 B，即约 11 KB 静态占用（两个 Session 加 16×252 B 环回缓冲），不打开 co-op 也一直占着；首次练习后为 159 800 B。43 只给了绝对值，没有和基线比较。仍高于 60 KB 底线，建议记录，或把练习伙伴和环回缓冲改为按需分配 |
| L9 | `core/coop/coop_session.cpp:8–21` | 会话时序常量（输入余量、追帧上限、断链与心跳时间等）不在 Hello/`configHash` 的覆盖范围内。S3 如果改了副本，握手也照样能通过。目前靠 42 §9 记录哈希来约束；可以把核心哈希或这些常量加入握手 |

### 证据口径备注（不是缺陷）

- 练习伙伴的 MAC 是 `02:00:00:00:b0:7a`，小于本机，所以**练习模式中 C6 玩家始终是客户端**：#5 日志里全部是 `host=0`。设备作为主控只经 USB 测试对端跑到 COMMIT，主控一侧的完整一局只在板内伙伴的 Session 里运行。建议 43 写明这一点。
- 20 次进退都用 `:coop stop` 加 `:home` 退出；co-op 页的 B 长按退出只在开发日志中出现过 1 次（第 521 行）。
- #5 是第 5 次长测，#1–#4 都如实保留。按计划"不自动重跑掩盖失败"的要求，这样处理可以接受。

## 遗留与后续

1. 在 P6 开始前修复 F1–F4，并补对应的主机测试：单向丢包、50–60 ms 按键延迟、取消邀请、延迟建桥。这些修复不改变 wire 字节，黄金样例不用改，但要更新 42 §5 的延迟说明、43 中的核心哈希，然后重建并复测。
2. F3 修复后，用实体按键复测 RELAY 窗口末端和 BRIDGE 最后时刻的起跳，并在用户实体试玩（R-COOP-HUMAN）时一起确认。
3. 板子目前无应答，最后操作在 12:21，现在应处于浅睡阶段或 R-COOP-HANG。下次上板需要有人按键唤醒；之后再补跑 `h3_smoke_test.py` 和 `coop_peer.py run`。
4. 提交时沿用 39 的做法：按文件逐个 add，不提交 `AGENTS.md`，不 push。40 文首"尚无独立复核"一句和 16 的 R-COOP-REVIEW 由提交者引用本文更新。
5. P6（真实 S3 双机）、实体手感、灯环观察仍按 43 §7 待验。

## 实现者处理记录（2026-12-12，非复核结论）

- 复核时的工作区（r3、核心树 `39407dfe…`）已按"可以提交，带遗留"提交为 `9b008a2`。
- F1–F4、L1–L5、L9 已在后续修正轮处理并补主机测试，另发现并修正一个哈希核对门槛问题；详见 [43 §7a](43_COOP_EVIDENCE.md)。L6–L8 只记录。
- 修正轮只有 E1（主机测试与编译）；设备仍运行 r3，r5 待板子唤醒后烧录与复测。是否需要对修正轮再做独立复核，由用户决定。

