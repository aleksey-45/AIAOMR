# audit v3：归一化解释覆盖与反过拟合规格（Phase 0 盘点）

> 任务：task-39（盘点 + 规格，不改代码）。写作用域：`docs/plan/**`；源码只读扫描。
> 关联：task-37（audit_truth / holdout harness）、task-38（skeleton/measure 统一几何）、
> contact：`src/measure/audit/audit.cpp`（当前约 1100 行，task-34→36 演进）。

## 1. 背景与问题

audit 从 task-27 的“原始残差墨迹”演进到 task-34/35/36 的“四通道 mask + site 聚合 +
归一化指标”。演进过程中，为了满足“P/hanabi 候选=0、da_shi 保留 tie/slur 与 cell84 TAB”
这一验收，**大量规则是按具体单元/cell 反推出来的**：先看到某个单元出现候选，再补一条
位置/形状/灰度过滤规则。结果是：

- 规则可解释性差：同一类印刷残差（如 TAB tie 括号、beam 尾部欠覆盖）在不同单元走不同分支；
- 阈值有两种口径混用：一部分按 `deg`（谱线间距）归一化，一部分是绝对 px/灰度/计数；
- 没有“页面级正常模型”可回归：每换一首 V 就出现新误报/新漏报，靠逐曲补丁；
- 指标仍以 raw candidates/sites 为主，P/V 分辨率、页内符号密度不同，无法跨单元比较。

audit v3 的目标：**用统一页面分层模型 + 归一化解释覆盖率定义候选**，指标只用归一化量，
评审只看 holdout，不再允许 unit/cell 特判。P/V 只允许成像域参数差异（UI 色、线厚、
分辨率/压缩、页边）。

## 2. Phase 0 盘点

### 2.1 为把 P/hanabi 压到 0 而加的规则（最高过拟合嫌疑）

