# 42 · 双星接力（Star Relay）联机协议 v1.0

日期：2026-12-12。状态：P1 契约，已按 C6 实际实现与主机测试校正（E1）；无线双机未验（P6）。复核 44 后修订：配置版本 3（含主控旅程推进；v2 起会话时序常量纳入哈希）、输入余量改为每台设备各自设定、取消邀请发 BYE、迟到建桥请求改为重同步、冻结客户端不推进输入水位。线格式与黄金样例未变。
规范来源：`Desk/DeskOS/src/core/coop/`（C6 为规范实现，S3 复用同一份源码，不另写一套）。黄金样例：`Desk/test/fixtures/coop/golden_v1.txt`。

## 1. 版本与兼容

| 项 | 值 | 变更规则 |
|---|---|---|
| 协议主/次版本 | 1.0（包头字节 2/3） | 主版本不同：解码即拒绝（`bad_version`），对 INVITE 回 `Reject::Version`。次版本只允许在载荷末尾追加可选字段；接收端按最小长度解码、忽略多余尾部 |
| 游戏 ID | `0x52545344`（字节 "DSTR"） | 不同即 `Reject::Game` |
| 关卡配置 | 版本 3，FNV-1a 哈希 `9ed99135`（`configHash()`，覆盖 `coop_config.h` 的关卡参数与 `timing::` 会话时序常量；版本 1 / `de6629fd` 是 r3 固件） | 版本或哈希任一不同即 `Reject::Config`，不勉强开局。调参必须改版本并重建两端 |
| 能力位 | bit0 RELAY，bit1 BRIDGE，必须两者都有 | 缺少即 `Reject::Caps` |
| 固件标识 | Hello.fw 14 字节（例 `c6-0.1.0`、`s3-0.1.0`；编译期 `COOP_BOARD_TAG` 默认 `c6`） | 仅追踪，不参与兼容判断 |

黄金样例文件冻结：任何字节变化都要同时改主版本或次版本，并让两端测试都读新文件。

## 2. 传输

- ESP-NOW v1，单帧 ≤ 250 B；发现用广播 `ff:ff:ff:ff:ff:ff`，会话内一律单播到对方 STA MAC。
- 信道固定 6（全球 1–11 合法）。C6 进入联机前通过 `sys::netAcquireRadio(6)` 独占无线：停 STA 重连、SoftAP、mDNS，保留凭据；退出时 `netReleaseRadio()` 恢复原策略（有已存网络则重连，原 AP 开着则一并恢复，否则开配网 AP）。安装、目录作业、固件上传进行中时拒绝开始（不切断写入）。
- 首版不加密。配对显示 4 位码（STA MAC 末两字节十六进制，例 `CEDC`）仅供人辨认，不是密钥。启用加密前须另行定义密钥建立流程，不能写死全局秘密。
- 双方确认（邀请方选定 + 被邀请方接受）后，C6 在 loop 任务把对方 MAC 写入 NVS `coop_pal`，发现列表中以 `*` 标出；回调中不写 NVS。
- USB 测试链路（仅测试，不是无线）：设备每发一包打印 `[CTX] <目的MAC12位hex> <包hex>`；主机用 `:crx <源MAC12位hex> <包hex>` 注入，与 ESP-NOW 回调走同一长度检查与队列。

## 3. 包格式（全部显式小端，逐字段编码，禁止 memcpy 结构体/float）

包头 24 字节：

| 偏移 | 长度 | 字段 |
|---|---|---|
| 0 | 2 | magic `0x5253`（字节 `53 52` = "SR"） |
| 2 | 1 | 主版本 1 |
| 3 | 1 | 次版本 0 |
| 4 | 1 | 类型 |
| 5 | 1 | 标志：bit0 可靠，bit1 来自主控 |
| 6 | 2 | 载荷长度（必须等于实际长度 − 24） |
| 8 | 4 | session ID（会话前为 0；邀请时为提议的 ID） |
| 12 | 2 | 发送方当前 epoch |
| 14 | 2 | 发送方包序号 seq（每包 +1，回绕） |
| 16 | 2 | ack：已按序收到对方的最大可靠 ID |
| 18 | 2 | rel：本包可靠 ID，0 = 不可靠 |
| 20 | 4 | tick：会话内为会话毫秒，会话前为本地毫秒（仅诊断） |

