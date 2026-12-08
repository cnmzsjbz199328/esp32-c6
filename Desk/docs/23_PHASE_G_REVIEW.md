# 阶段 G 独立审查（在线目录与设备自主安装）

日期：2026-12-07。审查快照：`/tmp/c6r-gh`（commit 5ea7ccf 的 `git archive`，7029 个文件）。只读取该快照的源码、文档和日志，并在快照内运行现有主机测试；未修改任何源码，未访问串口、设备网络（192.168.0.104 / c6desk.local），未烧录，未执行 git。本文件与 `27_PHASE_H_REVIEW.md` 是本次审查写入原仓库的仅有两个文件。审查者不是 G 的实现者。

**结论：可以按时间盒带遗留提交（G 已在 8dd73ce 中提交，本审查不要求回退）。** 安全主链路成立：先验签再解析、验签与解析都通过后才写 NVS 序号、安装以签名目录条目里的 SHA-256 作为期望值、截断/超时/非 200 都不会安装且旧版保留、状态消息不把外部字符串当格式串。netjob 16 KB 栈的修复在所测路径上有约 50% 余量。没有发现会造成错误安全结论、崩溃/变砖、数据丢失或文档虚报通过的缺陷；但有一条信任撤销缺口（L1）和一条证据表述需收紧（L2），建议下一次提交前处理。

## 独立验证（E1）

- `OUT=/tmp/c6r-gh/host-build bash Desk/test/run_host_tests.sh`：全部通过——runtime 157、budget_tick 12002、**catalog 54**、float_math 2471236（最坏 1 ULP）、games 24、gesture 19、pair_window 29、repo 191、timer 42、timezone 33，0 失败。输出 `/tmp/c6r-gh/host-tests.log`。
- `tools_test.py -v`：6/6 OK（含 `CatalogTest` 的签名/错公钥/回滚/篡改目录/篡改包/参考服务故障注入）。输出 `/tmp/c6r-gh/tools-test.log`。仅有 `catalog.py:132` 未关闭文件的 ResourceWarning，不影响结果。
- 与 `logs/g_catalog_host_20261206.txt`（54/54）、`g_tools_test_20261206.txt`（6/6）一致。这是 E1，不替代设备证据。

## 重点逐项核对

**1. 先验签、后解析：成立。** `sys/catalog.cpp:127-143` 先把 `catalog.json`（上限 16 KB，`:99` 在 memcpy 前检查长度）和 `.sig`（上限 80 B）收进缓冲，`:139` `verifySig` 对原始字节做 SHA-256 + ECDSA P-256 验签（`:66-69` 加载曲线、读公钥、`mbedtls_ecp_check_pubkey` 校验点、读 DER 签名），通过后 `:144` 才调用 `catalogParse`（cJSON）。验签前唯一处理未认证字节的是长度受限的拷贝和哈希，没有 JSON 解析。cJSON 只在签名通过后运行，所以深嵌套 JSON 造成的递归栈消耗只可能来自受信发布者（见 L5）。

**2. seq 防回滚的顺序：成立，有小缺口。** `:144` 解析失败即 break；`:146-154` 比较 seq，旧序号拒绝且不写 NVS；`:155-156` 只在验签+解析+seq 都通过后写 `cat_kh`/`cat_seq`，然后才替换内存中的目录。错公钥、篡改目录、解析失败、回滚四条失败路径都在写 NVS 之前退出。设备 run2 串口与此相符（`g_catalog_serial_20261207.log`：回滚只打印 `rollback refused`，错公钥只打印 `signature check FAILED`，两者都没有 `verified catalog` 行；NVS 写入本身不打日志，"未写入"来自代码路径而非日志）。缺口见 L3（两次写非原子、返回值未检查、公钥身份用 32 位 FNV 且区分大小写）。

**3. 安装以签名目录的 SHA-256 为准：成立。** `doInstall` 在锁内从已验签的 `s_cat` 复制条目（`:180-184`），`:199` `s.begin("catalog", e.sha, &res)`；`core/repo.cpp:124-125` 保存期望值，`:294-298` 在 `finish()` 对接收到的全部字节算 SHA-256 并与之比较，不一致返回 `InstErr::Expected`，发生在解包和切换之前。期望值不来自包本身或未签名来源。`:210` 另外要求实收字节数等于签名条目的 `size`。主机 `repo_test.cpp:307-311` 覆盖了"包自洽但哈希与目录不符→Expected"和"哈希正确→安装"。设备上 G2 的成功安装说明期望值的传递和十六进制解码在正例上是对的；反例只在主机上测过（见 L2）。

