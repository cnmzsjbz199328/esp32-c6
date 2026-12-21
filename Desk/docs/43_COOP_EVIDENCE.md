# 43 · 双星接力：实现、证据与未验矩阵

> 当前更新：UX 配置 v3 已烧录两端，真实 ESP-NOW 配对/开局/暂停/退出/再连已有关键观察；见 §7f。原轮无线脚本整体失败保留，完整真人 P6 仍待验。历史正文按其固件版本解读。

日期：2026-12-12（Australia/Adelaide）。范围：计划 [40](40_COOP_GAME_EXECUTION_PLAN.md) 的 P0–P5。
**结论口径：C6 单机已验证范围（E1 主机/编译 + E2 C6 实测）+ S3 双机全部待验（PENDING）。** 不是联机通过。独立复核：[44](44_COOP_P0_P5_REVIEW.md)，结论"可以提交，带遗留"，无必须修复，建议修复 F1–F4。

等级：E1 = 主机测试/编译/日志；E2 = C6 单板实测（串口注入按键、autoplay 测试钩子、USB 测试链路，均非实体按键、非无线对端）；PENDING = 需要 S3 或真人。

## 0. 计划完成标准对照（40 §6）

| 计划条目 | 完成标准 | 状态 | 证据 |
|---|---|---|---|
| P0 基线 | HEAD、端口、C6 身份、启动槽、数据保留策略；不回退他人改动；现有游戏基线能运行 | 完成（E2） | §2 |
| P1 契约 | core/coop、42；两主机实例完成发现/邀请/拒绝/准备/重试/退出；字节样例两端同读 | 完成（E1） | §3、§4 E1；fixture 由 C++ 与 Python 两套解码器读取 |
| P2 游戏 | 两关逻辑与原生渲染；A down/up、B 暂停/退出；角色交换；练习对端可开关且标 PRACTICE；两角色两关走完；只有真人联机标双人成绩 | 完成（E1 + E2 练习模式）；"DUO 成绩"路径只有代码与标签，真实无线成绩待 P6 | §4 E2、§6 |
| P3 无线与系统 | ESP-NOW 队列、独占无线、恢复、提醒/电源/LED 生命周期；反复进退后管理 Wi-Fi 恢复；无后台重连改信道；离开清空 session/LED/输入；无线对端路径标待验 | 完成（E2 单板）：借出/归还 5 次、安装忙拒绝、提醒覆盖、退出清理；无线对端 PENDING | §4 E2、§7 |
| P4 自动验证 | 主机双实例与串口注入、损坏/丢包/重复/乱序/延迟、构建回归；更新 S3 指南与协议文档 | 完成（E1 + E2 USB 测试对端） | §4、41、42 |
| P5 C6 烧录 | Chip ID 13、镜像符合 0x280000 槽；启动正常、两关可回放、退出恢复；实体观感与真人按键未做则明确待验 | 完成（E2）；实体/真人 PENDING | §1、§4 E2、§6、§7 |
| P6 S3 | 真实双机 | **PENDING**（无 S3） | 41 |

测试矩阵（40 §6）：

| # | 内容 | 状态 |
|---|---|---|
| 1 | 短包/超长/未知类型/未知版本/错误 session；golden bytes；tick/seq 回绕；重复动作不重复加分 | E1 全部；E2 USB 回放 7 类畸形包与重复/旧 epoch |
| 2 | 先后准备、同时邀请、拒绝、版本/配置不符、换角色、检查点重试可解无软锁 | E1 |
| 3 | 固定种子 100 局 10% 丢包+重复+乱序+0–120 ms；2–5 s 突发中断；报告完成/暂停/退出 | E1：100/100 与 20/20 通关，暂停数量见 §4，0 退出、0 状态分叉 |
| 4 | 窗口边界、按住不连发、乱按限制、追帧上限、暂停不扣血、提交点哈希一致 | E1；暂停不扣分另有 E2 |
| 5 | 提醒覆盖、B 退出、正常结束、异常失败、网络初始化失败、队列满时释放资源并恢复 Wi-Fi；无对端不通关 | 提醒/退出/正常结束/Wi-Fi 恢复/无对端不通关：E2；断链与重同步：E1 + E2（USB 对端）；**ESP-NOW 初始化失败与接收队列满：仅 E0 代码审阅**（单板无法触发） |
| 6 | 既有 dino/plane、启动/退出、LED、计时提醒回归；全部主机测试与构建；30 FPS、帧耗时、输入延迟；≥95% 有效窗口 ≥25 FPS，缺日志不算通过 | E2：回归全过；练习 #5 日志完整，255/255 有效窗口 ≥25 FPS、540/540 全部窗口 ≥29.1 FPS；输入延迟为注入路径 11 ms |
| 7 | 练习模式连续 10 分钟、≥20 次进退，堆/最低堆/最大块/重启/错误；不自动重跑掩盖失败 | E2：20 次进退（日志完整，§6）与练习 #5（日志完整）；#1–#4 的不足与中止原样保留在 §6，未删除、未改判 |

## 1. 版本与哈希

