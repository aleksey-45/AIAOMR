# 横梁模型重写（2026-12-21）

## 目标

横梁模块代码过长是先验：旧实现 5 个 `.cpp` 约 1,050 行（含头约 1,220），`Beams` 20 个参数、
15 个诊断计数，是“横梁核心几何只有几条”的反面教材。本轮**重写算法模型**，不是再次整理
旧结构；目标是短、能解释、可调、保留现有真实难例。

允许初期结果不理想并继续研究；**不因为第一次重写丢样本就回退旧 1,050 行实现**。
保留旧实现备份在 `build/tmp/beam_rewrite/old_beam/` 仅供对照，最终不留在源码。

## 基线（重写前，HEAD d7a865b）

- 5 个有 staff truth 的单元（kletka/night_dancer/old_man_and_sea/staff_gallery/hanabi）：stems / beams /
  flags / hooks 计数全过；
- 10 单元基线与计数：`build/tmp/beam_rewrite/base`（exe `093bf19a…`）。
- 旧代码：beam `.cpp` 约 1,050 行；自适应阈值、成对扫描、三入口 build/retry、合并、认领、
  双层计数、灰度补层、15 个计数。

## 新模型（第一版假设）

**把横梁看作“stem 自由端锚定的平行暗带族”，不再做逐对扫描 + 递归 merge 的补丁链。**

1. **分组**：按 x 排序 stem；只考虑同向上/向下、间距在合理范围的相邻 stem。把相邻同向
   stem 的 free-end 连成候选线段组（长梁一次识别，不靠事后 merge 多段）。
2. **测带**：在组内按 x 扫描 y 暗 run；对每个暗 run 记录 top/bottom；按自由端到 run 的
   距离/间隙分层（最多 3 层）；同一层的列用最小二乘拟合梁中心线，厚度/斜率/覆盖率由
   带内列直接量。
3. **认领**：band 通过 x 覆盖 + 自由端 y 距离认领 stem；单 stem 的 partial beam 也允许。
4. **层数**：按 stem 认领的 band 数量/厚度一致性得 `beam_layers`；仅在确有需要时用灰度
   剖面补粘连双梁。
5. **简化**：不保留 15 个诊断计数、不保留逐阶段 retry/merge 链；阈值尽量复用现有
   `Beams` 选项，新增只保留必要的最小集合；不再做页面自适应阈值（先验证固定 deg 阈值
   是否足够；不够再补一个最小的 per-cell 厚度测量）。

## 迭代验证

- `build/tmp/beam_rewrite/eval.py <root>`：打印 5 个 truth 单元的 stems/beams/flags/hooks
  truth 状态与失配 bar；并打印 10 单元相对基线的计数差。
- 主要看 truth 计数，而不是逐字节；逐步研究失配来源（漏梁/多梁/层数/flag 转移）。
- 这是一次算法重写，允许看基线输出（尤其 truth 计数和真实难例）；不再被“不能 A/B”限制。

## 验收

- 源码只剩一套简洁的 beam 实现，生产代码显著短于旧 1,050 行（目标 ≤600，最好 ~400–500）；
- 5 个 truth 单元 staff counts 全过，或差异逐条解释并有明确继续研究方向；
- 10 单元 beams/flags/hooks 与基线的差异可解释（不是静默大退化）；
- C++ 测试 / pytest / health 全过；无新增阈值未登记；验证结果写回本文件。

## 结果（2026-12-21）

**新模型一次实现即通过所有现有 beam 测试与 10 单元输出对照；没有回退旧实现。**

- 新实现分 4 个文件（`scan.cpp` 479 / `layers.cpp` 149 / `internal.hpp` 87 / `beam_scan.hpp` 28）：
  **743 行**（其中 `.cpp` 628）；旧 8 个文件 1,220 行（其中 `.cpp` 1,050）→ **总 −477（−39.1%），
  `.cpp` −422（−40.2%）**。`scan.cpp` 曾压到 676 行，但 health `MAX_LINES=500` 要求拆模块；
  拆成 scan（几何/合并/认领）与 layers（灰度补层/计数/BeamMark）两个职责清楚的 TU。
- 删除旧实现文件：`adaptive.cpp`、`band.cpp`、`beam_geometry.cpp/.hpp`、`pair.cpp`；旧
  `internal.hpp`/`scan.cpp` 重写后仅保留类型/层计数拆分。页面自适应阈值、
  `staffline_retry + EdgeTrim`、15 个诊断计数、9 处 debug `getenv`/日志全部删除；阈值均来自
  `StaffSymbolOptions::Beams`（deg 归一化），固定判定。保留并简化了成对扫描、补中点、梁带拟合、
  x/y 合并、stem 认领、按 stem 层计数、灰度剖面补粘连双梁。
- 关键迭代：
  1. **v1**：新模型放在 `scan.cpp`，旧文件暂留对比；`build/tmp/beam_rewrite/v1`。
  2. **v2**：删除 6 个旧源文件后只留新实现；`build/tmp/beam_rewrite/v2`。
  3. **split**：health `MAX_LINES=500` 要求按职责拆分 `scan.cpp`/`layers.cpp`/`internal.hpp`；
     最终仍是 stem 对锚定 + 简化合并（不是 Hough/形态学全新候选器）；与最初“完全去掉逐对扫描”
     的假设不同，保留 pair 是为了在真实数据上守住输出与厚度/partial beam 难例。
- 评估（真实命令/结果）：
  - `build_all.bat` 通过（GLOB 重配）；measure tests **223 cases / 13,947 assertions** 全过
    （含厚梁、单厚梁、灰度谷双梁、max_layers 4 个既有回归）；
  - `build/tmp/beam_rewrite/eval.py`：5 个 truth 单元 **stem/beam/flag/hook 计数全过，
    bars_mm=0**；10 个单元 beams/flags/hooks/beam_layers 与基线相同；
  - `ab.compare(base, v2)`：10/10 单元 **核心 JSON 5 个全部逐字节一致**（含 staff.json 的
    梁 quad/stems/layer 和 stem beam_layers）；最终拆分版 `build/tmp/beam_rewrite/split`
    同样 10/10 逐字节一致；
  - 旧自适应阈值没有在 10 单元上产生任何输出差异：dev 实测梁厚 0.43–0.70deg 落在默认
    `thickness_min/max_deg=0.25–0.80` 内，固定阈值足够。
- 未验证/风险：没有跑未见字体/更厚梁/更陡斜率/谱线粘连的额外压力集；删除自适应后这些场景可能
  不如旧实现。若出现，应补**最小**自适应（只针对厚度/斜率），不回退旧 1,050 行实现。
  `AIAOMR_DEBUG_BEAM` 的逐阶段日志不再存在。
- C4 清理：删除 `kStaffLineEdgeTolPx`（旧 beam band retry 的唯一 px 豁免）；示例引用 116 行
  （原 138）；constexpr 289 occurrences/280 names（原 290/281），registered 185/exempt 104；
  `calibration_evidence --freeze` 下调基线，`check_px_thresholds` legacy 59→58；
  AGENTS/assessment 同步。435 条规则总数不变（exemption 不计规则）。
