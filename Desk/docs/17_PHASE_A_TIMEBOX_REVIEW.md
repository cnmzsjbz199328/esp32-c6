# Phase A timebox delivery review

日期：2026-12-06。独立审查快照：`/tmp/c6desk-review-timebox`。范围：用户 v1.3 时间盒规则下的交付真实性核对及现有主机测试；没有设备请求、串口、烧录或新攻击样本。

**结论：可以按用户明确授权的“时间盒带遗留交付”提交并推进 B。此结论不是原 A-GATE 通过；A6 未通过，API v1 未冻结，最新候选没有完成 E2 全量回归。** 本轮没有发现必须删除后才能保存这份功能分支交付的新增严重缺陷。不得用本报告将遗留改记为 PASS，或据此发布/部署。

独立重跑 `OUT=/tmp/c6desk-review-timebox/host-build bash Desk/test/run_host_tests.sh`：runtime 157、budget_tick 12002、float_math 2471236、gesture 19、pair_window 29、repo 191，全部零失败（本快照 `host-tests.log`）。三角函数主机最坏 1 ULP。另 `test/measurement_test.py` 七项全通过。没有把主机结果写成真机结果。

核对 `00_PLAN.md` v1.3、`16_TIMEBOX_AND_RISKS.md` 和 `06_EVIDENCE.md` 最后收口节：推进规则明确由用户改为每阶段最多一小时，超时保留问题并继续；指标没有下降。A7 为 DEFERRED、未冻结；保留的旧“完成/冻结/不提交”语句已由后续记录明确覆盖。最新候选编译记录为 C6 Chip ID 13，应用 1,647,056 B，小于 2.5 MB 槽；这只构成 E1。此前 66/66 对应较早候选，不得迁移到最新代码。

最新廉价预算检查读取 1-kHz tick 后读取精确时钟，向前投影并留一 tick；有编译时 tick 频率检查。VM hook、IO 分块和 callback 完成检查保留精确单调时间。现有 tick 回绕/相位/抢占以及廉价时钟失效后精确完成检查的主机覆盖通过。此结果不验证目标中断/调度行为，也不使单次阻塞驱动可被抢占。

移交 B/H 的风险保持有效：最新 wrapper/预算栈布局的真机 stack_probe、最新 API/负面回归、定制 SDK 连续可靠性、A6 并发响应、真实手机与实体手感、完全断电、未解释 USB reset。A6 原始失败不能抵销：保留日志里不仅有 104–116 ms，`a6_budget_fast_bench_result_20261206.txt` 还报告多轮 117–136 ms，及一轮 245 ms/覆盖不足；工具正确给出 ok=false。该细节应在后续汇总时一并保留，不将104–116描述成所有试验的上限。

如后续时间盒仍无法控制并发写 Flash 的响应，已记录的降风险方案是前台应用运行期间拒绝安装、退出后再安装，并明确产品能力变化。该方案本轮未实施，不能声称风险已经消除。

建议提交说明明确标注 “phase A timeboxed delivery, E1 + historical E2, A6/stack regression deferred”，避免使用 “accepted A-GATE” 或 API freeze。AGENTS.md 不属于本交付，不修改、不提交。后续按用户规则开始 B 的独立一小时时间盒。