| 项 | 值 |
|---|---|
| 起点 | 分支 `feat/miniapp-platform`，HEAD `19fde80`；工作区原有未提交：`Desk/README.md` 修改，`AGENTS.md`、`Desk/coop_handoff/`、40、41、`Desk/tools/link_coop_s3.py` 未跟踪（均保留，未回退） |
| 协议 / 配置 | 协议 1.0；配置 v1，`configHash() = de6629fd` |
| 共享核心 `core/coop/`（10 个文件，`cat *.h *.cpp` 后 SHA-256） | `39407dfe408ade9e42821be719f1294b7f12aa293b4de1d47a6faa5e9cad76da` |
| 各文件 SHA-256 | 全部逐文件值见 `Desk/logs/coop_hashes_20261212.txt`（核心 10 个文件、fixture、适配层、r3 app） |
| 黄金样例 `test/fixtures/coop/golden_v1.txt` | `57d8706c0cad98fdfb807fa7f58583285ec7f3ac7c9a7a55c8a7cb57a7ec1b39` |
| C6 适配层 | `sys/coop_link.cpp` `c84b4ef187a9a9ba76acedfcd142651a8196e1a897f3169c0a314def2a976999`；`sys/coop_link.h` `5e2d30eeee459bf4a56054d2f5c6fd4e2c9b81fbeef0b1a9ea4424dc478b3162`；`ui/coop_screen.cpp` `722c40da006b813156750cd472a73e3f09d9f9238ed3bc3c508dd51ef35ac869` |
| 工具链 | arduino-cli 1.6.0，esp32 core 3.3.11 + 自定义 SDK（IDF 5.5.5，`build/desk_sdk_path` → `~/Library/Caches/c6desk-toolchains/...`），GFX 1.6.7，FastLED 3.10.10，esptool 5.7.0，Apple clang 17（UBSan） |
| 设备 | ESP32-C6FH8 (QFN32) rev v0.2，8 MB，STA MAC `b0:a6:04:8a:ce:dc`（屏显码 `CEDC`），端口 `/dev/cu.usbmodem21201`（唯一、无占用） |
| 最终烧录固件 r3 | app `DeskOS.ino.bin` 1 942 640 B（2 621 440 B 槽的 74%），Chip ID 13，SHA-256 `ad85ee58b2b64059d91ddf0eaf13f43610f3723e8db6f44cc090aec6128d0ec1`；merged `ee57ec5a…0d5cab`（未使用） |
| 中间固件 | r1 `9d1eaf83…6fe3`（未烧录）；r2 `20ae6606…f9e9`（10:27 烧录，发现 3 个问题后被 r3 取代，见 §5） |

## 2. P0 基线

- 设备读取（不复位）：DeskOS 0.1.0，Wi-Fi 已连 Laban 192.168.0.110，熄屏态；4 个应用（counter、dino 1.1.0、plane 1.1.0、test.bench）。`logs/coop_p0_probe_20261212.log`。
- 启动槽：app0（OTA 状态 undefined = USB 写入），`logs/coop_p0_boot_20261212.log`；运行中 app0 与本地 `build/DeskOS/DeskOS.ino.bin`（19fde80 构建）逐字节相同，SHA `54bf2760…40d1`。
- 备份（`build/backup/coop_p0_20261212/`，git 忽略）：NVS+otadata（0x9000–0xFFFF）、app0 与 app1 整槽、分区表 0x8000、基线 app `baseline_app_19fde80.bin`、r1–r3 app。分区表与构建产物逐字节一致（3072 B）。
- 数据保留：只用 `flash.sh` 默认模式（otadata=启动 app0 + app0），不 FULL、不擦除；NVS、appfs、app1 未写。
- 基线测试：主机测试全过（`logs/coop_p0_host_baseline_20261212.txt`）；设备 `:smoke` 10/11，唯一失败为既有陈旧断言（settings 期望 schema 1，P-IDLE 后为 2，`logs/h3_smoke_coop_p0_baseline_20261212_085851.log`）；dino 运行检查通过 = 现有游戏基线能运行。该断言在本次改为 2，新固件 11/11。

## 3. 实现（P1–P3）

| 阶段 | 文件 | 内容 |
|---|---|---|
| P1 契约 | `core/coop/coop_wire.*`、`coop_config.*`、`coop_game.*`、`coop_session.*`、`coop_bot.*`；`docs/42_COOP_PROTOCOL.md`；fixture | 显式小端编码、13 种包、版本/配置/能力握手、MAC 排序主控、可靠通道、时钟偏差、PREPARE/READY/COMMIT、epoch、暂停/重同步/断链、RELAY 本地判定+主控幂等提交、BRIDGE 回滚历史+确认水位 |
| P2 游戏 | `ui/coop_screen.cpp`；`ui/screens.cpp`（GAMES 列表末尾加 CO-OP 行，原有游戏顺序不变）；`ui/screens.h` | 菜单、Wi-Fi 暂离提示、搜索/邀请、大厅（关卡、先手、准备）、RELAY/BRIDGE 画面、倒计时/暂停/断链/重同步/通关浮层、PRACTICE 徽标、成绩标签（DUO / PRACTICE-NOT SAVED / TEST LINK），LED 进度/呼吸/闪烁，`[CPF]` 每秒帧统计 |
| P3 系统 | `sys/coop_link.*`；`sys/net.*`（`netAcquireRadio/netReleaseRadio`、netLoop/浅睡在借出期间不动无线、连接超时改有符号比较）；`sys/ota.*`（`otaBusy()`）；`ui/ui.*`（`rawKeys()` 原生游戏按键路由、会话保持亮屏、持有无线禁止浅睡）；`DeskOS.ino`（`coopLoop`、`:coop`/`:crx` 命令、串口行缓冲 640 B、smoke schema 2） | ESP-NOW 单播/广播、16 深度接收队列（回调只查长度并复制）、练习伙伴环回、USB 测试链路、NVS 记伙伴、空闲自动归还无线、提醒覆盖处理 |

工具与测试：`test/host/coop_{wire,game,session}_test.cpp`（由 `run_host_tests.sh` 自动发现）、`tools/coop_peer.py`（独立 Python 解码 selftest + USB 测试对端）、`test/coop_device_test.py`（C6 单板 E2）。

## 4. 测试结果

### E1 主机（`bash Desk/test/run_host_tests.sh`，UBSan，全部通过）

| 测试 | 结果 | 要点 |
|---|---|---|
| coop_wire_test | 167 项 0 失败 | 15 个黄金样例逐字节一致、7 类畸形样例、小端偏移、次版本前向兼容、Writer/Reader 越界保护 |
| coop_game_test | 96 项 0 失败 | 接球窗口 ±180/±70 边界、每球一次、按住不算、提前按 250 ms 恢复且不自动命中；BRIDGE 三段回放可解（8.34/10.42/10.42 s），单桥按键窗口 810 ms、跳跃窗口 17 px（354 ms），迟到输入回滚结果一致、64 tick 历史边界、追帧上限 50、重试位置 |
| coop_session_test | 289 项 0 失败 | 见下 |
| `coop_peer.py --selftest` | 15 正 + 7 负样例 0 失败 | 第二套独立解码器读同一 fixture |

