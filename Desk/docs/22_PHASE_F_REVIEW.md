# 阶段 F 独立时间盒审查：本地应用商店

日期：2026-12-07。审查快照：`scratchpad/f-review3/`（F 状态，已去掉之后的 G 改动；C/D/E 已提交），F 差异 `scratchpad/f-review2/PHASE_F.diff`。审查者只读取快照、查看保存的截屏和日志、在快照根运行主机测试和只读探针。没有访问原仓库、串口、设备网络，没有烧录，没有做 git 操作。早先基于不完整快照 `f-review/` 的结论全部作废，本文不引用其中任何内容。`f-review2` 与 `f-review3` 的 `Desk/DeskOS`、`tools_test.py`、`build.sh` 逐字节相同，差别只在文档、测试脚本和设备日志。

**结论：提交前必须修复（只改文档 4 处，见 M1–M4；不需要改代码，也不需要重跑设备）。** 4 处都是证据写多了：1 处数量写多，1 处把没发生的按键说成发生了，1 处把设备上没执行的卸载归进 E2，1 处引用错了日志。改完后可以按时间盒带遗留提交，协调者对照本文核对即可，不必再审一轮。代码中没有发现必须先修的缺陷，低风险项（L1–L16）随遗留进入后续阶段。

## 独立验证

- **主机测试**（`OUT=f-review3/host-build bash Desk/test/run_host_tests.sh`，日志 `f-review3/host-tests.log`）：rt 157、budget_tick 12002、float_math 2471236、gesture 19、pair_window 29、repo 191、timer 42、timezone 33，均 0 失败。games_test 24 项中 20 项失败，原因都是 `file 'main.lua' not found`。这是审查环境造成的：`rt::AppSpec::app_dir` 只有 96 字节（`DeskOS/src/rt/runtime.h:32`），而快照路径有 142 字符，路径被截断。E 审查快照中的失败与此相同；E 自己在仓库路径下的 `logs/e_host_20261207.txt` 是 24/24。这一项属于 E 范围，与 F 无关。
- **tools_test**（先跑主机测试，生成 `host-build/repo_test`）：3/3 OK，用时 0.160 s，日志 `f-review3/tools-test.log`。**设备代码交叉检查确实执行了**：探针 `probe/count_cross.py` 给 `device_install` 加计数，共调用 20 次，16 次拒绝（全部负面样本），4 次接受（3 个 `Desk/apps` 包和 good 包）。见 `probe/count_cross.log`。
- **每个负面样本被拒的原因**（`probe/neg_probe.log`）：10 个新样本都因各自声称的规则被 `mapk.py` 和设备安装代码同时拒绝，错误码分别是 bad_manifest（id、version、mem_kb 24–128、desc 非 ASCII、重复路径、1–16 个文件）、file_checksum、trailing_data、bad_header（魔数）。"oversized manifest" 的拒绝原因是 `manifest size 4421 out of range (max 4096)`，确实是声称的规则。对照组排除了其他原因：只带 desc 80 和 author 32 的包被接受；只带未知键 `pad` 的小包也被接受。
- **截屏**（已逐张查看）：
  - `f_store_list.png`：标题、存储条 "120/2944 KB used"、选中 "Online catalog"（G 增加的行），下面是 Counter/Airplane/Bench。
  - `f_store_restore_row.png`："+ desk.dino  GET" 被选中，页脚 "A RESTORE  B NEXT"。
  - `f_store_detail.png`：Bench 的 v1.0.0 game、from local、pkg 4 KB、data 0 KB、mem 64 KB、save 8 KB，页脚 "A OPEN  B REMOVE"。
  - `f_store_confirm.png`：test.bench，三个选项，说明文字和页脚。
  - 布局没有重叠或越界。唯一的瑕疵是 "reinstall." 的句点被换行截掉，属于外观问题。
- **设备日志**：run1 `f_store_result_run1_20261207.txt` 18/19，唯一失败是降级返回 409，脚本预期 400，数据 13→13。run2 `f_store_result_20261207.txt` 19/19，数据 12→12。设备镜像是 G 候选（`g_app_hash_20261207.txt`，app 1833344 B，`1c0d84aa…`）。F 自己的构建 `f_build_20261206.txt`（1696352 B）只有编译证据，**从未烧录**。
- **差异核对**：PHASE_F.diff 只增加了 `restoreBuiltin`/`builtinRemoved` 和 `/api/apps/install_builtin`，没有改 `repo.cpp` 和 `InstallSession`，所以"F 未改安装管线"属实。

