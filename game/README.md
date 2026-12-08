# Game app

这是 ESP32-C6-LCD-0.85 的独立 Arduino app，包含从桌面 msu2-mini/games/ 移植并适配的两个单键游戏：恐龙跳和开飞机。游戏运行在 128×128 ST7735 屏幕上，分数和最高分保存在 ESP32 NVS 中。

## 按键

- **PLUS（A）**：开始、重玩；恐龙跳时按下起跳，按住跳得更高；开飞机时按住爬升，松开下降。
- **BOOT（B）**：菜单中切换游戏；游戏中短按暂停/继续，长按 1 秒返回菜单（松开才算单击，长按不会先触发暂停，与 C6 Desk 一致）。
- 暂停或结束时，PLUS 继续/重玩，BOOT 长按回菜单。

## 编译

需要 Arduino-ESP32 核心和 Library Manager 安装的 **GFX Library for Arduino**。使用与本仓库其他 C6 示例相同的板卡选项：

    arduino-cli compile --fqbn esp32:esp32:esp32c6:CDCOnBoot=cdc,FlashSize=8M,PartitionScheme=default_8MB game

app 使用 LCD 的共享 SPI2 总线（SCLK=GPIO1、MOSI=GPIO2），LCD SPI 频率为 40 MHz。它不初始化 SD 卡，也不依赖 SelfTest 的页面状态。