| # | 规则 | 位置（`src/measure/audit/audit.cpp`） | 来源/驱动单元 | 作用 | 风险 | 统一替代 |
|---|---|---|---|---|---|---|
| A1 | `structural_left`：`center_x < content_start-0.5deg && (h≥1.2deg 或 w≤2.0deg)` | L926-928 | cell180 TAB clef “B”（da_shi） | 剔除左缘 clef/TAB 字样 | **H**：content_start 依赖检测结果，检测失败时失效；会把真实左缘音符当结构 | 用页面级 signature/clef 模板/行首栏位模型（L0 结构层），不依赖检测内容起点 |
| A2 | `kLeftEdgeStructuralRatio=0.10` 左缘 tall 字形 | L931-934 | oldman 首格 clef | 剔除首格 clef | **H**：10% 是经验比例；宽 cell / 缩放不同即失效 | 由 L0 结构层：clef 检测/签名区（skeleton 已有 signature 信息）统一 mask |
| A3 | `content_end + 1.8deg` 之外剔除 | L936-938 | oldman 页号/页边文字 | 剔除内容右界外结构文字 | **H**：1.8deg 经验值；宽行 cell（cell84）依赖该余量 | L0 页面边界/页号行模型（页级布局），不依赖已检内容 x 范围 |
| A4 | `structural_text`：`h≥1.7deg && ink≤0.45 && w≤2.0deg` | L940-944 | oldman clef/大号文字 | 剔除 clef/文字块 | **H**：把“字高/填充率”当结构判据，真实高音符（加线区）可命中 | L0 结构层：clef/号/标题用模板与行位分类；L1 符号层不再用绝对字号 |
| A5 | `kEdgeBandDeg=0.5` 左右边界带剔除 | L75、L943-946（`edge_band_px` L863） | night_dancer 右缘跨裁片 tie/slur 弧 | 剔除贴边弧 | **H**：边界弧是真实内容（本期不输出），规则把“已知限制”伪装成“结构”；不同裁剪余量下行为不同 | 归入“跨裁片上下文”模型：site 标记 `edge_clipped`，指标单列，不算 unexplained；不删除像素/不按边带一刀切 |
| A6 | `attachment` ≤6px 归 explained（`kAttachmentGapPx=6`） | L76、L946-953 | hanabi TAB evidence 边缘、da_shi 76 个碎片 | 贴已检符号残片不进候选 | **M**：6px 是绝对像素；V/P 分辨率不同（deg 相同但 px 缩放不同）→ 实际几何距离不一致 | 以 `deg` 归一化：`attachment_gap_deg=0.3`（≈6px@deg20），并用“重叠率”代替纯距离 |
| A7 | beam quad pad=8 + 尾部 x 扩 1.5deg + y ±0.3deg | L419、L421-435 | hanabi cell4 beam 残段 | 覆盖 beam 检测欠覆盖 | **M**：1.5deg 尾巴是给“beam 检测短”打补丁；会顺带 mask 掉真实漏检 beam/音符 | 符号 mask 用“检测几何 ∪ 同方向 ink 膨胀”：按 beam 主轴做结构元素膨胀（几何归一化），并对 mask 欠覆盖发 `symbol_mask_undercover` 指标，不靠固定尾巴 |
| A8 | evidence mask pad=6/8/12（tab_digit 6、tab_tie/mute/slide 8→12） | L493、L719-731 | hanabi 数字边缘、cell23 `(1)` 括号、cell56 残段 | 扩大 TAB evidence 覆盖 | **H**：三档 pad 是按单元/字形试出来的；TAB 字号变化/缩放即失效 | 用 evidence 框 + 同列 ink 轮廓（连通域与 evidence 相交即并入）替代固定 pad；TAB tie 括号归 TAB 记号模型 |
| A9 | TAB tie 括号 site 剔除：`w≥1.2deg && h≥1.2deg && ink≤0.5` | L1115-1120 | cell23/56（da_shi） | 剔除印刷 `( )` 括号 | **H**：括号与真实数字/休止形状重叠，靠尺寸三条件硬分；V/P 字号差异大 | TAB 记号层：括号/连音/TAB clef 属于 L0/L1 的“已知 TAB 记号”，由 TAB 结构模型解释（列/括号配对） |
| A10 | `known_limitation`：谱表内 arc_like 剔除、稀疏小 rest 剔除 | L963-966、L979-988 | night/oldman 真实 tie 弧 | 把“真实但本期不输出”的弧从候选列表移除 | **H**：这是纯验收导向的抑制；对真实漏检不报告，违背 audit 目的 | site 保留 + `edge_clipped/known_unsupported` 标签，指标单列；不再从 candidates 删除真实目标 |
| A11 | `known_abstain`：贴 detection `glyph_unreadable/abstain/failure` 区域剔除 | L954-962（mask 构建 L735-748） | oldman cell32 TAB 未读 | 不把检测已弃权区域当漏检 | **M**：口径合理（检测已报告），但依赖 evidence kind 字符串 | 保留思路，改为通用“检测已报告缺陷”通道，进 `explained_confidence` 低分而非删除 |
| A12 | “整格无 staff 符号检出且行外残留”→结构块 | L968-971 | oldman cell20 clef/TAB 字样 | 吞掉整格结构 | **H**：检测失败格会被当结构，掩盖真实漏检 | 由 L0 结构层判定；无符号检出时 site 保留但 `explained_confidence` 低、进指标 |
| A13 | `other` 只在 reason∈{head_like,rest_like,arc_like,ambiguous_structural} 保留 | L1090-1095 | 全部单元降噪 | 纯结构/文字/线残段不输出 | **M**：方向正确（分类），但 reason 阈值同样是手调 | v3 保留“site 必须有符号语义置信度”的原则，但置信度改为连续值 + holdout 校准 |

### 2.2 绝对 px / 灰度 / 计数阈值（未归一化）