| 类型 | 值 | 载荷（字节） | 方向/可靠性 |
|---|---|---|---|
| DISCOVER | 1 | Hello 30 | 广播，1 s 一次，60 s 后停止广播 |
| INVITE | 2 | Hello 30 | 单播，300 ms 重发，12 s 无答复 → NO ANSWER |
| INVITE_REPLY | 3 | accept u8, reason u8, Hello = 32 | 单播；接受方重复发送直到收到会话包 |
| PING | 4 | t0 u32, horizon u32, rel_upto u16 = 10 | 客户端 → 主控，不可靠 |
| PONG | 5 | t0 u32（回显）, t1 u32（主控会话毫秒）= 8 | 主控 → 客户端 |
| STATE | 6 | 39（见下） | 主控 → 客户端，不可靠快照，按 seq 新者替换旧者 |
| PREPARE | 7 | epoch u16, level, segment, first, reason u8, attempt u16, base i16 = 10 | 主控 → 客户端，可靠 |
| READY | 8 | epoch u16 = 2 | 客户端 → 主控，可靠 |
| COMMIT | 9 | epoch u16, start u32（未来的会话毫秒）= 6 | 主控 → 客户端，可靠 |
| INPUT | 10 | kind u8, epoch u16, id u16, tick u32, arg i16 = 11 | 客户端 → 主控，可靠 |
| EVENT | 11 | 同 INPUT 布局 = 11 | 主控 → 客户端，可靠 |
| BYE | 12 | reason u8 = 1 | 单播 3 次（不可靠） |
| ACK | 13 | 0 | 收到可靠包后立即回 |

Hello（30）：game_id u32, config_ver u16, config_hash u32, caps u16, nonce u32（每次启动随机）, fw[14]。

STATE（39）：phase, reason（低 4 位原因、高 4 位发起暂停的 slot）, ready（bit0 主控/bit1 客户端）, level, segment, first, swap, cleared（各关通过位）, clears（本会话通关计数，回绕）, progress[2]（各关检查点段）, attempt u16, base i16, start u32, charge i16, next_ball u16, results u16（RELAY 已提交球结果，每球 2 位，球 k 在 bit 2·(k%8)）, outcome u8, nevents u8（本轮主控已发 EVENT 数）, confirmed u32, hash u32, clear_ms u32。phase：1 大厅 2 准备 3 倒计时 4 进行 5 本轮结束 6 暂停 7 通关。

INPUT kind：1 换关 2 换先手 3 大厅准备 4 暂停 5 暂停中准备 6 接球结果（id = 球号，arg = dt·4 + 结果）7 跳跃 8 申请桥 9 请求重同步。EVENT kind：1 桥（tick = 生效 tick）2 主控跑者的跳跃。

样例（完整 22 行见 fixture；C++ 与 Python 两套解码器都读同一文件）：

```text
ping  5352010004000a00bebafeca0201feff04030000efcdab8900ffffffd2040000ffff
neg_bad_version bad_version 5352020004000a00bebafeca0201feff04030000efcdab8900ffffffd2040000ffff
```

解码结果与计数：`short`（<24）、`too_long`（>250，链路层直接计 `rx_long`）、`bad_magic`、`bad_version`、`bad_length`、`unknown_type`、`bad_payload`（短于该类型最小载荷）。会话层另计 wrong_session、wrong_peer、stale_epoch、dup_rel、gap_rel、dup_action、rel_overflow、队列满 rx_full。所有计数由 `:coop status` 输出，畸形包不改变状态。

## 4. 会话状态机

```text
Idle → Discover ⇄ Inviting / Invited → Lobby → Preparing → Countdown → Playing → RunEnd ─┐
                                         ↑          ↑   (重试/下一段)                    │
                                         │          └──────────────── Paused ←───────────┤
                                         └── LevelClear ←───────────── (8 格 / 末段) ←────┘
任一会话阶段：BYE / B 长按 → Ended；断链 >5 s → Lobby（保留检查点）
```

- **主控**：双方 STA MAC 按字节比较，较小者为主控（slot 0）。与谁发起邀请、芯片型号无关。主控不热迁移：主控消失 → 断链 → 暂停/回大厅。
- **同时邀请**：双方都在邀请对方时，以未来主控（较小 MAC）的邀请为准，另一方自动接受；双方得到同一 session ID。
- **拒绝**：用户拒绝 `Declined`；忙于其他会话或不在搜索页 `Busy`；配置/版本/能力不符见 §1。拒绝原因显示在屏上。
- **对方重启**：断链状态下原伙伴重新邀请 → 丢弃旧会话、按新邀请处理（需重新接受）。
- **角色**：大厅 `swap` 决定先手 slot（`first`）。RELAY 第 3 段交换首发；BRIDGE 前两段 `first` 跑、第 3 段另一方跑，两台都实现两种角色。

## 5. 可靠通道、时钟与 epoch

