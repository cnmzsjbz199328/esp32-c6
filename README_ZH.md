# 微雪 ESP32-C6-LCD-0.85

[English](README.md)

ESP32-C6-LCD-0.85 是一款基于 ESP32-C6 的小型开发板，配备 0.85 英寸 128 × 128 彩色 LCD，支持 Wi-Fi 6 和 蓝牙 5（LE）无线通信，并集成音频输入输出、TF 卡槽、可编程 RGB LED、用户按键及电池管理等功能，适用于迷你智能显示、语音交互、物联网终端及其他紧凑型嵌入式应用的开发。

- [购买链接](https://www.waveshare.net/shop/ESP32-C6-LCD-0.85.htm)
- [产品文档](https://docs.waveshare.net/ESP32-C6-LCD-0.85)

<img src="assets/ESP32-C6-LCD-0.85-EN-1.webp" alt="微雪 ESP32-C6-LCD-0.85" width="500">

## 仓库结构

本仓库提供 ESP32-C6-LCD-0.85 的示例程序、出厂固件及硬件设计资料。

```text
.
├── Example/         # Arduino 和 ESP-IDF 示例程序
├── Firmware/        # 预编译的出厂及外设测试固件（.bin）
├── hardware/        # 硬件原理图（PDF）
└── assets/          # README 文档使用的图片
```

## 快速开始

[`Firmware/`](Firmware) 目录提供预编译固件，包括出厂测试、按键、WS2812B、SD 卡及 LVGL 示例；[`Example/`](Example) 目录提供对应的 Arduino 和 ESP-IDF 源码。

开发环境配置、固件烧录步骤、引脚定义及详细配置请参考[产品文档](https://docs.waveshare.net/ESP32-C6-LCD-0.85)。

## 参与贡献

欢迎参与项目贡献：

1. Fork 本仓库。
2. 为新功能或问题修复创建分支。
3. 提交修改并填写清晰的说明。
4. 提交 Pull Request 等待审核。

## 问题与技术支持

如遇问题，请提交包含详细信息的 [Issue](https://github.com/waveshareteam/ESP32-C6-LCD-0.85/issues)，或携带订单号联系微雪团队获取技术支持。

## 开源许可

本项目基于 Apache License 2.0 许可发布，详情请参阅 [LICENSE](LICENSE) 文件。

---

感谢您使用微雪电子产品！