| # | 项 | 位置 | 当前值 | 风险 | 统一替代 |
|---|---|---|---|---|---|
| B1 | `kBorderMarginPx` | L36 | 2px | 低（边界硬 mask） | 保留，但换成 `max(2, ceil(0.1*deg))` |
| B2 | `kSoftLineBandPx` | L37 | 2.0 | 中（线厚随分辨率/压缩变化） | 由实测线厚 `measured_line_thickness` 推导（已部分实现），软带=1.5×实测线厚 |
| B3 | `kMinCandidatePx` | L39 | 16px | 高（P/V 分辨率差 1.5–2×） | 只保留 `min_candidate_area_deg2`（0.06–0.1deg²），px 下限改为 `0.4*deg²` 换算 |
| B4 | `kHeadNearExplainedPx` | L44 | 2px | 中 | 换 `adjacent_gap_deg=0.1` |
| B5 | `kUiMeanGrayMax` | L68 | 118（固定灰度） | **高**：扫描/视频/压缩不同灰度分布完全不同 | 用局部对比度/饱和度/连通性模型；或按页面白场 Otsu 归一化灰度比值（`gray/white_level`） |
| B6 | `kMaskSuspicious*Ratio` | L81-82 | 0.60/0.90 | 低（比例量） | 保留 |
| B7 | `AuditOptions.max_candidates` | `include/aiaomr/measure/api.hpp` L337 | 32（绝对计数） | 中（宽行 cell 83 个符号 vs 普通 5 个） | 改为 `site_rate_per_100_symbols` 上限或按符号数分档 |
| B8 | `AuditOptions.min_candidate_area_deg2` / `min_uncovered_ratio` | api.hpp L335-336 | 0.45deg² / 0.06 | 中（0.45 比内部 0.08 大 5×，两套口径） | 统一为 0.06–0.1deg²；warning 阈值改为归一化指标分位数 |

### 2.3 归一口径不一致/经验常数（deg 已归一但值按案例试出）

| # | 项 | 位置 | 值 | 风险 | 统一替代 |
|---|---|---|---|---|---|
| C1 | `kContentZoneStaffDeg=1.6` | L42 | 谱表上下分区 | 中：从 3.2 收到 1.6 是为压 oldman 候选 | 分区由 L0 行模型决定（staff 线组±扩展音区），不用固定 1.6 |
| C2 | `kTextMaxHeightDeg=1.0 / kTextDigitMaxWidthDeg=1.9 / kTextMaxInkRatio=0.56` | L64-66 | 印刷号小字 | **高**：旧 0.82/1.45 → 1.9 是为灭 oldman；纯数字/文字识别 | L0 文本行模型（号行/标题/页号定位），非字形阈值 |
| C3 | `kLineFragmentMaxHeightDeg=0.18 / MinWidthDeg=1.2` | L70-71 | 线残段 | 中 | 用“与已知结构方向的连通性/长宽比”而非固定高宽 |
| C4 | shape reason 阈值（head/rest/arc/wide-rest 共 ~10 个 deg 值） | L46-62 | 手调 | **高**：形状分类是当前候选语义的基础，但没跑 holdout 校准 | v3 用带置信度的形状模型（椭圆拟合/骨架分析/局部模板），阈值在 train 集上按分位数取，da_shi 仅 test |
| C5 | site merge 1.5deg | L1041-1062 | 聚合距离 | 中 | 用“符号间距归一化”距离（如 0.6×弦距/线距），并在指标里报告 `site_component_count` |
| C6 | `kMinCandidateAreaDeg2=0.08` | L38 | 面积门 | 中 | 保留 deg² 口径，值需 holdout 校准 |
| C7 | `min_uncovered_ratio=0.06`（warning 门） | api.hpp L336 | 比例 | 低 | 改为 per-page 分位数 + holdout 校准（如 p95→p99） |

### 2.4 针对具体 unit/cell 的证据（时间线）

- task-32：cell180 TAB clef FP、cell69 印刷号、cell14 口径 → 引入 `content_start` 强化与 text_like；
- task-34：cell96/cell27/cell84 召回 → 四通道 mask、取消长线删除；
- task-35：hanabi 5（beam 尾部/TAB 边缘）→ A7/A8；night 5（右缘弧）→ A5；oldman 11（clef/tie/slide/TAB 边缘）→ A1–A4、A8、A10–A12；
- task-36：116→42 sites → 6px attachment（A6）+ TAB 括号（A9）+ other 过滤（A13）+ 薄横条剔除；
- 当前（task-36 工作树）：da_shi sites≈42，P/hanabi=0；这些数字**同时是过拟合的证据**。

### 2.5 可保留的通用逻辑（v3 沿用）