**4. 截断/超时/非 200/中断：成立。** `httpGet`（`:77-110`）：关闭自动重定向（`:82`），非 200 失败（`:91`），Content-Length 超上限拒绝（`:92`），逐块累计超上限拒绝（`:99`），读错误失败（`:97`），有 Content-Length 时实收不等即失败（`:104`）。包下载失败走 `s.abort(err)`（`:212`），`Installer::fail` 关闭并删除 `/tmp/in.mapk`（`core/repo.cpp:101-108`），不进入 staging/rename，旧版保留。设备 run2：截断（6022/12044 B，`read error/timeout`）、断开（`HTTP -1`）、12 s 延迟对 8 s 超时（`HTTP -1`，会话 8034 ms）三种都 "nothing changed" 且 dino 保持 1.0.0，随后正常服务下 1.1.0 安装成功。补充一点（E0，未在设备上验证）：IDF 的 `esp_http_client_read` 在读超时时可能返回 0，此时没有 Content-Length 的响应会被当作正常结束；目录有签名、包有 `size` 与 SHA-256 兜底，不影响安全结论，只影响错误信息。

**5. 格式串：成立。** `setMessage(fmt, a, b)`（`:40-43`）的全部 11 处调用都用字面量格式，外部内容（`err`、`id`、序号）只作为 `%s` 参数；`core/catalog.cpp:20` 的 `fail` 与 `core/repo.cpp:111` 的 `abort` 也都是 `"%s"` 包装。UI 侧 `textWrap(v.message)`/`toast(...)` 不是 printf 类接口。手机页 `renderCat` 对所有目录字段使用 `esc()`。

**6. netjob 栈：修复合理，结论限于所测路径。** run1 串口 `g_catalog_serial_run1_20261207.log:5-9`：netjob 在开始接收目录包后触发 `Stack protection fault`，栈边界 0x4084c4b8–0x4084e4b0 即 8184 B，复位原因 panic，与 06 记录一致。修复（`:93` 读缓冲改为静态、`:261` 栈 16 KB、`:233` 每个作业打印高水位）后 run2：刷新（含 ECDSA）后剩余 13528 B，第一次安装（新应用）后 8264 B，之后截断/断开/超时/更新安装/篡改包/回滚/错公钥各作业都保持 8264 B，即最深路径约用 8120 B。原 8 KB 即使去掉栈上 1 KB 缓冲也不够，两项改动都需要，06 的说法成立。已覆盖：新装、覆盖更新（`finish` 中栈上 `Manifest old` + `ids[24][41]`）、带 IDF 错误日志的失败路径。未覆盖见 L5。
另：`static uint8_t buf[1024]` 写在模板函数里，三种 lambda 各生成一份，实际占 3 KB BSS；只有 netjob 顺序调用，无并发问题（信息项）。

**7. 矩阵 G1–G7 与日志核对。**

| 行 | 文档声称 | 审查结果 |
|---|---|---|
| G1 | E1：工具 6/6、catalog_test 54/54 | 成立，本次复跑一致 |
| G2 | E2（API 路径）；设备浏览页仅编译 | 成立。`g_catalog_result_20261207.txt` 13/13，demo.counter `source=catalog`。浏览页未操作/截屏如实写明 |
| G3 | E2：设备 `/api/catalog` 与签名 catalog.json 一致 | 成立（id/version/size）；"手机页读同一接口"是代码事实（E1） |
| G4 | E2：1.0.0→1.1.0 state=update，故障后安装成功 | 成立 |
| G5 | E2：截断/断开/超时均保持旧版；"断网"用断开代替 | 成立，代替说明如实 |
| G6 | E2：篡改包、旧 seq、他人私钥 | 回滚、错公钥成立。**篡改包样本只翻转了尾部 32 字节校验区的最后一字节**（`g_catalog_test.py:150`），被包自身校验拦截（`package checksum mismatch` = `InstErr::Hash`，`core/repo.cpp:293`），没有走到签名哈希比对（`:298`）。见 L2 |
| G7 | TODO(用户) | 成立，未做公网部署 |

run1 的 5 项失败（panic 导致）保留在 `g_catalog_result_run1_20261207.txt`，没有被改写；run2 是修复镜像（app sha256 `6947d010…`）上的完整重跑。时间盒：编码 23:23–00:00，设备测试 08:12–08:15，按实际工作时间约 1 小时，墙钟远超，`16` 已如实记录。

## 遗留 / 建议