coop_session_test（两个/三个 Session，独立回绕时钟 `0xFFFFF000`/`0x7FFFFFF0` 等，模拟无线）：握手与 MAC 排序主控、配对记录、退出通知；拒绝、忙、无应答 12 s；同时邀请收敛为同一会话；配置不符本地拒邀并对强行邀请明确回绝、主版本 2 回 Version；四种关卡×先手组合全部通关（RELAY 17.3–17.5 s，BRIDGE 39.3 s，0 次重同步）；RELAY/BRIDGE 失败后 1.80 s 重新开始（≤2 s）并回到检查点；用户暂停与提醒暂停不扣分、需双方准备；3 s 断链 → LINK LOST → 双方准备继续；7 s 断链 → 回大厅保留检查点 → 重开当前检查点；无对端不通关；延迟 COMMIT → 重同步后通关；客户端卡顿 0.7 s → 追帧超限/重同步后通关；重复包与重放动作只结算一次；66 000 条可靠消息使 ID 回绕后仍逐条交付。

故障矩阵（同一会话连续多局，seq 回绕）：

| 条件 | 局数 | 通关 | 经历安全暂停 | 退出 | 哈希核对 / 不一致 |
|---|---|---|---|---|---|
| 10% 丢包 + 10% 重复 + 0–120 ms 随机延迟（乱序） | 100 | 100 | 3（4 次重同步，0 次断链） | 0 | 7887 / 0 |
| 每局一次 2–5 s 全断 | 20 | 20 | 16（16 次重同步，32 次断链） | 0 | 2614 / 0 |

这些用的是同一份核心逻辑和模拟链路，不代表 ESP-NOW 的实际丢包/延迟分布。

### E2 C6 实测（固件 r3）

| 项 | 结果 | 证据 |
|---|---|---|
| 烧录与启动 | otadata+app0 写入校验通过；从 app0 启动 619 ms；ready 堆 172 448 B | `logs/coop_p5_flash_r3_20261212.txt`、`logs/coop_p5_r3_boot_20261212_103527.log` |
| H3 smoke | r2 11/11；r3 复跑 11/11 | `logs/h3_smoke_coop_p5_20261212_102742.log`、`logs/h3_smoke_coop_p5_r3_20261212_112430.log` |
| GAMES → CO-OP | 列表末行（3 个已装游戏之后）打开原生页；B 按住返回列表 | `logs/coop_p5_r3_dev_20261212/`、`docs/device/coop_games_list.png`、`coop_menu.png` |
| 练习模式两关 × 两种先手 | RELAY 15.9 s / 15.9 s，BRIDGE 39.4 s / 39.4 s，全部 `record=practice`，无 duo | 同上；`coop_practice_{lobby,relay_swap0,relay_swap1,bridge_swap0,bridge_swap1}.png` |
| 暂停 | B 单击暂停；3 s 内进度不变；B 单击准备 + 伙伴准备 → 倒计时继续 | `coop_practice_paused.png` |
| 提醒覆盖 | 10 s 倒计时在游戏中到点，提醒页覆盖 → `covered ... in playing: pause requested (alert)` → 暂停；HTTP ack 后回到 co-op 页，双方准备后继续 | `coop_practice_alert.png` |
| 退出 | 游戏中 B 按住 1 s：`[COOP] stop ... why="B hold: leave"`，服务 off/idle，返回菜单；回首页后 LED 为 system marker | `coop_left_menu.png` |
| 无线借出/归还 ×5 | `channel 6, country 01 (1-11)`，搜索页广播 3–4 次，停止后 `radio returned`，Laban 重连，无误开配网 AP | `coop_radio_search.png` |
| 安装忙时拒绝 | 保持 test.h10 上传不结束（`[STORE] receiving package`）时 `:coop radio` → `start refused: an install or update is running`；结束后卸载 test.h10 | `logs/coop_p5_r3_dev_20261212/serial.log` |
| USB 测试对端 | 27/27：DISCOVER、7 类黄金畸形包各计数 +1 且仍在搜索、配置不符/主版本 2 的邀请被明确拒绝、错误 session 计数、邀请→接受、PONG、设备为主控、双方准备 → PREPARE → READY → COMMIT（未来 start）、重复可靠包与旧 epoch 输入被丢弃、静默 3 s → LINK LOST 且暂停不通关、恢复 → link back、BYE → partner left、无 duo 成绩 | `logs/coop_p4_peer_r3_20261212/`（result.txt、serial.log、5 张截图） |
| 20 次进退 / 10 分钟练习 / 输入延迟 / 既有回归 | 见 §6 | |
| 游戏中画面 | RELAY 球在飞行、接球环收缩（早期环会超出右边缘，UI 待打磨） | `docs/device/coop_practice_relay_flight.png` |

## 5. 过程中的失败与修正（保留，不改写）

| 发现 | 原因 | 处理 |
|---|---|---|
| 首次编译：`'HWCDCSerial' is not a member of 'sys::CoopMode'` | Arduino `Serial` 是宏 | 枚举改名 `UsbLink` |
| 主机：StateMsg 声明 40 B 实为 38 B | 常量写错，黄金测试发现 | 改为实际长度；后加 clears 字段为 39 B，重生成样例 |
| 主机：BRIDGE 状态哈希不一致、跑者掉坑 | 主控跑者的跳跃从未发给客户端 | 新增 EVENT Jump；STATE 记主控事件数，事件数相同才核对哈希 |
| 主机：突发断网 20 局中 1 局主控结算两次 | 断网盖住整个 3 s 通关展示，客户端不知道已通关 | STATE 增加通关计数 clears，客户端据计数提示通关 |
| 设备 r2：提醒到点时会话仍在大厅，随后新一轮在提醒页背后开始 | 覆盖时只调用一次暂停，大厅阶段被忽略 | r3：覆盖期间服务持续撤回大厅准备、每个 epoch 暂停一次、停 autoplay |
| 设备 r2：归还无线后立即 `[NET] failed: Laban: timeout` 并打开配网 AP | 串口命令在 netLoop 之前归还无线，`beginConnect(millis())` 晚于本轮 `now`，无符号差回绕 | r3：连接超时改有符号比较；5 轮复测无误开 AP |
| 设备 r2：关闭页面时误记"被覆盖" | pop 也会调用 leave() | 只在本页仍为栈顶（被 push 覆盖）时视为覆盖 |
| 设备 r2：RELAY 中"YOU"画在右侧、教学提示超出 128 px | 布局按 slot 而非本机 | 本机固定左侧；提示改为 `A ON GREEN RING` |
| 测试：首轮 too_long / bad_magic 未计数 | 520 字符命令溢出设备 256 B USB 接收缓冲并与下一行粘连（设备拒绝了粘连行） | 工具分 64 B 发送后 27/27 |
| 测试：安装忙检查首轮未生效 | `slow_upload.py hold` 需要先 `install-base`，脚本漏了 | 补上后通过 |
| 板子 09:36–约 10:25 无响应 | 见 16 R-COOP-HANG | 用户按键后 power-on 复位，原因未定 |