- 二值墨迹（Otsu + hysteresis）与四通道 mask 概念（hard/soft/symbol/ui-header）；
- 符号精确形状 mask（椭圆/线段/quad/中心线/轮廓），而非 bbox 整块；
- residual = ink − (hard∪symbol∪ui∪header)，不做长横/长竖形态学删除；
- site 聚合（union bbox + component_count）与 attachment/explained 概念；
- 归一化指标方向：unexplained_ink_rate、site_rate_per_100_symbols、explained_coverage、
  attachment_ratio、mask_coverage_*、site_area_deg2_median/p90；
- mask 覆盖率异常告警（mask_blindspot）、warning/候选口径一致（有候选才 uncovered_ink）。

## 3. 过拟合风险 Top10（建议优先删除/重写）

1. **A10 known_limitation**：为把 night/oldman 真实 tie 弧压成 0 而删除真实漏检——直接违背 audit 目的，最该删。
2. **A5 边界带剔除**：把“跨裁片弧本期不输出”伪装成结构；应改为 site 标签 + 指标单列。
3. **A4/A12 结构文字/无符号格规则**：检测失败格会被吞掉，掩盖漏检；应由页面结构层处理。
4. **A8 evidence pad 三档特判**：按单元试出，TAB 字号变化即失效；改形状∪ink 轮廓。
5. **A9 TAB 括号三条件剔除**：与真实 TAB 记号形状冲突；应由 TAB 记号模型解释。
6. **B5 `kUiMeanGrayMax=118` 绝对灰度**：不同渲染域完全不可移植；改白场归一化/局部对比度。
7. **A6 6px attachment**：绝对 px，分辨率一变就错；改 deg 归一化 + 重叠率。
8. **C2 印刷号小字宽度 1.9deg**：为 oldman 从 1.45 加大，纯经验；号行应由页面结构层定位。
9. **A1/A2 左缘/内容起点规则**：依赖检测结果，检测一挂就误吞真实内容。
10. **A7 beam 尾部 1.5deg 补丁**：掩盖 beam 检测几何缺陷；应报告 `symbol_mask_undercover` 指标而非 mask 掉。

## 4. audit v3 规格

### 4.1 页面分层模型（L0–L4，只依赖页面/行/符号几何，不依赖 unit）

- **L0 结构层（hard）**：页面边界、页号/标题行、谱表线组（staff/TAB 线中心与宽度）、
  小节线、clef/调号/拍号/TAB clef 的**已定位 signature 区**。来源：skeleton `rows`/signature
  信息 + 局部模板（clef/TAB clef/号行），不再用“左缘 10%/内容起点”这类检测依赖规则。
- **L1 符号层（explained）**：已检符号精确形状（椭圆/线段/quad/中心线/轮廓）+ evidence 形状
  （TAB digit/tie/mute/slide）扩展为“evidence ∪ 同列 ink 连通域”。
- **L2 UI/干扰层**：饱和色 UI、弹幕/字幕、压缩块、灰底面板；按页面统计（颜色/亮度/纹理）
  归一化建模，不用固定灰度阈值。
- **L3 残差候选层**：`residual = ink − (L0∪L1∪L2)`；**不删除像素**，连通域 → fragment →
  **site 聚合**（归一化间距）；site 带 `explained_confidence` 与 `attachment_confidence`。
- **L4 指标层**：只用归一化指标（见 4.3），raw 计数仅作分母/诊断。

### 4.2 site / attachment / explained 置信度

```
fragment.confidence = w1*shape_conf + w2*ink_ratio + w3*(1-ui_overlap) + w4*line_adjacency
site = merge(fragments, gap <= 0.6*line_space or overlap)   // line_space = deg
site.component_count, site.bbox_union, site.area_deg2
site.attachment_confidence = overlap_ratio(site, L1 expanded by 0.1deg) ∪ evidence_ink
site.explained_confidence  = 1 - site.attachment_confidence（高=更可能是未解释目标）
candidate 判定：site.explained_confidence >= tau_explained 且 shape_conf >= tau_shape
（tau 在训练集按分位数取，da_shi 只用于 test）
```
- 与“已检符号贴边”的真实漏检：不再删除，而是 `attachment_confidence` 中间值（0.3–0.7），
  site 保留在候选/指标里，由 holdout 的 `audit_truth` 决定是否真漏；
- `edge_clipped`、`known_unsupported`（如跨裁片弧）作为 **site 标签**，不计入
  `site_rate_per_100_symbols` 的“可判定漏检”分子，但单独输出 `clipped_rate`。