## 逐项 F1–F6

- **F1（E1）成立，但数量写错（M1）。** 交叉检查覆盖 16 类负面样本（原 6 类加 F 新增 10 类，`test/tools_test.py:54-76`），不是 19 类。同一格里列出的名称也正好是 16 个。另外，测试只断言"被拒"，不断言错误码（L16）。
- **F2：边界写清楚了。** 电脑浏览器上传沿用 A4 的 E2，真实手机 DEFERRED。`install_builtin` 现在已有设备 API 证据：run2 返回 200 `Reinstalled desk.dino 1.0.0`。页面按钮（`web/index.html:235`）读取 `r.message`，失败时 `api()` 抛出 `j.message`（`index.html:219`），字段与 `web.cpp:426-428` 和 `sendErr` 一致，但按钮本身没有点过。矩阵写"E1 编译"属于少报，可以接受。
- **F3：部分 E2 成立，行文过宽（M3）。** 有设备证据的部分：注入按键从启动器进入商店；列表加存储条；"+" 行在设备上恢复 dino（之后 data 0）；详情页；卸载确认页；取消返回详情。**没有设备证据的部分**：
  1. 在设备上执行卸载（Keep/Delete）。
  2. 卸载后连续两次 `pop()` 回到列表。
  3. A 长按"上一行"（见 M2）。
  4. "安装中"横幅（文档已注明）。
  5. 实体按键。

  另外，设备上运行的是 G 版 `store_screen.cpp`，比 F 多一行 "Online catalog"，列表截屏的页脚 "A OPEN" 也来自 G 的那一行。F 单独的镜像没有上过设备（L2）。
- **F4（E2）成立。** 损坏的 1.0.3 更新返回 400 checksum，1.0.2 保留并能启动（run2）。日志恢复和 fail_after_step 只有主机 E1（`test/host/repo_test.cpp:76,344-352`）。断电测试归 H10，标注正确。
- **F5（E2）成立，引用需更正（M4）。** A5 的不兼容/校验/非法路径/超大/垃圾/中断已核对：`logs/a_final_api_result_20261206_164546.txt:50-56`，56/56。F 部分：降级返回 409 downgrade、保留数据后恢复内置、非内置 ID 返回 400、删除数据、设备商店恢复后 data 0，都在 run2 中出现。空间不足只有主机测试（`repo_test.cpp:316`），标注正确。
- **F6（E2 沿用）成立。** 超大上传在读包体前返回 413（同一 A5 日志第 52 行）。A6 的堆数据有记录。内置包以 1 KB 分块从 Flash 常量安装（`appsvc.cpp:134-141`）。新路径在设备上也有堆读数：`g_boot_20261207_080619.log` 内置安装期间 heap min 259440，dino 336 ms、plane 346 ms。

## 计划与时间盒核对

- 00 §6 F 的范围和负面验证项，与 §7 F1–F6 能一一对上。
- 06 的"阶段 F 进行中"如实记录了：首次链接因构建缓存中残留的 `placeholders.cpp` 失败、板子离线、run1 失败原因。
- 16 的 R-F-HW 已更新：横幅、空间不足、实体按键未在设备上验证，test.bench 是残留应用。
- 板子离线期间（23:09–08:00）的所有版本都标为 BLOCKED 或"未运行"，没有写成通过的地方。
- 设备补测是在 1 小时时间盒外的次日 08:13 完成的。建议在 16 的计时记录中补一行"F 设备项 2026-12-07 08:13 在 G 候选镜像上补测"（低）。

## 缺陷与问题（按严重程度）

### 提交前必须修复（只改文档）

- **M1** `Desk/docs/00_PLAN.md:259` F1 写"19 类负面样本……同时被拒绝"，实际交叉检查是 16 类：计数探针显示 16 次拒绝，格中也只列了 16 个名称。改为 16，或补齐 3 个样本。
- **M2** `Desk/docs/06_EVIDENCE.md:216` 写"详情/确认页截到的是 test.bench（'上一行'落在它上面）"，这个说法是错的，A 长按在设备上没有生效。证据链如下：
  1. `test/f_store_test.py:150` 先发 `a.key("a","l")`，注入按下，按设计 1150 ms 后才松开（`ui/ui.cpp:270`）；但脚本 0.3 s 后就发出 `a.key("a","c")`。
  2. 这次 click 的松开约在按下后 0.4 s，早于长按阈值 600 ms（`ui.cpp:21`）。`Gesture::onUp` 因此把它判成 CLICK（`core/gesture.h:27-32`），长按没有触发。
  3. 恢复前 `sel_=4`，指向 "+ desk.dino"（`f_store_restore_row.png`）。恢复后列表按 id 排序（`core/repo.cpp` 中 repoList 的插入排序），变成 [catalog, demo.counter, desk.dino, desk.plane, test.bench]，第 4 行是 Bench。如果长按真的生效，打开的应该是第 3 行 Airplane。
  4. 截屏显示的是 Bench，说明那次按键只是在原索引上单击。

  需要改正这句话，并在 R-F-HW 中加上"商店 A 长按'上一行'未在设备上验证"。