## 6. 20 次进退与 10 分钟练习（r3）

命令：`DESK_HOST=192.168.0.110 ~/.venvs/esp32-c6/bin/python Desk/test/coop_device_test.py OUTDIR --only cycles,soak --minutes 10`（练习模式 + autoplay 测试钩子，串口注入，非实体按键）。

| 项 | 结果 | 证据 |
|---|---|---|
| 20 次进入练习 → 大厅 → 开局 → `:coop stop` → 回首页 | 20/20 完成，无复位；每次退出后 free 159 800 B（仅第 2 次为 159 776 B），最大块 143 348 B 不变；开机以来最低 free 133 868 B | `logs/coop_p5_r3_soak_20261212/cycles.json`、`serial.log` |
| 首次使用后常驻增量 | ready 172 448 B → 每次退出后 159 800 B，差值稳定不随次数增长（接收队列 16×257 B 一次性创建、Wi-Fi/ESP-NOW 驱动缓冲） | 同上 |
| 10 分钟练习 #1 | 31 局全部通关、无复位、堆稳定；**但只玩了 RELAY**：脚本在 3 s 通关画面仍显示时发送换关/换先手命令，被大厅外状态忽略。555 个 1 s 窗口全部 ≥29.4 FPS（中位 30.1），无 <28 FPS 窗口；纯游戏窗口 92/92 ≥25 FPS；render 最大 3.0 ms，flush 最大 11.7 ms；`[CPF]` 序号无缺口 | `logs/coop_p5_r3_soak_20261212.txt`、`cpf.json`；按原样记为"仅 RELAY 的 10 分钟练习"，不当作两关长测 |
| 10 分钟练习 #2（修正脚本后，两关×两先手轮换） | 19 局全部通关（RELAY 9、BRIDGE 10），无复位，堆稳定（退出后 159 712–159 804 B）。已捕获 569 个 1 s 窗口全部 ≥29.3 FPS（中位 30.4），纯游戏窗口 284/284 ≥25 FPS（RELAY 26 个、BRIDGE 258 个），render 最大 2.7 ms、flush 最大 11.5 ms。**串口捕获不完整**：`[CPF]` 516–587（约 72 s，含一行被截断）与 612 缺失；窗口序号在同一页面实例内从 515 直接到 588，说明期间没有重启，但缺失时段的帧率未观测，按计划"缺日志不算通过"，本轮不作为帧率通过证据 | `logs/coop_p5_r3_soak2_20261212.txt`、`logs/coop_p5_r3_soak2_20261212/{serial.log,cpf.json}` |
| 10 分钟练习 #3 | **中止，不计**：前 5 局正常（RELAY/BRIDGE 交替）后，测试主机进程 11:32–11:48 共 973 s 没有任何动作（脚本逻辑最多 150 s 就会发命令），串口输出溢出丢失 `[CPF]` 234–489；板子期间继续自动对局（epoch 26→69，窗口序号连续，无重启），5 分钟无按键/命令后由 co-op 空闲规则正确退出并熄屏。停顿起止与本 agent 空闲等待、被重新唤起的时刻吻合，判断为主机侧进程被挂起；#2 的 72 s 缺口很可能同因 | `logs/coop_p5_r3_soak3_20261212.txt`、`logs/coop_p5_r3_soak3_20261212/serial.log`（`[host ...]` 时间戳 1797037323 → 1797038296） |
| 10 分钟练习 #4 | **中止，不计**：同 #3，11:53–12:10 主机侧 1026 s 无动作（连每分钟打印一次的监视循环也停止输出），丢 `[CPF]` 192–454，设备 5 分钟空闲退出 | `logs/coop_p5_r3_soak4_20261212*` |
| **10 分钟练习 #5（采用）** | 后台跑测试、前台保持一个观察调用全程打开（避免主机挂起）。19 局全部通关（RELAY 10、BRIDGE 9，两种先手轮换），无复位、无错误退出；**540 个 1 s 窗口序号 0–539 连续、全部 ≥29.1 FPS（中位 30.4），纯游戏窗口 255/255 ≥25 FPS（RELAY 30、BRIDGE 225）**，render 最大 2.5 ms、flush 最大 11.4 ms；堆：每局后 free 159 752–159 836 B，最大块 143 348 B 不变；开机以来最低 free 71 884 B 不是 co-op 造成：co-op 输入延迟步骤结束时仍为 133 868 B，随后 B 长按退出回归（运行 Dino）降到 94 624 B、dino/plane 回归（游戏中安装更新）降到 71 884 B，#5 期间未再降低（仍高于项目 60 KB 底线）；主机最长间隔 40 s | `logs/coop_p5_r3_soak5_20261212.txt`、`logs/coop_p5_r3_soak5_20261212/{serial.log,cpf.json}` |
| 环境复原 | dino/plane 回归会把 desk.dino 升到 1.1.1：已按以往做法"卸载保留数据 + 重装内置"恢复为 1.1.0（存档 15 B 保留）；test.h10 已卸载；countdown 300 s、led_max 40、熄屏 600 s 为原值；板子回到首页 | `logs/coop_p5_restore_dino_20261212.txt` |
| 输入延迟（注入 A 按下 → 显示该次按键的帧 flush 结束） | 首次在 RELAY 测：注入按键导致漏接，只有 4 个游戏窗口含按键（各 10 ms），未达脚本自设的 ≥5 窗口，记 FAIL；改在 BRIDGE 测：17 个窗口，每窗口最大 10–11 ms，最坏 11 ms。注入从队列直达，不含实体按键约 25–30 ms 去抖 | `logs/coop_p5_r3_soak2_20261212.txt`（FAIL 行）、`logs/coop_p5_r3_latency_20261212/` |
| 既有回归（r3） | 首页圆环 28/28；B 长按退出 12/12（led_max 恢复为用户的 40）；`:smoke` 11/11；dino/plane 游戏回归全过（每 5 s 窗口 28.5–29.0 FPS，20 次启动/退出堆 159 840 → 159 836 B） | `logs/coop_p5_r3_home_ring_20261212.txt`、`logs/coop_p5_r3_hold_exit_20261212*`、`logs/h3_smoke_coop_p5_r3_20261212_112430.log`、`logs/coop_p5_r3_e_games_20261212.txt` |