### 4.3 归一化指标（audit.json `metrics`；禁止 raw 数作判定）

| 指标 | 公式 | 分母/口径 |
|---|---|---|
| `unexplained_ink_rate` | residual_ink / (residual_ink + symbol_ink) | 只算内容墨迹（排除 L0 结构/L2 UI），不用整页像素 |
| `explained_coverage` | symbol_ink / (residual_ink + symbol_ink) | 同上；与上面互补 |
| `site_rate_per_100_symbols` | 100 * site_count / max(1, detected_symbol_count) | 符号数=heads+stems+beams+flags+rests+connectors+TAB evidence |
| `attachment_ratio` | attachment_components / (attachment_components + residual_components) | component 级 |
| `mask_coverage.hard/soft/symbol/ui/header` | 各通道 mask ∩ ink / content_ink | 比例；报告异常（mask_blindspot） |
| `site_area_deg2_median/p90` | site bbox 面积按 deg² | 分辨率无关 |
| `clipped_rate`（新增） | edge_clipped site / site_count | 单列已知限制，不进漏检率 |
| `mask_undercover_rate`（新增） | symbol_mask 未覆盖 ink / symbol_ink | 报告检测几何欠覆盖，不再靠 pad 补丁 |

- 判定/门限只用上表归一化量 + 训练集分位数；`audit.json` 保留 raw 计数（sites/components/
  residual_ink_pixels 等）供诊断与 summary 聚合；
- 防除零：所有分母 `max(1, ...)`/`denominator>0`，空格指标为 0；审计测试覆盖。

### 4.4 禁止项（v3 硬约束）

- 不允许任何 unit/song/page/cell 编号、文件名、类名（P/V 字符串）出现在 audit 规则里；
- 不允许“为让某单元 0 候选”加抑制规则；`known_limitation` 这类按验收目标删真实目标的逻辑全部移除；
- 不允许固定 px 距离/固定灰度/固定计数上限作为候选判定（诊断可用，判定必须 deg/比例/分位）；
- P/V 差异只允许成像域参数：UI 颜色模型参数、线厚先验、分辨率缩放、压缩噪声模型；
  这些参数也必须在 `audit_truth` 上验证，不允许按 unit 切换阈值。

### 4.5 数据结构（内部，additive）

```cpp
struct AuditMasksV3 { cv::Mat hard, soft, symbol, ui, header; };
struct SiteV3 {
    Rect bbox; int component_count; double area_deg2;
    double shape_conf, attachment_conf, explained_conf;
    std::string shape_reason;      // head_like/rest_like/arc_like/tab_digit_like/unknown
    bool edge_clipped, known_unsupported, mask_undercover;
};
struct AuditMetricsV3 { /* 4.3 指标 + raw 计数 */ };
```
`audit.json`: schema_version 保持 1，新增 `metrics`/`sites[].component_count`/`sites[].reason`/
`site_flags` 等 additive 字段；旧读取方按旧字段可工作。

## 5. 与 task-37（audit_truth / holdout harness）接口

### 5.1 audit_truth（建议 JSON，`assessment/<class>/<instrument>/<unit>/truth/audit_truth.json` 或 build/tmp 明确位置）

```json
{
  "schema_version": 1,
  "unit": "da_shi_sui_xiong_kou", "class": "V", "domain": "video_row_mode",
  "cells": [
    {"cell": 106, "crop": "build/tmp/.../measure_106.crop.png",
     "sites": [
       {"bbox": [107,43,121,47], "category": "arc", "verdict": "true_miss",
        "source": "manual"},
       {"bbox": [239,292,260,307], "category": "tab_digit", "verdict": "true_miss"}
     ]}
  ],
  "ignored_regions": [[x0,y0,x1,y1, "ui"]]   // 可选
}
```
`category ∈ {head, rest, tab_digit, arc, other}`；`verdict ∈ {true_miss, ui, structure,
compression_noise, clipped_edge, detection_false_positive}`；带 `bbox`（裁片像素）与 crop 路径，
可逐步从“逐 cell 人工标注”扩到页面抽样。

### 5.2 指标（task-37 harness 从 audit.json + truth 计算）