- 可靠 ID：u16 递增，跳过 0；接收方只交付"上一个+1"，旧 ID 计 dup_rel 并回 ACK，跳号计 gap_rel 丢弃（发送方 120 ms 按序重发未确认项）。发件箱容量 16，满则计 rel_overflow（主机测试 0 次）。
- 时钟：客户端 PING（未同步时 100 ms，游戏中 100 ms，其余 500 ms），主控 PONG 回 t1；取最近 8 个样本中 RTT 最小者：`offset = t1 + rtt/2 − t2`，RTT >1 s 丢弃。会话时间 = 本地毫秒 + offset，全部比较用 `(int32_t)(a − b)`，millis 回绕安全；从不比较两台裸 millis。客户端时钟未同步前不能在大厅准备。
- 逻辑步长 10 ms（`kTickMs`）；游戏时间都是相对本轮 start 的毫秒/tick。按键从边沿到进入会话的最坏延迟由各设备自己设定（`Session::setInputDelayMs`，默认 70 ms）：客户端输入水位、主控对自己输入的确认、RELAY 接球窗口的关闭都滞后这么多。它只保护本机的按键，所以不参与握手；C6 估算为 25 ms 去抖 + ≤5 ms 轮询 + 一个 loop 周期（约 55 ms），设 70 ms，并且 loop 中先处理按键再运行 co-op 服务。r3 曾用 40 ms，复核 44 F3 证明实体按键可能被误判为漏接。冻结中的客户端（断链、重同步、暂停请求）PING 水位发 0，不推进主控的确认（F2）。
- epoch：每次开始一轮（含重试、下一段、恢复）与每次暂停 +1。游戏类 INPUT/EVENT/READY/COMMIT 携带 epoch，不等于当前 epoch 即计 stale_epoch 丢弃；STATE 带更新 epoch 时客户端跟随。

## 6. 开局、暂停、断链

- **开局**：双方大厅准备 → 主控 PREPARE（epoch+1）→ 客户端 READY → 主控 COMMIT（start = 现在 + 倒计时）。倒计时：首局 3 s、恢复 3 s、重同步 2 s、下一段 1.5 s、重试 1 s。客户端也可从携带 start 的 STATE 接管同一轮（PREPARE 丢失时），并补发 READY。COMMIT 到达时已晚于 start 300 ms 以上 → 客户端请求重同步，不硬接。
- **暂停**：B 单击（任一方）→ 主控提交 Paused（原因 user，记录发起 slot）；系统提醒覆盖本页 → 原因 alert。暂停中双方各按 A 或 B 准备，两人都准备后才 PREPARE 恢复；恢复保留全部已提交进度（RELAY 保留电量，BRIDGE 回到当前位置之前的检查点），暂停期间不判失败、不扣分。
- **重同步（sync）**：结果迟到、追帧超限、事件来得太晚、客户端发 SyncReq → 主控暂停（sync），链路正常后自动双方就绪并 2 s 倒计时恢复，不需按键。
- **心跳与断链**：主控 STATE 游戏中 250 ms、其余 500 ms；连续 2 s 无有效会话包 → LINK LOST（主控暂停 link，客户端冻结）；恢复后需双方准备、倒计时继续；断链 >5 s → 双方回大厅（检查点保留，重开当前检查点）。无对端永不自动通关。
- **BYE**：B 长按 1 s（任何会话页）或退出页面 → 发 3 次 BYE，对方显示 PARTNER LEFT。邀请中按 B 取消 → 向被邀请方发 BYE，对方提示立即关闭。
- **空闲**：搜索无按键 3 分钟、会话内无按键 5 分钟 → 退出并归还无线（广播发现不算用户活动）。有伙伴的会话中屏幕保持常亮、禁止浅睡；持有无线时禁止浅睡。

## 7. 关卡规则与同步

**RELAY**（配置 `RelayCfg`）：飞行 1500 ms；以抵达点为中心普通 ±180 ms、完美 ±70 ms；普通 +1 格、完美 +2 格，8 格开门；段目标 2 / 5 / 8（教学单球带 1 s 间隔 → 连续往返 → 交换首发）；漏接回到本段检查点电量（0 / 2 / 5）。每球只接受一个新的按下；按住不算；窗口外（含提前）按下进入 250 ms 恢复，恢复中再按重新计时；提前按不会转成命中；只有前一球（同伴的）已提交才判本球。
同步：各自按本地计划时间判自己的球，客户端发 INPUT Catch（id = 球号）；主控按球号顺序幂等提交（重复的计 dup_action），超前到达的暂存。某球结果在"抵达 + 180 + 600 ms"仍未提交 → 重同步暂停，不补判失败。客户端用 STATE.results 重建电量，核对自己球的结果与本地判定（result_mismatch），并在每个提交点比较状态哈希（epoch、段、尝试次数、电量、已提交球数）。

