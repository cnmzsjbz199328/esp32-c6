# 41 · S3 固件接入双星接力

> 2026-12-12 更新：S3 已到位，UX v3 两端已烧录，真实无线关键流程已留证（43 §7f）。完整真人两关与P6长测仍待，下文早期“尚未到位”状态保留为历史。最新 S3 实施/证据见兄弟项目 docs/07、08。

日期：2026-12-12。此文件是未来 S3 agent 的入口。C6 侧 P0–P5 已实施（证据见 [43](43_COOP_EVIDENCE.md)），协议见 [42](42_COOP_PROTOCOL.md)。**S3 尚未到位，任何无线双机结论都没有；P6 待验。**

> 2026-12-12 更新：S3 项目已建立在 C6 仓库旁的 `esp32-s3-085`（用户决定：只做 CO-OP 的精简固件、以 C6 代码为基础）。它原样复用本仓库 `Desk/DeskOS/src` 的 26 个文件（共享核心、按键与灯驱动、co-op 服务与页面等），用该项目 `tools/sync_core.sh --check` 防止漂移；S3 侧只有板级层（GC9107、引脚、电源锁存）、精简 UI 与无线/NVS 薄层。已能编译（E1），尚未上板。之后在那个目录做专项开发；被复用的文件仍在本仓库修改。下文的"适配层"指这些 S3 专有文件。

## 从哪里开始

1. 阅读 S3 项目自身 AGENTS.md 与硬件说明，再读本交接包 PLAN（40）、42、43。S3 板型/屏幕/引脚/Flash/PSRAM/工具链尚未确认；不得沿用 C6 的 `board.h`、分区表、编译参数、烧录地址或任何 C6 `.bin`。
2. 检查 `c6-coop-reference` 是否有效（`python3 Desk/tools/link_coop_s3.py /实际/S3项目 --dry-run`），读交接包 README。C6_FIRMWARE 指向 C6 的 DeskOS 源码，C6_APPS 提供单键游戏参考；它们是实时引用，编辑会修改 C6 原件。S3 专用适配写在 S3 项目。
3. 先在 S3 机器上跑共享核心的主机测试（见下），确认拿到的核心与 43 记录的哈希一致，再接硬件。

## 共享核心（同一份源码，不分叉）

| 文件 | 作用 | 依赖 |
|---|---|---|
| `core/coop/coop_wire.{h,cpp}` | 包头/载荷显式小端编码，解码错误分类 | 仅 `<stdint.h>` `<string.h>` |
| `core/coop/coop_config.{h,cpp}` | RELAY/BRIDGE 参数、配置版本与哈希 | wire |
| `core/coop/coop_game.{h,cpp}` | RELAY 接球判定、BRIDGE 固定步进与 64 tick 回滚历史 | config |
| `core/coop/coop_session.{h,cpp}` | 发现/邀请/可靠通道/时钟/开局/暂停/断链/主控提交 | 以上 |
| `core/coop/coop_bot.{h,cpp}` | 练习伙伴/测试玩家（只调用 Session 的公开输入函数） | session |
| `Desk/test/fixtures/coop/golden_v1.txt` | 黄金字节，C++ 与 Python 两套解码器共读 | — |
| `Desk/test/host/coop_{wire,game,session}_test.cpp` | 主机测试（文件头 `// SOURCES:` 列出要编译的源） | — |

全部是标准 C++17，无 Arduino/FreeRTOS/GPIO 依赖。共同修改先在 C6 落地、升协议或配置版本、更新 42/43 与 fixture，再同步 S3；S3 特有差异只放在适配层。

主机测试（任意机器，路径以 C6 的 `Desk/` 为当前目录）：

```sh
bash Desk/test/run_host_tests.sh                  # 全部，含三项 coop 测试（UBSan）
python3 Desk/tools/coop_peer.py --selftest        # 独立 Python 解码器核对黄金样例
```

## S3 需要自己写的适配层（参照 C6 实现，不直接编译它们）