- 站点级：`site_precision/recall/F1`（bbox 与 truth site IoU≥0.3 匹配），按 `category`、
  `domain ∈ {P_scan, V_video, V_row_mode}` 分组；
- 归一化诊断：`unexplained_ink_rate`、`site_rate_per_100_symbols`、`explained_coverage`、
  `attachment_ratio`、`clipped_rate`、`mask_undercover_rate`（上表；全部由 audit.json
  `metrics` 直接读取，不重算像素）；
- **调参只看 train/validation**：da_shi 17 图作为 **test/holdout**，不参与阈值分位数与规则选择；
  P+gallery、hanabi、night、oldman 中按 unit 分层取 train/validation；
- 基线（当前实现，task-36 工作树，供对比）：P/kletka 0、P/night_dancer 0、P/old_man 0、
  V/hanabi 0 candidates；da_shi 17 图 42 sites（tab_digit 31 / other 10 / rest 1；
  8 个 arc 形状 + cell84 TAB 行 + cell23/56 括号残段仍存）。audit_truth 建好后这些数字
  应替换为 precision/recall/F1。

### 5.3 holdout 流程

1. `audit_truth` 先覆盖 6–10 个单元 × 每页若干抽样 cell（含 UI/结构/压缩噪声/真实漏检）；
2. 在 train（P+gallery+hanabi+night+oldman 的抽样）上标定 v3 阈值（shape/attachment/explained）；
3. 在 **da_shi（test）** 上只跑一次，记录指标；若 test 明显差于 validation → 判过拟合，回退；
4. 新增 V 语料一律作为 holdout，禁止参与调参；audit v3 参数进 config（按“成像域”分组，
   不按 unit 命名）。

## 6. 迁移步骤（代码改动需 Lead 确认）

- **M0（本任务）**：盘点 + v3 规格（本文档）；不改代码。
- **M1**：只加指标、不改判定：输出 4.3 全部归一化指标（task-36 已有大部分）；把
  `known_limitation/structural_edge/structural_text` 等抑制规则改为 **site 标签**，
  候选不再删除（先只记录，review 可暂不画）。
- **M2**：L0 结构层落地（页面/行/号行/signature 局部 mask），删除 A1–A4、A12、C2 依赖；
  L1 evidence 形状 ∪ ink 轮廓，删除 A8 三档 pad、A9 括号特判。
- **M3**：site/attachment/explained 置信度替换 A6/A7/A13 的手调阈值；阈值在 train 分位标定。
- **M4**：删除 A5/A10（边界裁剪与 known_limitation 删除真实目标的行为），改为 site 标签 +
  `clipped_rate`；audit 判定只看归一化指标 + 置信度。
- **M5**：在 da_shi holdout 上验收（见 §7），P/hanabi 的 0 候选由 v3 规则自然满足，
  **不允许**再以“压 0”为目标加规则。

## 7. 验收

- 代码中 `grep` 不到：unit/song/cell 编号、`night_dancer|oldman|hanabi|da_shi|kletka`
  字符串、`known_limitation` 式“为验收删真实目标”的分支、固定 px/灰度候选判定；
- `audit.json` 指标完整（4.3 全部字段）+ 两跑一致；旧字段兼容；
- audit_truth 上：site precision/recall/F1 按 category/domain 报告；da_shi（test）不参与调参，
  test 指标与 validation 无显著差距（具体阈值在 task-37 harness 确定）；
- P/hanabi：归一化指标接近 0 或每个 site 在 audit_truth 中标注为真实理由
  （`clipped_edge`/`detection_false_positive` 单列，不计漏检）；
- review 0 候选页 PNG 不变；ctest/audit tests、pytest、全量 assessment 由 Lead 统一跑。

## 8. 风险与回滚

- 删除抑制规则会短期升高候选数（尤其 P/hanabi），这是“把隐藏的过拟合暴露出来”的过程；
  先 M1 只记录不判定，避免 review/assessment 指标波动；必要时回滚到“标签化记录”版本。
- L0 结构层依赖 skeleton signature 信息是否完整（尤其 V row-mode）；缺失时回退到
  “局部模板 + 行位先验”，不回到 unit 特判。
- audit_truth 成本高：先用小样本（每单元 3–5 页 × 抽样 cell）建立 harness，再迭代扩标。