**BRIDGE**（配置 `BridgeCfg`）：跑者 48 px/s 自动前进；A 跳跃为固定轨迹（600 ms、28.8 px、顶点 22 px）；桥展开 300 ms、维持 1800 ms、再按不延长、关闭后冷却 600 ms；按下到开始展开有 120 ms 预告。段长 400/500/500 px（约 8.3/10.4/10.4 s）。主机回放测得：单桥按键窗口 810 ms（目标 ≥600 ms），跳跃窗口 17 px（354 ms），三段在机器人瞄准下均可通过；失败重试从失败机关前 70 px（不早于前一机关之后）开始。
同步：跑者本地立即跳跃（100 ms 内的连按算一次）；客户端跑者发 INPUT Jump（tick），主控跑者发 EVENT Jump。建桥由主控提交 EVENT Bridge，生效 tick = max(按下 + 12, 主控当前 + 3)；冷却/已有待生效桥时拒绝；请求到达时已晚于按下 40 tick 以上 → 重同步暂停（不再静默丢弃，F4）。两端各保留 64 tick 历史，迟到输入回滚重算；超出历史或桥事件晚于本地 10 tick 以上（会"突然出现已过半的桥"）→ 重同步，不硬插。主控只在确认 tick（= min(本地 − 4, 客户端输入水位)）上判定掉落/通过；水位落后 50 tick 以上 → 重同步。STATE 带确认 tick 及该 tick 的状态哈希，客户端在收到相同数量 EVENT 时核对。

## 8. 主机验证摘要（E1，2026-12-12）

`bash Desk/test/run_host_tests.sh`：`coop_wire_test` 167、`coop_game_test` 96、`coop_session_test` 350 项全过（UBSan；r3 时为 289 项，复核后补了取消邀请、两个方向的单向丢包、按键晚到 55–60 ms、迟到建桥请求、通关横幅期间断链、连按）。双实例 + 模拟无线（独立回绕时钟、丢包、重复、0–120 ms 随机延迟乱序、断网）：握手/拒绝/忙/同时邀请/版本与配置不符/无应答、大厅先后准备、四种关卡×先手组合通关、重试 ≤2 s、暂停/提醒、2–7 s 断链、延迟 COMMIT、追帧超限、可靠 ID 回绕、重复动作；10% 丢包 + 10% 重复 + 0–120 ms 延迟 100 局全部通关（3 局有安全重同步，哈希核对 7887 次 0 不一致），2–5 s 突发断网 20 局全部通关（16 局经历安全暂停）。这些是同一份核心逻辑的模拟，**不是 ESP-NOW 实测，也不是双机通过**。证据与未验矩阵见 [43](43_COOP_EVIDENCE.md)。

## 9. S3 接入须知

共享文件：`core/coop/coop_wire.*`、`coop_config.*`、`coop_game.*`、`coop_session.*`、`coop_bot.*` 与 fixture；不得改动以适配 S3（改动先在 C6 落地并升版本）。S3 需要自己的：ESP-NOW 收发队列与无线所有权（参照 `sys/coop_link.cpp`、`sys/net.cpp` 的 loan 接口）、屏幕与按键（参照 `ui/coop_screen.cpp`）。每次交付记录 [43](43_COOP_EVIDENCE.md) 中的共享文件哈希。

## 10. v3 产品旅程（2026-12-12）

配置升 v3/9ed99135，拒绝旧 v2；包头/载荷/黄金字节未改变。可选 Session::setJourney(true)
由双端产品页面在建立会话前启用。主控大厅双方 ready=3 后才选择下一关：初次 RELAY；
已通 RELAY 后 BRIDGE；两关都过后清 cleared/progress 并翻转 swap，从 RELAY 重玩。
客户端只使用现有可靠 LobbyReady，不自行推进。诊断 practice/USB 默认维持手动选关，
产品流程首次配对确认后自动提交初次 ready；后续关卡/重玩必须双方再次确认。
断链恢复/用户暂停不会自动代替玩家准备。页面取消诊断菜单与 Wi-Fi 阻塞提示，
老伙伴仅在双方进入搜索后尝试重连，B 按住一次退出。

主机新增 testJourney：单人 continue 不推进、双人开始、RELAY/BRIDGE/重玩顺序、
先手交换、哈希一致；390 checks 当前全过。画面更新不修改接球/跳跃/桥的时序参数。