| 内容 | C6 参照 | S3 要点 |
|---|---|---|
| 会话服务 | `sys/coop_link.cpp`：持有 `coop::Session`，loop 任务里 `onPacket` → `tick` → 处理 `popNote`（日志、NVS 记伙伴） | 只在一个任务里驱动 Session；Session 不是线程安全的 |
| 链路 Transport | `RadioLink::send`：未知单播对端先 `esp_now_add_peer`（channel 0 = 当前信道，`WIFI_IF_STA`，不加密）再 `esp_now_send` | 确认 S3 的 IDF 版本回调签名。C6 的 IDF 5.5.5：`recv(const esp_now_recv_info_t*, const uint8_t*, int)`、`send(const esp_now_send_info_t*, esp_now_send_status_t)` |
| 接收回调 | 只做长度检查（<24 计 short、>250 计 long）并复制进 16 深度固定队列，满则计 full | 回调里不绘图、不跑游戏、不写 NVS |
| 无线所有权 | `sys/net.cpp` 的 `netAcquireRadio(6)` / `netReleaseRadio()`：暂停 STA 重连、AP、mDNS，保留凭据，固定信道；安装/OTA/目录作业忙时拒绝；netLoop 与浅睡在借出期间不动无线；恢复时按原策略重连 | S3 若有自己的 Wi-Fi 管理，必须加同样的显式所有权，而不是直接 `WiFi.mode()` |
| 屏幕与按键 | `ui/coop_screen.cpp`：A 按下 = 动作/确认，A 松开转 `actionUp`，B 单击 = 下一项/暂停/准备，B 按住 1 s = 离开（通知同伴）；被系统页覆盖时调用 `coopSetCovered(true)` | 渲染同一 128×128 逻辑视野；大屏只缩放或居中，不得多显示前方障碍。无第二键时另设计局外退出，不臆造 GPIO |
| LED | 进行中：RELAY 电量 / BRIDGE 段进度为环形进度；暂停与断链呼吸；搜索忙碌；接球结果闪烁 | 少灯/无灯时屏幕已有完整表达，灯只是增强；不假设 C6 的 RGB 顺序/针脚 |
| 时间输入 | 按键边沿时间戳（本地 ms）原样传给 `actionDown(edge, now)`；loop 中先处理按键再运行 co-op 服务 | 保留去抖与时间戳；按 S3 自己的去抖、轮询与 loop 周期估算按键最坏到达延迟，调用 `Session::setInputDelayMs()`（C6 用 70 ms）。这个值只保护本机按键，不需要与 C6 相同；会话时序常量在 `coop_config.h` 的 `timing::` 中，属于握手哈希，不得单边修改 |
| 空闲/电源 | 有伙伴的会话中保持亮屏；持有无线时禁止浅睡；搜索 3 分钟、会话 5 分钟无按键自动退出 | 接入 S3 自己的提醒/暂停/休眠/OTA 所有权 |
| USB 测试链路 | `:coop serial` 打印 `[CTX]`，`:crx` 注入；`Desk/tools/coop_peer.py run` | 可选；方便没有第二台板时测 S3 的会话层 |

如果 S3 当前不是 DeskOS，不需要移植 DeskOS 或 Lua；用本机原生页面承载 Session 即可。构建系统应显式添加共享源并在编译日志里确认它们真的被编译（Arduino 对 sketch 外源码、软链接的处理不可假定，可用固定 commit 的 vendor 快照或子模块）。

## 每次同步的约定

- C6 为共享核心的规范来源。握手验证：协议主版本、游戏 ID、配置版本与哈希、能力位；固件标识与核心哈希只用于追踪。
- 记录两项目 commit、共享源文件列表与 SHA-256、编译器/SDK、协议/配置版本、app 镜像哈希；共享树有未提交变更也要记录。
- 软链接跟随工作区变化，不能固定版本或同步已烧录镜像。核心变化后两端都重建、重跑主机测试与设备检查。
- 移动项目后用 `link_coop_s3.py` 检查/重建入口；已有链接不同或失效时工具拒绝覆盖。

## 硬件到位后的验收顺序（P6）

1. 确认真实 S3 板型和芯片，使用 S3 项目的正确分区、上传方式及备份策略；绝不烧 C6 `.bin`。
2. 跑共享主机测试 / 黄金样例，编译 S3，确认共享源码参与构建，记录哈希（与 43 中 C6 的核心哈希对照）。
3. C6 与 S3 相互发现、邀请/拒绝、双方准备；记住伙伴后重启再连（`*` 标记）；版本/配置不符时明确提示。
4. 两关各玩两种角色（大厅 START 切换先手；BRIDGE 第 3 段自动换跑者），主控由 MAC 决定、与芯片型号无关；检查 UI、按键、灯环、无声游玩。
5. 一端暂停/退出/提醒覆盖，双方冻结；继续必须双方准备。断连 2 s 内无事、2–5 s LINK LOST 后需双方准备、>5 s 回大厅保留检查点；对端重启/掉电后不自动判另一方失败。
6. 隔墙/干扰、迟到与重复包、丢包恢复、不同启动时间、STA/AP 恢复（离开后 C6 重连原网络、不误开配网 AP）、异常退出与 OTA/安装忙时拒绝；双方各自保留串口日志，用 session/epoch 关联（`[COOP] phase/note/status` 行）。
7. 双机连续合作至少 30 分钟、20 次进退：无重启、无重复结算、退出后网络恢复；报告 RTT（`:coop status` 的 rtt）、帧率（`[CPF]`）、堆与中断次数。真人主观时机/默契体验单独记录，按结果调共享参数（升配置版本）并重建两端。

## 状态记录

在 S3 仓库保存实际适配路径、引脚来源、构建/烧录命令、两端哈希、测试结果与待验项；C6 的 43 中同步追加结论，不覆写历史失败。只有真实双机完成上述检查才结束 P6。