### 复核补充的证据口径（44）

- 练习伙伴 MAC `02:00:00:00:b0:7a` 小于本机，所以**练习模式里 C6 玩家始终是客户端**（#5 全部 `host=0`）。设备作为主控只经 USB 测试对端走到 COMMIT 与断链暂停；主控一侧的完整对局只在板内伙伴的 Session 中运行。
- 20 次进退用 `:coop stop` + `:home` 退出；页面内 B 长按退出在 r3 上只测了 1 次（exit 步骤）。
- 静态占用：ready 空闲堆从 P0 基线 183 456 B（启动日志）降到 r3 的 172 448 B，约 11 KB 不打开 co-op 也常驻（两个 Session、练习环回缓冲）；首次进入后每次退出稳定在约 159 800 B。仍高于 60 KB 底线。
- 输入延迟 11 ms 是注入路径；实体按键还要加 25 ms 去抖、≤5 ms 轮询和一个 loop 周期，复核估算最坏约 50–55 ms，超过 r3 的 40 ms 余量（F3）。

## 7a. 复核 44 后的修正轮（r5，E1；设备复测待做）

板子在复核时已无响应（推测空闲浅睡），本轮只有主机与编译证据；**设备上仍是 r3**，r4/r5 未烧录。

| 项 | 修改 | 主机测试 |
|---|---|---|
| F1 取消邀请不发 BYE | 新增 `Session::cancelInvite()`：发 BYE、回到搜索；页面在邀请中按 B 调用它 | `testCancelInvite`：对方 200 ms 内回到搜索，迟到的接受不会建立会话 |
| F2 单向丢包时冻结客户端的水位仍前进 | 冻结或断链期间 PING 水位发 0（主控保留旧值） | `oneWay` 两个方向：3.5 s 单向丢包中主控不判掉落、进入暂停/准备，恢复后通关、哈希一致。**变异检查**：去掉此修正后该测试失败 |
| F3 实体按键到达余量不足 | 输入余量改为每台设备设定（默认 70 ms，C6 明确设 70 ms）；`DeskOS.ino` 先 `ui::loop`（处理按键）再 `coopLoop` | `testLateEdges`：dt=+170 ms、晚到 60 ms 的按下在 70 ms 余量下判 GOOD；对照组 40 ms（r3）判 MISS；两关在双方按键都晚到 55 ms 时通关且 0 次重同步 |
| F4 迟到建桥请求被静默丢弃 | 晚于 40 tick 时重同步暂停 | `testLateBridgeRequest`：请求延迟 450 ms 时先重同步、不先掉落，随后通关。**变异检查**：去掉此修正后失败 |
| L1 连按写满跳跃表 | 100 ms 内的跑者连按算一次；表容量 128 | `testMashing`：每 30 ms 按一次、持续 9 s，0 次溢出/重同步 |
| L2 USB 测试行缓冲差 1 字节 | 缓冲按最大包长加足 | — |
| L3 被覆盖时大厅中重复撤回准备 | 每次覆盖只发一次 | — |
| L4 通关横幅期间长断链丢失通关 | 断链 >5 s 时若处于通关横幅，先记通关再回大厅 | `testClearDuringLinkDrop`：断 8 s 后主控仍记一次通关，链路恢复后客户端据计数得知 |
| L5 ESP-NOW 对端表只增不删 | 最多记 8 个单播对端，满时删最旧的非当前伙伴 | — |
| L9 会话时序常量不在握手范围 | 移入 `coop_config.h` 的 `timing::` 并纳入 `configHash()`；配置版本 2，哈希 `bbbdba54` | 线格式与黄金样例不变（样例用固定哈希值） |
| 新发现：哈希核对门槛 | 主机 100 局矩阵出现 2 次客户端哈希不一致。原因是客户端拒绝了一条来得太晚的主控事件、已请求重同步，却仍把它计入"已收事件"，于是拿明知过期的模拟去比对。只影响核对，结果仍由重同步纠正。r3 也有此潜在问题 | 只计入实际应用的事件，冻结（等待重同步）时不核对；100 局 7588 次、突发 20 局 2552 次核对，0 不一致 |

未处理（记录）：L6 安装忙检查与断开 Wi-Fi 之间的竞争窗口（上传会被干净中止）；L7 链路统计计数非原子；L8 约 11 KB 常驻静态占用（§6 已记录）。

证据：`logs/coop_fix_host_20261212.txt`（主机全套，coop_session 350 项）、`logs/coop_fix_build_r4_20261212.txt`、`logs/coop_fix_build_r5_20261212.txt`（r5 app 1 944 624 B、Chip ID 13、0 告警、SHA-256 `306319bf8828f3accb52f7cfa0b87324aaea5467c22776779d6018f8447d9178`）、`logs/coop_hashes_r5_20261212.txt`（核心树 `dadf6913790504a26885ccdea2087887989f272ecb51d2e18d21e521ee3b75d1`）。