- **M3** `Desk/docs/00_PLAN.md:261` F3 项目名含"更新/卸载"，状态写 E2，但只注明了横幅这一个缺口。需要补写：设备端执行卸载（保留/删除）及其返回路径未在设备上运行，只测了取消，记为 DEFERRED；设备商店没有"更新"动作，更新来自手机上传或 G 在线目录（f-review2 版本里有这句，f-review3 版本删掉了）。
- **M4** `Desk/docs/00_PLAN.md:263` F5 写"同日志……数据保留（13→13 B）"，但所引的 `f_store_result_20261207.txt` 中是 12→12。13→13 来自 run1。改正数字或出处。

### 低（随遗留提交，后续处理）

- **L1** `test/f_store_test.py:150`：长按后只等 0.3 s，见 M2。应改为至少 1.3 s，并核对打开的是哪个应用。
- **L2** `test/f_store_test.py:142`：`+1` 是为 G 的 catalog 行加的。拿 F 单独的固件跑时，B 会多按一次，回卷到第 0 行，A 打开的是详情而不是恢复，导致 "restore from the device store" 失败。F 提交里的脚本只适用于 G 及以后的镜像，应在注释或文档中写明，或者改为自动检测 catalog 行。
- **L3** `test/f_store_test.py:123`："removed built-in offered for restore" 是空检查：`/api/apps` 的 `builtin` 数组总是列出全部内置应用（`sys/web.cpp:312-316`）。应改为断言 dino 不在 `apps` 中。设备端的恢复行已由截屏证明。
- **L4** `test/f_store_test.py:107`：降级检查接受 400 或 409。按设计固定是 409（`web.cpp:332`），应收紧为 409。
- **L5** `test/f_store_test.py:119`：没有断言 `data_before > 0`。本次是 12/13 B，所以检查有效，但脚本不能保证以后也有效。
- **L6** `test/f_store_test.py:80-82,89`：截屏工具和输出路径都依赖当前目录是仓库根。没有 usbmodem 设备时，连纯 API 部分都会因 IndexError 退出。
- **L7** `sys/appsvc.cpp:186-187`（以及 E 中已有的 155-158）：`bi_removed` 的读改写在 `s_mu` 之外。设备上卸载内置应用与手机端恢复同一个内置应用同时发生时，理论上会丢失一次更新，下次开机会重装用户已删除的内置应用。多数交错会被停止握手串行化，所以是低风险。应把掩码读写移进互斥区。
- **L8** `tools/gen_builtin.py:18`：掩码位等于 BUILTINS 列表中的位置。如果新内置应用不加在末尾，位会错位。F 的 `builtinRemoved` 和恢复功能依赖这个约定（设计源自 E）。应注明"只追加"，或改为按 id 记录。
- **L9** `sys/web.cpp:425`：`hInstallBuiltin` 把所有失败都返回 409 install_failed，丢掉了 `instErrName` 和 `statusFor` 的映射（例如 no_space 应为 507）。message 保留了。
- **L10** `ui/store_screen.cpp:171`：重建列表后 `sel_` 按索引保留，所以恢复后光标从 "+ desk.dino" 跑到了 Bench（设备上已经出现）。另外，`appsReload` 要等到 `handleBus` 才执行，这段时间内 "+" 行还在，再按一次 A 会重装同一版本：无害，约 340 ms。建议按 id 保留选中项。
- **L11** `ui/store_screen.cpp:41`：如果在 `installBusy()` 检查之后有 HTTP 安装插进来，loop 上的 `uninstallApp` 最多要等 2 s（`appsvc.cpp:144`）。不会死锁，因为 2 s 小于 `busRequestStopApp` 的 3 s（`appsvc.cpp:31`），但这个大小关系是关键依赖，应写注释，或者 loop 调用时用 0 超时。
- **L12** `ui/store_screen.cpp:68-73`：`new desk::Manifest()` 没有判空。默认的 new 失败时会直接 abort，与 hApps、appsReload 的写法一致，属于信息项。另外构造时 `load()`、`enter()` 时又 `load()`，读了两遍。
- **L13** 交互（UX）：
  - 确认页默认选中 "Keep saved data"（`store_screen.cpp:60`），从详情页按 B 再按 A 就会卸载。可以考虑默认 Cancel。
  - toast 截断到 20 字符（`ui.cpp:241`），安装器的错误信息显示不全。
