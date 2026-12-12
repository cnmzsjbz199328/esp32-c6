# 双星接力 · S3 交接入口

先读 [PLAN](PLAN.md) 与 [S3_GUIDE](S3_GUIDE.md)。当前是计划交接包，游戏尚未实现。

- `C6_FIRMWARE/` → 当前 C6 DeskOS 完整源码，仅供参考；不能整体当 S3 固件编译。
- `C6_APPS/` → 当前飞机、恐龙 Lua 小程序参考。
- `C6_DOCS/` → 规范与验收记录；实施后 42 为协议，43 为实际证据。
- `PLAN.md`、`S3_GUIDE.md` → 当前执行计划与未来 S3 适配指南。

这些是相对软链接，编辑其内容会改动 C6 原文件。当前尚未获知 S3 固件项目路径，S3 项目内的入口尚未安装。

安装入口（指定已存在的 S3 项目根目录）：

```sh
python3 Desk/tools/link_coop_s3.py /实际/S3固件项目 --dry-run
python3 Desk/tools/link_coop_s3.py /实际/S3固件项目
```

S3 项目会新增 `c6-coop-reference` 相对软链接，重复运行时验证同目标，遇到其他文件/链接则拒绝覆盖。入口不会自动修改 S3 构建配置。跨仓库 Git 不能携带链接目标内容，迁移电脑时须同时取得 C6 源码并重建链接。