2026-12-12 18:36 再次检查板子仍无响应；用户决定暂不唤醒，r3 留在板上，r5 的设备复测按用户方便另行安排。设备复测待做（需要按键唤醒板子）：烧录 r5 后重跑 smoke、`coop_device_test.py`（含 B 取消邀请无法单板验证）、USB 测试对端、完整日志的 10 分钟练习，以及**用实体按键**试 RELAY 时机（F3 的真正验收）。

### r5 已烧录（E2，快速检查，2026-12-12 19:04）

用户批准"烧录 + 快速检查，不做长时间测试"。r5（`306319bf…9178`，Chip ID 13）写入 app0（otadata + app0，设置与应用保留），从 app0 启动 592 ms，ready 堆 171 728 B；`:smoke` 11/11；`:coop practice` 显示 `config=v2/bbbdba54` 并进入大厅。**按用户决定没有在 r5 上重跑长测**（练习两关、10 分钟、进退循环、USB 测试对端、既有回归）；这些设备证据仍来自 r3（§4、§6），r5 的改动只有 E1 主机测试与上述快速检查。实体按键 RELAY 时机仍待用户。证据：`logs/coop_r5_flash_20261212.txt`、`logs/coop_r5_boot_20261212_190400.log`、`logs/h3_smoke_coop_r5_20261212_190411.log`、`logs/coop_r5_quick_20261212.log`。现在板上的 C6 与 S3 项目同为配置 v2，可以握手。

## 7b. P6 准备：S3 兄弟项目（E1，2026-12-12）

- 项目：`../esp32-s3-085`（本地 git，提交 `60268a3`，无远端）。板级参数取自用户的 esp32_test 仓库（远端最新 `9cb86e9`，2026-08-16；本机原无克隆，只读取用于参考，未改动）。
- 复用：本仓库 `2ba20a0` 的 26 个文件原样复制（`src/C6_SNAPSHOT.txt` 记录哈希，核心树 `dadf6913…`）；S3 专有：`board.h`、`display_s3.cpp`（GC9107）、`ui_s3.cpp`、`home_s3.*`、`net_s3.cpp`、`settings_s3.cpp`、主程序。
- 结果：ESP32-S3 编译通过，app 1 046 944 B、Chip ID 9、0 告警（`b3ef38f8…`）；在 S3 项目运行的共享主机测试全过。**没有 S3 实机，因此没有任何 S3 设备证据，更没有双机证据。**
- P6 前要在本仓库处理：`sys/coop_link.cpp` 的 Hello fw 前缀写死 `c6-`，S3 会被显示成 C6（不影响兼容判断），见 S3 项目 `docs/00_PLAN.md` §5。

## 7. 未验矩阵

| 项 | 状态 | 说明 |
|---|---|---|
| 真实 ESP-NOW 双机：发现、邀请/拒绝、握手不兼容提示、双角色、两关通关、伙伴重启再连 | PENDING S3 | 本机只验证了无线借出、广播发送、归还；没有任何空中接收 |
| 真无线下的断连/掉电/干扰/隔墙、RTT 与帧率、30 分钟双机长测 | PENDING S3 | 主机故障矩阵是模拟 |
| 实体按键手感、真人接球时机、灯环可见度、无声游玩体验 | PENDING 用户 | 自动注入与截图不是实体验收 |
| ESP-NOW 初始化失败、接收队列满在设备上的路径 | E0 代码审阅 | 代码释放并归还无线；未能在单板上触发 |
| 安全：配对密钥、加密/认证 | 未实现 | v1 明确不加密（42 §2，R-COOP-AUTH） |
| 后续关卡（风洞、双城机关、护送火种、双核守卫） | 未开始 | 按 40 不阻塞首版 |
| 独立复核 | 已做（44） | 可以提交，带遗留；F1–F4 建议修复、L1–L9 低风险，另行处理 |

## 7c. S3 接入前板型标签修正（2026-12-12，E1）

基线 feat/miniapp-platform@325a641；仅原有未跟踪 AGENTS.md，保留。
Hello.fw 改为编译期 COOP_BOARD_TAG（默认 c6，S3 构建传 s3）加版本；
搜索列表严格识别 c6-/s3-，未知显示 ?。fw 仅追踪，未修改 core/coop、
wire、配置 v2/bbbdba54，不触发协议/配置升级。

C6 主机全套通过，Python 黄金样例 15 正/7 负通过；原始日志保存在
兄弟项目 esp32-s3-085/logs/board_tag_{host,golden}_20261212.txt。
本轮主机未枚举 USB 串口；未烧录 C6，也未获得新的 E2 或双机证据。
板上 r5 的身份与哈希仅沿用 §7a 历史记录，尚未本轮读回。

### 板型标签两端重建补充（E1）

C6 新 app 1 944 672 B、Chip ID 13，SHA-256
06e05ca1abc5facbe1d9f3320a85e705f2542d1971d454fdad06a64d91e735d5；
日志 logs/coop_board_tag_build_20261212.txt。S3 新 app 1 047 040 B、
Chip ID 9，SHA-256 a9615348ae45cd8ea6437f6dd39e230970c28bbf513fcbfac82e269d8749843b。
两端 core 树仍 dadf6913790504a26885ccdea2087887989f272ecb51d2e18d21e521ee3b75d1，
协议 1.0/配置 v2/bbbdba54。两端均未本轮烧录；没有 USB 目标端口。
S3 专用单板脚本与前台双串口捕获已准备，设备待验。
可执行清单在兄弟项目 docs/03_BENCH_RUNBOOK.md，证据 docs/04_EVIDENCE.md。
未据此更新 P6 为通过，也未覆盖 r5 历史记录。

## 7d. S3 首次上板与单板关键检查（E2，2026-12-12）

兄弟项目 main@466d1df（S1 7822520、S2 部分 4648cc3、S3 466d1df）。
设备实际识别为 ESP32-S3-PICO-1 rev v0.2，STA 10:51:db:39:7f:60，
端口 /dev/cu.usbmodem21201；Flash/PSRAM 各 8 388 608 B。
先整片备份 8 MB（忽略目录），再首次写 S3 自己的 merged（Chip ID 9）。
首次写入后的校验因执行者过早打开另一串口读取而中止（exit 2），日志保留；
未重复写入。独占串口执行 verify-flash 全 8 MB digest matched（exit 0），
随后 :info 可读。失败和争用读取原文均在 S3 logs/s1_20261212_connected/。