- **L14** `tools/build.sh:26-31`：清理逻辑已核对。路径含空格时加了引号，只在 `$CACHE/sketch/src` 内操作，`"$f".*` 只删掉副本旁边的 .o/.d，没有误删风险。它只在使用定制 SDK 时运行，默认构建路径没有覆盖。
- **L15** 手机页的内置应用卡片（`index.html:234`）显示"未安装"的内置应用，设备商店只显示"已删除且未安装"的。如果首启安装失败，两边显示不一致。
- **L16** `tools_test.py` 只断言被拒，不断言错误码（目前原因正确，由探针核实）。另外 `restoreBuiltin` 在 `res==nullptr` 时会在 `InstallSession::begin` 崩溃，但第 191 行的 `if (res)` 暗示它可以为空，两处不一致。

### 已核对、未发现问题

- **两次 `pop()`**：`pop()` 会立即 delete（`ui.cpp:208-217`）。但所有成员访问都在第一次 `pop()` 之前，第二次调用的是自由函数 `ui::pop`，`deliver()` 在 `event()` 之后也不再访问该屏幕（`ui.cpp:48-53`），所以没有释放后使用。
- **数组与字符串边界**：两个循环都受 `n_ < kRowsMax` 限制，各个 snprintf 的宽度都不超出缓冲区。
- **`restore_` 状态**：每次重建时逐行重置，`sel_` 会被钳制在范围内。
- **NVS 掩码**：恢复失败时不会清掩码（`appsvc.cpp:185` 先返回）。
- **`hInstallBuiltin` 的输入检查**：有认证；有 `validAppId` 和 `builtinFind` 两道校验；写进 JSON 的值都已经过清单校验。
- **在 HTTP 任务里调用 `installBuffer`**：与 hInstall 相同，提交阶段走 `busRequestStopApp` 握手，安全。
- **loop 阻塞时长**：在设备上同步恢复内置应用时，UI 冻结约 0.35 s（与首启安装同一路径的实测值），可以接受。
- **串口打开不复位芯片**：`open_store` 先设 dtr=True、rts=False 再打开，然后把 dtr 设为 False，从未拉高 RTS，与 `SelfTest/tools/serial_capture.py:61-64` 和 `serial_screenshot.py:31-34` 相同。设备随后仍停在商店各页面，状态连续，间接证明没有复位。
- **按键参数 g**：`L` 会被映射为 `l`（`DeskOS.ino:207`），`web.cpp:495-497` 接受 c/l/d/u/L。

## 移交与建议提交信息

改正 M1–M4 后提交。以下项目移交 H 或后续阶段：设备端执行卸载、A 长按导航、安装中横幅、空间不足的设备测试、真实手机和实体按键、L1–L16。

建议提交信息：

`feat(desk): phase F on-device store + built-in restore (F1 E1; F3-F5 E2 via injected keys on G candidate image 1c0d84aa; F6 E2 inherited A5/A6; device uninstall/A-long/installing banner/space-full deferred)`

不要写成 "all accepted"。本审查只同意按时间盒推进，不授权 push、PR 或公开部署。

审查产物（快照根）：`host-tests.log`、`tools-test.log`、`probe/count_cross.py|.log`、`probe/neg_probe.py|.log`。

---

## 主代理后续处理（不属于审查者原文，2026-12-07）

- M1–M4 已按审查修正：00 §7 F1 改为 16 类；F3 补写设备端卸载（保留/删除）与返回列表未在设备上运行（DEFERRED）、A 长按"上一行"未生效、设备商店没有"更新"动作；F5 改为 run2 12→12 B（run1 13→13 B）；06 删去"上一行落在它上面"的说法并写明原因。
- L1–L16 汇总为 `16` 的 R-F-LOW，移交 H 前处理；本提交不改代码。
- 提交范围：F 状态（`store_screen.cpp` 为加入 "Online catalog" 行之前的版本，`web.cpp` 相对 HEAD 只多 `install_builtin`，`tools_test.py` 不含 G 的 CatalogTest）。设备证据来自含 G 的候选镜像，F 单独构建的镜像（1696352 B）未烧录，已如实记录。
