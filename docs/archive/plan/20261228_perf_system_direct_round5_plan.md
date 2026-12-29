# 系统直供路径的性能/空间复审计划（Round 5，2026-12-28）

状态：已完成（结果见 [Round 5 报告](../../reports/20261228_perf_system_direct_round5.md)）。
前置：T4 交接 `9794b1cf`（`docs/reports/20261228_system_direct_handoff.md` 自述默认路径无收益、略慢）。
用户要求：找最近提交里的性能/空间愚蠢实现，分析并优化；不改阈值/判定/truth/输出格式，输出尽量逐字节等价。

## 1. 范围与假设

- 只看 recent 的 system-direct/T4 路径及其直接调用：purify 系统条、skeleton 页级灰度重建、
  CLI 按需页投影（compose_pages）；顺带审到 T4 改过的 P 缩放邻接代码。
- 缓存/临时证据只写 `build/tmp/`，收尾删除并把关键数字写进报告（用户要求不保留 tmp 证据）。
- 基线：`9794b1cf` 构建的 `8C33470341F4…`；A/B 用同窗 ABBA（均衡模式、无游戏）。

## 2. 分析结论 → 实验

1. skeleton 页级灰度重建：每条 `to_gray` 临时 + 进页缓冲 + 再拷到 runtime 窗口。
   - 实验 A（保留）：直接写页缓冲 + runtime 窗口整块拷贝。
   - 实验 B（否）：`Gray` 非拥有 view 共享页灰度。等价但 kletka skeleton +11.3%（8 对）→ 回退。
2. P 缩放：`normalized` 104 MB 在 resize 后仍存活到函数返回（死缓冲）；缩放分支 `page_gray` 也晚释放。
   - 实验 C（保留）：resize 前释放 page_gray、resize 后立即释放 normalized。
3. 系统条裁切/measure 裁片：`crop_region` 先 `resize` 零填充再逐行覆盖。
   - 实验 D（保留）：全宽一次 `assign`；通用 `reserve`+`insert`。
4. `compose_pages`：metadata 整套复制（dump 时含 1 B/px mask 后清空）、mask 二次扫描。
   - 实验 E（保留）：按字段复制、跳过不需要的 mask 拷贝、已有整页 mask 时直接沿用、单遍收集 mask 条。

## 3. 验收

- out/review 树对 T4 与 T0 基线：除 `purify/report.json` duration_ms 外 0 diff（plan_b/kletka/hanabi）。
- 8 C++ 套件、pytest、health 7/7、`git diff --check`；无新阈值/API/config/env；生产净行数记录。
- 报告：`docs/reports/20261228_perf_system_direct_round5.md`；残余写入 `docs/plan/20261217_remaining_items.md`。

## 4. 结果摘要

- 保留 A/C/D/E：kletka 8 对 skeleton −2.1%、purify −2.7%、wall −2.1%；plan_b `--until skeleton` 3 对峰值
  −10.6%（380.5→340.3 MB）、wall −1.9%。
- 否 B：Gray view 使 kletka skeleton +11.3% → 回退。
- plan_b 完整 measure/write/full：壁钟/CPU 在噪声内（未观测到收益），峰值由 staff+预解码重叠主导。
- 等价性、测试与门禁全部通过；calibration registry 仅注释行号漂移重建（2 行）。