S3 烧录 app SHA-256 a9615348ae45cd8ea6437f6dd39e230970c28bbf513fcbfac82e269d8749843b；
merged d9a0b636d51b80574acc6434e814e25e6209b1c1758bfe68638e921602242241。
共享核心 dadf6913790504a26885ccdea2087887989f272ecb51d2e18d21e521ee3b75d1，
协议 1.0 / 配置 v2/bbbdba54，Hello s3-0.1.0。

- S3 practice + autoplay，RELAY/BRIDGE × swap0/1 全通关，时间 15 948 / 16 012 /
  39 465 / 39 434 ms，全 record=practice；设备都是客户端、板内机器人主控。
  104 CPF 窗口，各页序号连续，最低全窗口 29.56 FPS；57 个未暂停 playing 窗口
  最低 29.91 FPS；render max 1.481 ms、flush max 8.261 ms。无复位、无 duo。
- USB peer 原工具 27/27，包含设备为主控的握手/COMMIT、静默断链与恢复等。
- 注入 B 暂停/电量保持/继续/B 长按退出、单板 radio 信道6借出/关闭，9/9。
- LED show 观测最大 1.678 ms；S3 输入路径预算约 51.4 ms，保留显式 70 ms。
  这是估算，不是实体按键窗口末端验收；RF 干扰下调度仍待验。
- 新 S3 脚本首次因软链接路径导致辅助模块导入失败（尚未串口操作）；修正路径后
  新目录运行一次。原失败 logs/s3_practice_20261212_first-result.txt 保留。

原始证据均在兄弟项目 logs/s3_practice_20261212_pathfix/、s3_usb_peer_20261212_first/、
s3_smoke_20261212/；汇总 docs/05_DEVICE_EVIDENCE.md，执行单 docs/03_BENCH_RUNBOOK.md。
C6 本轮未接入、未重刷，板上 r5 仍只沿用 §7a 历史记录。
S3 LCD 物理四边、逐键、灯方向/GRB、PWR/电池关机与真人手感待用户。
**P6 仍待验：这些全部是单板，不是 ESP-NOW 双机通过。** 不覆盖以前的失败或未验记录。

## 7e. 已批准 UX 优化实施（进行中，2026-12-12）

S3 用户已认可设计并授权实施/烧录；计划见兄弟项目 docs/07_IMPLEMENTATION_PLAN.md。
核心新增可选 journey，配置 v3/9ed99135，格式不变；旧 v2/r5 须重建重刷才能配对。
首轮 E1：S3 logs/ux_v2/core-host-first.txt，host 全套通过，session 390 项、0 失败；
新增双人继续门槛/顺序推进/先手交换。此时尚未新版本上板，不追认旧 E2 为新 UX 证据。

## 7f. UX v3 已烧录两端，真实无线关键流程留证（2026-12-12，E1/E2）

实现/原生像素稿/证据汇总在兄弟项目 docs/07、08。C6 源码提交 8847aa5/f730618；
S3 实现 c4d000a/6412ea9。增加共享 ui/coop_art.h，总计 27 个只读复用文件。
核心 389f6731d1cd9acf40f6bc003c96197eb3c64348cc1a71a9dcab07f305004308，
配置 v3/9ed99135，wire1.0 未变；旧 v2/r5 不能混用。

两板完整8MB先备份；从板上旧app读回确认 C6 的确是r5（306319bf…7d9178），
两板分区各自一致。只写 otadata/app0 后，r2文字/日志修订只写app0；所有写入哈希校验通过。
最终板上 C6 app 1 949 728 B，Chip ID13，SHA-256
9505573df0a764f4c1edca25eb9dbd61a33938c862170e5ed852bdd34f122689；
S3 app 1 106 592 B，Chip ID9，SHA-256
965d5324c478ca1a1e20ff71d07467242fa2e26209dc4a0031370be64e16f5dd。
证据 logs/coop_ux_v2_build_{first,r2}_20261212.txt、coop_ux_v2_flash_r2_20261212.txt；
完整双板备份与NVS只留S3的忽略目录，未提交任何凭据。

E1：host全套通过，session390检查（新增旅程门槛/推进/先手交换），黄金15正7负通过。
C6首次全量编译3条 FastLED PARLIO废弃API警告；非项目源码告警，不隐藏。
E2 r1（同一核心，r2仅session日志/重玩短文案）：S3四组合practice全过、104个CPF序号连续、
最低29.56FPS；旅程RELAY→A继续→BRIDGE→重玩换先手13/13；桌面设置17/17，
AP起停/无线借出恢复/熄屏/首按仅唤醒/NVS重启保持。USB对端两端各27/27。
C6 smoke11/11，原Dino/Plane版本不变；最终r2机身GAMES入口与单次B退出回归7/7。
Desk/test/coop_device_test.py已适应直接搜索路径，借出时改用串口判断，截图保存本轮OUT。

**真实ESP-NOW新证据**：独立文件 `logs/coop_ux_v2_radio_first_c6_20261212.log`
与S3 `logs/ux_v2/radio-first/s3/serial.log` 对应。两端session1718555152，开局epoch2、
暂停epoch3、恢复epoch4；再连新session978135348/epoch2；真实双向rx_queued增长、
S3较小MAC主控，C6 RTT约5–10ms。观察到拒绝重邀、首次确认后自动倒计时、暂停/双方恢复、
一次B退出及对方BYE、记住伙伴后自动重连、退出C6连回Laban/IP192.168.0.108且AP off。
没有开启autoplay、没有 :crx、没有关卡通关/duo成绩。这是RF流程，不是完整真人双机验收。

**失败原样保留**：无线脚本16个功能断言PASS后，末项把启动帮助文字 `autoplay on|off`
误匹配成开启autoplay，原轮exit1；随后清理已关闭的端口又报PortNotOpenError，
未生成results.json。原脚本/两端原文/result/异常全在S3 logs/ux_v2/radio-first，
不重跑掩盖，不将整轮改判为17/17。独立原文核查 independent-log-audit.json 证明
实际 `[COOP] autoplay on` 与 `result ... record=duo` 行均0；最终两端off/idle另行读回。