- **L1（信任撤销缺口，建议下次提交前修）** 修改目录地址或公钥后，内存中按旧公钥验签的目录不会作废：`web.cpp:656-666` 只保存设置，`DeskOS.ino:213` 处理 `SettingsChanged` 时不通知目录服务；`catalogView()` 继续返回 `verified=true`（`sys/catalog.cpp:271-274`），`catalogRequestInstall`/`doInstall` 仍可从旧目录安装，且包地址按**新**的 `catalog_url` 解析（`:187-189`）。场景：主人怀疑旧签名密钥泄露，把公钥换成新钥或清空公钥以停用目录；在重启或新目录刷新成功之前，设备与手机页仍显示 "signature verified"，并允许安装旧目录（可能由泄露密钥签名）中的条目。完整性仍受旧条目 SHA-256 约束，且需要已配对的主人操作，所以不列为必须修复。修法：设置中 url/key 变化时清空 `s_cat`、`verified=false`；`doInstall` 使用目录获取时的 URL。`g_catalog_test.py:169-170` 结束时把 url/key 恢复为测试前的值，而内存中最后一次验签通过的目录（seq0+1）会一直保留到下次重启，所以测试结束后设备就处在这种状态。
- **L2（证据表述）** G6 "篡改包" 的设备证据只证明"破坏包自身校验的包被拒"。核心性质"自洽但不同于签名条目的包被拒"（攻击者重算尾部即可满足）只有主机 `repo_test` E1 与代码审查。00 §7 G6 应注明"签名哈希不符路径设备上未单独测，主机 E1"；补一个真机用例：发布后用另一份合法自洽的包替换 `pkgs/` 文件，期望 `package does not match the catalog hash`。
- **L3** `sys/catalog.cpp:155-156` 两次 `nvsPutU32` 非原子且未检查返回值：在两次写之间掉电会得到"新 kh + 旧钥的 seq"，可能让新钥的合法目录被误拒（失败方向安全）；写入失败则本次不记录序号，防回滚记忆没有更新。`:146` 用 32 位 FNV 哈希公钥的**十六进制字符串**，而 `fromHex` 接受大写（`core/sha256.cpp:110`）、设置原样保存（`web.cpp:666`），同一公钥改写大小写或 A→B→A 切换都会把记忆的 seq 清零。都需要已配对的主人操作。建议用 `cat_kh`+`cat_seq` 单个 blob 写入、检查返回、对 65 字节公钥本身做 SHA-256 或在保存前统一小写。
- **L4（测试工具）** `tools/catalog_server.py:40-43` 的 `--truncate` 分支直接 `os.path.join(self.directory, path)`，未像父类那样规范化路径：故障注入模式下，局域网内任何人请求 `/pkgs/../../<文件>` 可读到服务目录外文件的前一半。仅在测试期间、局域网、带 `--truncate` 时存在。改为使用 `self.translate_path(self.path)` 并确认结果位于目录内。
- **L5（栈余量范围）** 8264 B 余量只覆盖所测路径。未测：LittleFS 接近满或碎片化时的块分配/压缩深度；受信发布者签出的深嵌套 JSON（cJSON 默认嵌套上限 1000，栈消耗随深度增长）；将来加 TLS。保留 `:233` 的高水位日志；`catalog.py check_catalog` 可限制嵌套深度；改动安装路径或加 HTTPS 时重新测量。
- **L6（堆）** 刷新时同时存在 16 KB 下载缓冲、新 `Catalog`（按结构体布局约 9.6 KB）、旧 `s_cat` 和 cJSON 树（16 KB 目录可达数十 KB 小块），不受运行时 48 KB 堆保底约束；游戏运行时刷新/安装目录未测（H9 只测了手机上传安装）。H 补一次"游戏中目录刷新+安装"的堆与帧测量。
- **L7（只影响受信输入）** `hCatalog` 用 14 KB 固定缓冲（`web.cpp:444`），32 个条目且名称/描述全是需转义字符时可能超出，`Json` 溢出后不报错，返回被截断的 200 响应；`core/catalog.cpp:105-110` 对 `size` 不要求整数、对 `api` 不做范围检查（超范围 double→int 是未定义行为）。都需要受信发布者签出异常目录才会触发。
- **L8** 设备接受与已见相同的 `seq`（`:148` 用 `<`），`catalog.py publish` 也不检查 seq 是否大于上次发布：发布者若用同一 seq 发两份不同目录，旧的那份可被重放。`publish` 应读取输出目录中已有的 seq 并要求严格递增。
- **L9（可用性）** 下载只有每次套接字操作 8 s 超时，没有总时限：恶意或很慢的服务器每 7 s 发 1 字节，就能长时间占住 netjob 和安装互斥锁（期间手机上传返回 busy、固件 OTA 被拒、卸载等待 2 s 后失败）。建议给 `httpGet` 加总截止时间（例如 60 s）并允许从界面取消。`busy` 只在任务被唤醒后才置位（`:229`），客户端在 `request()` 之后立刻读状态可能看到旧消息；测试用 0.5 s 等待掩盖了这一点。
- **L10（沿用 R-G-CAT）** 设备端 Online catalog 浏览页未在设备上操作/截屏；`HTTP -1` 用户提示不友好；真实断网/关路由未测；手机页目录界面未用真实手机验收。已列入 24 清单 B5。

## 提交与表述

G 的提交信息 "signed catalog ... (G E1/E2 ...)" 与证据等级相符。建议在 00 §7 G6 证据列补一句 L2 的限定，并在 16 的 R-G-CAT 中加入 L1、L9。本审查不授权 push、PR 或公网部署（G7 仍需用户许可）。AGENTS.md 不属于交付内容。

**结论：可以按时间盒带遗留提交**（遗留 L1–L10，L1、L2 建议优先处理）。
