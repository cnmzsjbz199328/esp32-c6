# 双星接力 · S3 交接入口

先读 [PLAN](PLAN.md) 与 [S3_GUIDE](S3_GUIDE.md)。C6 侧已实现并在 C6 单机验证（P0–P5），协议见 `C6_DOCS/42_COOP_PROTOCOL.md`，证据与未验矩阵见 `C6_DOCS/43_COOP_EVIDENCE.md`。**S3 未到位，真实无线双机（P6）全部待验。**

- `C6_FIRMWARE/` → 当前 C6 DeskOS 完整源码，仅供参考；不能整体当 S3 固件编译。
- `C6_APPS/` → 当前飞机、恐龙 Lua 小程序参考。
- `C6_DOCS/` → 规范与验收记录；42 为协议，43 为实际证据。
- 共享核心：`C6_FIRMWARE/src/core/coop/`（标准 C++，S3 显式编译这几份源，不要递归编译整个 `src/`）；黄金样例在 C6 仓库 `Desk/test/fixtures/coop/golden_v1.txt`（不在本交接包的链接范围内，需从 C6 仓库取同一 commit）。
- `PLAN.md`、`S3_GUIDE.md` → 当前执行计划与未来 S3 适配指南。

这些是相对软链接，编辑其内容会改动 C6 原文件。S3 项目（2026-12-12 建立）：`../esp32-s3-085`（相对本仓库根目录），入口 `esp32-s3-085/c6-coop-reference` 已安装；它原样复用 C6 的 26 个源文件（清单与哈希见该项目 `firmware/StarRelayS3/src/C6_SNAPSHOT.txt`），S3 侧只写板级层与胶水代码。

安装入口（指定已存在的 S3 项目根目录）：

```sh
python3 Desk/tools/link_coop_s3.py /实际/S3固件项目 --dry-run
python3 Desk/tools/link_coop_s3.py /实际/S3固件项目
```

S3 项目会新增 `c6-coop-reference` 相对软链接，重复运行时验证同目标，遇到其他文件/链接则拒绝覆盖。入口不会自动修改 S3 构建配置。跨仓库 Git 不能携带链接目标内容，迁移电脑时须同时取得 C6 源码并重建链接。