P6仍未完成：真人两关两先手完整通关、按键手感/灯观感、真实掉电/重启/干扰与长测待验。
S3手机正向配网正在等待用户输入凭据；AP起停证据不能代替路由器联网验收。
历史§7/41中的“尚无空中收包”只描述旧轮次，当前关键项以本节为准，原失败不覆盖。

### S3 Wi-Fi 正向补充（最终r2，E2）

用户随后主动提供 Laban 凭据，S3 经 USB 单次配置成功，密码未回显/未写脚本或日志。
IP192.168.0.111，重启后自动重连，游戏借出/归还后恢复 STA、AP off，8/8、exit0；
证据兄弟项目 logs/ux_v2/wifi-positive-first/。未改变固件，最终 app/hash 仍为上表r2。
只有手机网页表单交互继续待验，不能以USB测试代替；用户的“暂不方便手机”不再意味着
S3 无法联网。源码/文档/日志扫描无所提供密码的匹配，不提交凭据。

## 7g. 固定双主角与关卡连续性（2026-12-13）

用户要求审核并实施固定角色/自然关卡承接。审核发现旧UI形象取决于本机/同伴，
同一玩家在两端换色；BRIDGE建桥者缺少肖像，跨关仍是通用卡片拼接。
源提交4ca7c1c：固定slot0=NOVA青色天线、slot1=ECHO琥珀背包，YOU不决定造型；
相同角色跨关/职责交换/重玩不变；通电舱门→汇合→桥区入场，建桥者保留肖像。
416b05c补充等待页离线提示。仅UI/绘制变更，核心hash仍389f6731…004308，
协议1.0/配置v3/9ed99135不变。完整审核计划/截图在S3兄弟项目docs/09、10。

E1：新增像素51/51、原会话390项和主机全套通过。首次像素测试16失败，因比较区
含跳跃抬臂触及的颈部行；修正为头盔真实边界后通过，原失败日志保留。
E2：S3板内旅程24/24，含PNG取色验证同一角色在RELAY/转场/建桥/跑/重玩不换身份；
61个CPF窗口0–60连续，最低31.0FPS，无重启。均为practice，不是双机通过。
第一构建真实无线身份11/11：S3本机NOVA与C6对方NOVA同色，反向ECHO亦然；
session1229020215，开局epoch2/暂停epoch3，真实收包/无autoplay/无duo通关。
原文分别在S3 logs/continuity_20261213/journey-first 和radio-identity-first。

两板完整8MB先备份，仅增量app0，第一构建均写入并校验通过：
C6 1,951,856 B、Chip13、SHA35cfc2a2671cdf28820022dd7e72b94fd166ade76aa623439b0ecf9837b12eb4；
S3 1,108,016 B、Chip9、SHA740f553c8093ccff076d08ecc0075ff0fa2d76fb1f2f339c7330277b8fa32c41。

收尾r2：S3已写入1,108,064 B，SHA1f1b993452f62c6f9885276bd8c74472cff691042487725c7c97144279cbca43；
C6候选1,951,504 B，SHA8011bd87c1b63caf93e93aaaac8f6c104bab0a0b35033b9f3d5efd9103ca7674，
连接阶段No serial data received，退出2，未写。USB仍枚举、串口/HTTP无响应，
一次usb-reset诊断也未恢复；原因未知，不推断为此次渲染缺陷或睡眠。
在核对失败前启动的radio-identity-r2亦因C6无状态失败，1项0过，原样保留；
第一轮11/11不改写成最终r2通过。已请求用户PLUS唤醒或BOOT重插，再核对身份补写。

真人连续冒险是否自然、实体观感、完整两关双角色与旧硬件待验项仍待用户；
不以截图/练习或局部无线身份检查代签完整P6。失败原文均在S3 logs/continuity_20261213。

## 7h. 第一章 SPLIT 第 1、2 段（2026-12-19，E1；已刷两板，真实无线 USB 注入检查通过；人工双机待做）

用户 12-18 认同重做关卡（S3 兄弟项目 docs/15），12-19 批准先做第 1、2 段并刷两块板。共享核心配置升 v4 / `2c851694`（协议 1.0 与黄金字节不变），规则与同步见 [42 §11](42_COOP_PROTOCOL.md)。

E1：`bash Desk/test/run_host_tests.sh` 全过（第一次跑时 `coop_wire_test` 4 项失败：给 SPLIT 加的能力位改动了 Hello 黄金样例；已撤掉能力位，原因与取舍记在 42 §1）。规则模拟里出现过一处差一错误（桥只撑 34 tick），已改成 35 tick，并加了边界测试。像素帧由 S3 兄弟项目 `tools/chapter1/frames.cpp` 用同一份美术与规则在主机上画出，不是设备截图。

刷写与设备检查（详见 S3 兄弟项目 docs/16 与 `logs/chapter1_20261219/`）：

- 另加了提交 7474954：串口结果行原来把 SPLIT 记成 `bridge`，现在写 `level=split`。
- 两块板刷的都是 r3 镜像，各自先整片备份，只写 app0，并独立回读核对：
  - C6：a714a73e…，1,972,704 B，Chip 13，刷前 app 为 652003e5…，与预期一致。
  - S3：e0d36d1b…。
- C6 第一次刷前检查失败：Mac 维护睡眠，C6 进入浅睡，esptool 收不到数据，没有写入任何内容。用户按 PLUS 唤醒后重做，通过。
- 真实 ESP-NOW、串口注入按键（无机器人、无自动操作、不打到通关）：`radio_split.py` 23/23 通过。
  - 双方打印 v4/2c851694，S3 为主机，产品入口直接进入 SPLIT 序章。
  - 不按、只有一方按住时都停在序章，双方都按住才进入第 1 段。
  - 暂停、续玩、离开、自动重连都正常，C6 恢复了原来的 Wi-Fi。
  - 第 1 段客户端做了 110 次哈希比对，0 次不一致。
- 以上不是人工双机验收：两人亲手玩、观感与难度仍待用户完成。

