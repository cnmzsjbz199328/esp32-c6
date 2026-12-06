# 03 · SelfTest 测试说明

写法参考 [Waveshare-wulu/desk-buddy](https://github.com/Waveshare-wulu/desk-buddy) 的 `docs/TESTING.md`：能自动化的先自动化，剩下需要人眼和手的列成实机检查清单。证据等级沿用 01 号文档：E1 = 编译 / 主机测试通过，E2 = 单项真机验证，E3 = 连续运行 / 异常场景。

## 1. 主机测试（E1）

`st_model`（页面、焦点、动画、方向队列）和 `input`（去抖、单击 / 长按）是纯逻辑，只依赖 `<stdint.h>`，在电脑上用 c++ 编译运行：

```sh
bash SelfTest/test/run_host_tests.sh
```

输出 `host tests: N checks, 0 failed` 和 `theme check: ... clean` 即通过，退出码为 0。脚本同时运行 `tools/check_ui_theme.py`：页面和 LED 代码里不得出现颜色字面量，颜色只能来自 `ui_theme.h`。

说明：这台 Mac（Apple clang 17）上开 AddressSanitizer 的测试程序会在进入 `main()` 之前空转，所以脚本只开 UBSan，并用 `perl alarm` 限时 20 秒。

## 2. 编译、烧录、开机日志

```sh
bash SelfTest/tools/bench_baseline.sh            # 编译 → 检查 Chip ID 13 → 烧录 → 录 40 s 开机日志
PORT=/dev/cu.usbmodemXXXX bash SelfTest/tools/bench_baseline.sh
```

开机日志里应有 8 行 `[PASS|WARN|FAIL|INFO] 名称 ...`、`=== Summary: ... ===`，以及 `[MEM]` 行（启动时、画布分配后、测试结束后）。

## 3. 实机冒烟测试（E2，不需要人）

SelfTest 在 Overview 页收到串口命令 `t` 后，通过和按键相同的事件路径（`n/p/e/b` 也走这条路）自动走 4 轮、共 120 步：顺时针 8 步、3 连按突发（测试方向队列）、逆时针 8 步、进入详情卡、翻 8 张卡、返回。每一步都会核对页面和焦点。冒烟期间按实体键只会记日志，不会生效。

```sh
python SelfTest/tools/serial_capture.py <PORT> SelfTest/logs/smoke_$(date +%Y%m%d_%H%M%S).log \
  --seconds 120 --no-reset --send t --until "[MEM] now"
```

通过条件：出现 `[SMOKE] END passed=120 expected=120`，中间没有 `[SMOKE] FAIL`，没有重启。同时会输出：

- `[UIBENCH] anim/static frames=… avg_us=… max_us=…`：每帧渲染 + 刷新耗时。验收线为平均 ≤ 33 ms（30 FPS 节拍），P1 实测 11.5 ms。
- `[MEM] now free=… max_alloc=… min_free=…`：和开机时的 `after tests` 比，不应持续下降。

## 4. 串口截屏（E2，不需要人）

```sh
python SelfTest/tools/serial_screenshot.py <PORT> out.png              # 当前页面
python SelfTest/tools/serial_screenshot.py <PORT> card.png --keys e    # 先发命令再截屏，例如打开焦点项的卡片
```

截取的是设备上的画布（RGB565，4 倍放大），能证明渲染内容正确，但**不能**证明面板的偏移、颜色和亮度。后者属于实机检查清单（§5）。打开端口不会复位芯片。截图放在 `docs/ui_device/`。

一次截全部页面（Overview、8 张卡及其 PLUS 动作后的状态、Scan 页），并生成总览图：

```sh
bash SelfTest/tools/capture_ui_screens.sh <PORT>
```

注意：脚本会触发 LCD 图案、亮度、SD 重试、Wi-Fi 重扫、LED 模式和一次完整重跑；它只用串口命令，不需要碰板子。

## 5. 实机检查清单（需要人眼和手）

每次改动 UI 或硬件相关代码后，至少过一遍和改动相关的条目：

**开机与 Overview**
- 开机时环逐段填色，当前测试的那一段为蓝色并扫动，板上对应的 LED 呼吸闪烁；结束约 0.6 s 后进入 Overview。
- Overview 的焦点落在第一个 WARN/FAIL 项上；没有 WARN/FAIL 时落在 12 点（LCD）。
- 屏幕环和 LED 环同一方位颜色一致（LED 0 在 9 点、顺时针，映射 `(k+2)%8`）；焦点项的 LED 更亮。
- **LED 颜色顺序**：LED 卡切到 red / green / blue 时实物必须是红 / 绿 / 天蓝。如果红绿互换，说明颜色顺序不对（这块板是 RGB，见 `pins.h`）。
- BOOT 单击：焦点圈顺时针平滑移动一格，高亮 LED 同步移动；BOOT 长按：逆时针。连按不丢键。

**详情卡（P2）**
- PLUS 单击打开焦点项的卡片；BOOT 单击 / 长按翻下一张 / 上一张；PLUS 长按回到 Overview。
- 每张卡的 PLUS 动作都有可见结果（见 02 号文档 §5.3）。
- LCD 卡的边框四边（红 / 绿 / 蓝 / 黄）完整，内框间隙均匀。
- Light 卡切换 100 / 50 / 25 / 0 % 时亮度分明、不闪。
- Keys 卡测试模式下按键只显示、不导航；首按前有 10 秒，之后 5 秒无操作自动退出（D8）。**要在日志里确认**有 `[key] ... (keys test mode)` 行：原来只有 5 秒时，4 次实测有 3 次还没按就退出了；退出时日志会写 `off after N ms idle (a + b presses)`。

**空闲调暗（P4）**
- 不碰板子 60 秒：日志 `[UI] idle after 60000 ms: backlight ... -> 25%`，屏幕变暗。
- 变暗后第一次按键：日志 `[UI] wake` 和 `[key] ... (wake only)`，页面不变；第二次按键才生效。串口命令 `d` 可以立即调暗，方便复测。

**稳定性（E3，自动化）**
- 连续运行 1 小时以上、反复重跑测试 30 次以上，`[MEM]` 不持续下降，没有看门狗复位。不需要人：

```sh
python SelfTest/tools/stability_run.py <PORT> SelfTest/logs/e3_stability_$(date +%Y%m%d_%H%M%S).log --minutes 60 --min-reruns 30
```

2026-12-06 实际跑了缩短版：约 20 分钟、32 次重跑，结果见 02 号文档 §11.7。

每轮依次做：SD 重试、Wi-Fi 重扫、LED chase、背光 50 %、回 Overview、完整重跑、120 步冒烟。全程检查有没有复位或崩溃的特征（`ESP-ROM`、`rst:0x`、`Guru Meditation`、`abort()`、`panic`、`Backtrace`），并记录每轮 `[MEM] now`。最后一行 `[stability] END ... checks={...} -> PASS / PASS-SHORT / FAIL`，退出码依次为 0 / 2 / 1。判定由整份日志计算：不能有复位、崩溃或看门狗特征；每次重跑都要回到 Overview；整份日志不能有 `[FAIL]`；每次冒烟都要 120/120；free 堆没有下降趋势（斜率不低于 −8 B/轮，首尾下降不超过 1 KB）；重跑次数和时长都要达标。`--analyze <log>` 可以对已有日志重新判定。脚本不会主动复位芯片，并且有硬性超时。


2026-12-06 判定工具复核（E1，主机日志回放）：`~/.venvs/esp32-c6/bin/python SelfTest/test/stability_run_test.py`。每个 `r` 命令段必须先有 Summary 再有 Overview；每个 `t` 段必须依次有 BEGIN、精确的 `120/120` END 和一条 MEM，`[SMOKE] FAIL` 也会判失败。只允许最后一个已开始的冒烟在无 END、无 MEM、无正常收尾记录时作为人工截断，不能豁免未完成的重跑。空日志、零 MEM、零冒烟均 FAIL。时长使用最后一条主机命令时间作为保守下界，严格达到目标，不再使用 98% 容差。回放不增加真机运行时长，原 E3 仍为缩短版。
