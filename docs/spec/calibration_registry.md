# 阈值校准 registry（C4 第一阶段 + measure 系第二阶段）

> 机器可读：`tools/calibration_registry.json`；本文件由 `python tools/calibration_registry.py --render` 生成，请勿手改。
> 口径版本 `c4.4-2026-12-23`，快照 `2026-12-23`。registry 是数据/文档，不参与判定；本轮新增 T14/T20/T21/T22/T02/T23 规则以 derivation 记录（非 measured），存量阈值数值与算法未因 T24 改动。

## 1. 当前覆盖（真实计数）

- thresholds（skeleton）：8/8 组、136/136 键已登记（与 `tools/check_spec_counts.py` 同口径；22 键在 `configs/skeleton.toml` 可配，114 键为层内常量）。
- measure 阈值结构（第二阶段）：4/4 结构、14/14 组、138/138 字段已登记（可解析标量默认值；9 键经 `configs/measure.toml` `[measure.rests]` 可配，129 键为结构默认值）；unit=`unrecorded` 0 键（不编造单位，§2.2）。
- constexpr：扫描 335 条声明 / 328 个唯一名；登记阈值候选 225 条（223 名），豁免 110 条（格式不变量 43、运行限制 55、机械像素 7、哨兵/保护 5），未分类 0。
- 样本引用：188 行（src 161 + include api 27；含样本名 61 行 = src 51 + api 10）；映射 51 行 → 41 条规则（constexpr + measure 阈值字段/组）；未映射 137 行（原因见 §7）。
- 证据：measured 2 / comment_only 39 / none 458（skeleton 136 + measure 138 + constexpr 225 = 499 条规则；组级记录不计入）；结构化分布（p25/median 等）未填——源码注释只有零散实测数字（样本集/正负定义/计算脚本未固定），未整理成可复核分布，不编造。
- 规则分类（499 条：**decision 436** / pipeline_support 63）：pipeline_support 覆盖 UI mask、跨帧 stitch、skeleton UI 竖线，以及机械/运营 px（审计软带、ROI/边界容差、输入预算、告警 guard 等）；它们仍登记并计入证据预算以便追踪，但不直接判定音符/休止/时值/弦品，不冒充决策阈值。review 画布 `kAabbPad` 等纯布局量已移入 constexpr 豁免，不在规则计数内。
- status：calibrated 2 / comment_evidence 39 / uncalibrated 458；owner 已认领 123 / unassigned 376；`effective_date` 为登记生效日，阈值最初引入日期未考据（`code_introduced_date=unrecorded`）。
- 证据准入（CAL-1，C4 证据门槛，不依赖 C1；`tools/calibration_evidence_manifest.json`）：当前 499 条中 calibrated 2 / comment_only 39 / uncalibrated 458；legacy 预算只减不增。新/改默认门必须 `measured` 分布（改值须 `evidence.applies_to_default`）或显式 `derivation`（unit ∈ deg/deg^2/ratio/score/count）+ owner + selection_method；`comment_only`/`uncalibrated` 不得作为新默认门。unit=px 规则 0 条（其中 decision px 0 条）+ px 豁免 14 条、`px_threshold_manifest.json` legacy 55 条均只减不增。checker 由 `health_calibration_registry --strict-evidence` 执行准入；迁移后用 `python tools/calibration_evidence.py --freeze` 下调基线（拒绝上调）。
- 未覆盖 / 下一阶段：B6 rescue budget/trace、legacy 证据补齐（见 `docs/archive/review/20261214_audit_evidence/calibration/admission_baseline.md` 迁移清单）；C1 测试集扩充进行中（现有真谱面单元 P4/V1，S 暂缺；遗留 split 覆盖观察已作历史记录，不是准入门/前置，不阻塞任何事项；旧 holdout 计划已归档 `docs/archive/review/holdout_plan.md`，不再生效）。

## 2. 冻结口径

### 2.1 thresholds（SkeletonThresholds）

`include/aiaomr/skeleton/api.hpp::SkeletonThresholds` 内 4 空格缩进 `struct Group {` 与 8 空格缩进 `type key{value};` 字段；与 `tools/check_spec_counts.py::count_threshold_fields` 同正则/同缩进/同行序（8 组 / 136 键）。单位由键名后缀推断：`_deg`→deg、`_deg2`→deg^2、`_px`→px、`_ratio/_coverage/_aspect/_tol`→ratio、`_accept/_margin`→score、`_glyphs/_accidentals`→count；当前 136 键全部可推断。

阈值归属按计划 §8 D6：算法阈值保留 `api.hpp` 默认值（仅 22 键经 `configs/skeleton.toml` 暴露），registry 只登记/校验 provenance，不承载运行值、不改配置面。`check_spec_counts.py` 仍只统计 SkeletonThresholds 的 136/8，不混入 measure 结构。

### 2.2 measure 阈值结构（C4 第二阶段）

源码：`include/aiaomr/measure/api.hpp` 的 4 个阈值型结构——`AuditOptions`（根级 1 标量，单键成组）、`StaffSymbolOptions`（8 嵌套组 / 106 字段）、`RestThresholds`（global 1 组 / 9 字段）、`MeasureThresholds`（4 组 / 20 字段）。解析规则：4 空格嵌套 `struct Group {` 内 8 空格 `type key{value};` 标量字段；根级 4 空格标量单键成组；只解析 `double/int/bool` 默认值（`{...}` 内字面量），不执行 C++ 表达式。

单位推断（不编造）：先按后缀 `_deg2`→deg^2、`_deg`→deg、`_px`→px、`_ratio/_tol`→ratio；无后缀时按字段名明确语义或源码注释已写明的比例/计数——`overlap/coverage/aspect/fill/fraction/tolerance`→ratio；`accept_min/margin_min/score_min`→score；`max_layers/max_dots_per_note`→count；`slope_tol/outer_ring_scale/outer_ring_white_min/off_staff_min_evidence`→ratio（注释：放大倍数/白像素比例/实心墨占比）。仍无依据的 `precision_min` 记 `unrecorded`（M4 的 `compact_templates` 已在 B1 删除，不再登记）。

资产边界：`src/measure/staff/head/head_prototype_data.inc`（BLSME head 6 原型 + 产品 `kHeadClassFrames`）与 `src/measure/staff/rest/rest_template_data.inc`（BLSME rest 11 原型）是 `tools/font_template_export.py` 生成的 `.inc` 模板数据，不在 constexpr/px 阈值扫描范围；原型选择与 frame 是资产/几何数据，不登记为可调阈值规则。运行期阈值仍是 `head/internal.hpp`、`rest_template.cpp` 等处的 constexpr（已登记）。

配置：仅 `RestThresholds::global` 的 9 键由 `configs/measure.toml` `[measure.rests]` 读取（`load_rest_options`），`config_key=measure.rests.<key>` 并逐键校验；其余 127 键为结构默认值，当前不由 TOML 覆盖。原按类型的 84 个配置槽位已删除。

### 2.3 constexpr

扫描范围：src/{cli,common,measure,purify,recognition,skeleton,assemble,writers} 非 tests、非生成模板 .cpp/.hpp/.h + include/aiaomr/*/api.hpp；非 `//` 注释行。

模式：`constexpr\s+(double|float|int|std::size_t|int64_t|auto(?:\s+\w+)?)\s+(k\w*)`。共 335 条声明 / 328 个唯一名（其中 src-only 334 条 / 328 名，api-only 1 条 / 1 名；另有 91 行非数值 constexpr（如 `const char*` rule_id、`std::array`/`string_view`）不在本数值口径内，未登记）。自动分类：先按显式豁免表排除格式/几何不变量、运行限制与哨兵/数值保护常量（§6.2），其余数值型 `k*` 常量（含 `int kX[]{...}` 数组字面量，`default` 为数组）一律登记为阈值候选（§6.1）；数值类型但值不可解析会报错而非静默跳过。登记规则中 unit 可推断 225 条、`unrecorded` 0 条（不编造单位）。

### 2.4 样本引用

同一扫描范围匹配 `gallery|da_shi|hanabi|stay|yuai|kletka|night|old_man|parade|实测|cell\d+|bar\d+|task-\d+|M-\d+` 的行，共 188 行。映射只做保守规则：constexpr 行内注释 → 该规则；注释块紧贴已登记 constexpr 声明或 measure 阈值字段/组声明 → 其后第一条规则（`include/aiaomr/measure/api.hpp` 的字段/组注释映射到 `cal.mt.*`，共 6 行 → 4 条规则）；其余标 unmapped 并给原因（不猜测关联，不强行全量迁注释；未紧贴的 11 行 api 注释保持 unmapped）。

### 2.5 与 2026-12-14 审计快照对比

`docs/archive/review/20261214_audit_evidence/metrics.md`（2026-12-14，src 口径）记 constexpr 265、样本引用 120；当前树同口径（src-only）复算为 constexpr 334、样本引用 161（期间有算法/文档提交）。本 registry 统一口径额外纳入 `include/aiaomr/*/api.hpp`（+1 constexpr、+27 样本引用），故为 335/188；thresholds 沿用 `check_spec_counts.py` 的 SkeletonThresholds 口径（136/8），measure 阈值结构另列 §5（4 结构 / 14 组 / 138 字段），不混入 136/8。

## 3. 字段与状态

字段语义以 registry 顶层 `field_notes` 为准；要点：

- `rule_id` 全局唯一；threshold 组 `cal.th.group.<g>`、键 `cal.th.<g>.<key>`；measure 结构 `cal.mst.<sid>`、组 `cal.mt.group.<sid>[.<group>]`、字段 `cal.mt.<sid>[.<group>].<key>`；constexpr `cal.ce.<module>.<name>`、豁免 `cal.ex.<module>.<name>`（同文件重名追加 `.occN`）。
- `source` 是生成快照的 `文件:行`；`default` 由代码现行默认值解析（不是从 registry 回写代码）。
- `evidence.status`：`none` / `comment_only`（仅源码注释引用，`distribution=null`，必须给 `reason`）/ `measured`（必须有 `{p25, median, n_pos, n_neg}` 分布）。`status` 由 evidence 派生：`uncalibrated` / `comment_evidence` / `calibrated`。
- `selection_method`：`unrecorded` 376 / 已记录 123；`owner`：`unassigned` 376 / 已认领 123；`effective_date` 为 registry 登记生效日，`code_introduced_date=unrecorded`。新/改阈值必须在 `derivation`（几何推导）或 `evidence`（measured）里给可复核依据。
- `repro`：`python tools/check_calibration_registry.py`（校验命令）。

## 4. thresholds（SkeletonThresholds，8 组 / 136 键）

源码：`include/aiaomr/skeleton/api.hpp`。全部 136 键 `evidence.status=none`、`status=uncalibrated`（未做 measured 分布标定；本轮 T20/T21 新增 derived 规则由 derivation/owner/selection_method 记录，不冒充 measured）；组级规则同。`config_key` 为 `configs/skeleton.toml` 实际键（22 键可配）。

### 4.1 common（7 键，TOML 可配）

组规则 `cal.th.group.common`（include/aiaomr/skeleton/api.hpp:353；evidence=none）。说明：split 与 marks 共用的反复圆点判据（同一语义，两处同值；拆分会导致行为漂移）。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.th.common.repeat_dot_max_deg` | `repeat_dot_max_deg` | 0.8 | deg | `skeleton.common.repeat_dot_max_deg` | api.hpp:354 | 圆点外接框长边上限（deg） |
| `cal.th.common.repeat_dot_min_area_deg2` | `repeat_dot_min_area_deg2` | 0.015 | deg^2 | `skeleton.common.repeat_dot_min_area_deg2` | api.hpp:355 | 圆点连通域面积下限（deg^2；0.015deg²≈6px²@20deg） |
| `cal.th.common.repeat_dot_reach_deg` | `repeat_dot_reach_deg` | 1.2 | deg | `skeleton.common.repeat_dot_reach_deg` | api.hpp:356 | 圆点相对小节线簇的搜索半径（deg） |
| `cal.th.common.repeat_dot_row_tol_deg` | `repeat_dot_row_tol_deg` | 0.4 | deg | `skeleton.common.repeat_dot_row_tol_deg` | api.hpp:357 | 圆点中心到 1.5/2.5deg 行的容差（deg） |
| `cal.th.common.merge_gap_deg` | `merge_gap_deg` | 0.6 | deg | `skeleton.common.merge_gap_deg` | api.hpp:358 | 多位数合并：水平间隙（deg） |
| `cal.th.common.merge_dy_deg` | `merge_dy_deg` | 0.15 | deg | `skeleton.common.merge_dy_deg` | api.hpp:359 | 多位数合并：底边差（deg） |
| `cal.th.common.merge_dh_ratio` | `merge_dh_ratio` | 0.1 | ratio | `skeleton.common.merge_dh_ratio` | api.hpp:360 | 多位数合并：字高差比例 |

### 4.2 lines（4 键，TOML 可配）

组规则 `cal.th.group.lines`（include/aiaomr/skeleton/api.hpp:365；evidence=none）。说明：lines.cpp：五线组 + TAB 组配对。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.th.lines.line_spacing_tol` | `line_spacing_tol` | 0.25 | ratio | `skeleton.lines.line_spacing_tol` | api.hpp:366 | 等间距容差（相对中位间距） |
| `cal.th.lines.tab_spacing_ratio` | `tab_spacing_ratio` | 1.2 | ratio | `skeleton.lines.tab_spacing_ratio` | api.hpp:367 | TAB 弦间距 / 五线间距 下限 |
| `cal.th.lines.tab_gap_min_deg` | `tab_gap_min_deg` | 2.0 | deg | `skeleton.lines.tab_gap_min_deg` | api.hpp:368 | 五线末线到 TAB 首线的间距下限（deg） |
| `cal.th.lines.tab_gap_max_deg` | `tab_gap_max_deg` | 20.0 | deg | `skeleton.lines.tab_gap_max_deg` | api.hpp:369 | 同上上限（deg） |

### 4.3 split（9 键，TOML 可配）

组规则 `cal.th.group.split`（include/aiaomr/skeleton/api.hpp:374；evidence=none）。说明：measure_split.cpp：系统内小节切分。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.th.split.staff_bar_coverage` | `staff_bar_coverage` | 0.9 | ratio | `skeleton.split.staff_bar_coverage` | api.hpp:375 | 五线带竖线贯穿率下限（0..1） |
| `cal.th.split.tab_bar_coverage` | `tab_bar_coverage` | 0.75 | ratio | `skeleton.split.tab_bar_coverage` | api.hpp:376 | TAB 带竖线贯穿率下限（0..1） |
| `cal.th.split.bar_cluster_gap_deg` | `bar_cluster_gap_deg` | 1.5 | deg | `skeleton.split.bar_cluster_gap_deg` | api.hpp:377 | 同一小节线的多根竖线合并间距（deg） |
| `cal.th.split.min_measure_width_deg` | `min_measure_width_deg` | 0.15 | deg | `skeleton.split.min_measure_width_deg` | api.hpp:378 | 最小小节框宽（deg；0.15deg≈3px@20deg） |
| `cal.th.split.interior_margin_deg` | `interior_margin_deg` | 0.25 | deg | `skeleton.split.interior_margin_deg` | api.hpp:379 | 剔除系统首尾竖线的内缩量（deg） |
| `cal.th.split.tab_band_trusted_deg` | `tab_band_trusted_deg` | 2.5 | deg | `skeleton.split.tab_band_trusted_deg` | api.hpp:380 | TAB 带可信的最小高度（deg） |
| `cal.th.split.edge_gap_deg` | `edge_gap_deg` | 5.0 | deg | `skeleton.split.edge_gap_deg` | api.hpp:381 | 所选带终点距右缘超过该值时补线（deg） |
| `cal.th.split.edge_take_deg` | `edge_take_deg` | 3.5 | deg | `skeleton.split.edge_take_deg` | api.hpp:382 | 补线：另一带贴右缘的容差（deg） |
| `cal.th.split.edge_clear_deg` | `edge_clear_deg` | 2.0 | deg | `skeleton.split.edge_clear_deg` | api.hpp:383 | 补线：与已选末条线的净距（deg） |

### 4.4 crop（2 键，TOML 可配）

组规则 `cal.th.group.crop`（include/aiaomr/skeleton/api.hpp:388；evidence=none）。说明：api.cpp：裁片。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.th.crop.crop_margin_deg` | `crop_margin_deg` | 0.5 | deg | `skeleton.crop.crop_margin_deg` | api.hpp:389 | 裁片纵向（上下）外扩，单位 deg；横向不外扩 |
| `cal.th.crop.boundary_trim_search_deg` | `boundary_trim_search_deg` | 1.6 | deg | `skeleton.crop.boundary_trim_search_deg` | api.hpp:390 | 左右边界装饰（小节线/反复圆点）搜索窗，单位 deg |

### 4.5 header（50 键，层内常量）

组规则 `cal.th.group.header`（include/aiaomr/skeleton/api.hpp:395；evidence=none）。说明：meta.cpp：系统 header（谱号/调号/拍号与 header 右缘）。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.th.header.region_ratio` | `region_ratio` | 0.45 | ratio | — | api.hpp:396 | header 搜索窗宽上限占页剩余宽度比例（0..1） |
| `cal.th.header.left_run_min_deg` | `left_run_min_deg` | 1.2 | deg | — | api.hpp:397 | 系统左边线：谱线行连续暗 run 最小长度（deg；1.2deg≈24px@20deg） |
| `cal.th.header.band_pad_deg` | `band_pad_deg` | 0.7 | deg | — | api.hpp:400 | 谱带上下各留的 pad（deg） |
| `cal.th.header.window_deg` | `window_deg` | 10.5 | deg | — | api.hpp:401 | header 字形搜索窗宽（deg） |
| `cal.th.header.start_gap_deg` | `start_gap_deg` | 2.0 | deg | — | api.hpp:402 | 首个字形离系统左边线的最大间隙（deg） |
| `cal.th.header.join_gap_deg` | `join_gap_deg` | 1.1 | deg | — | api.hpp:403 | header 字形串内部水平间隙上限（deg） |
| `cal.th.header.end_pad_deg` | `end_pad_deg` | 0.4 | deg | — | api.hpp:404 | 串右缘外扩 pad（deg） |
| `cal.th.header.block_min_area_deg2` | `block_min_area_deg2` | 0.02 | deg^2 | — | api.hpp:405 | header 墨块面积下限（deg^2） |
| `cal.th.header.clef_min_width_deg` | `clef_min_width_deg` | 1.2 | deg | — | api.hpp:406 | 谱号宽/高下限（deg） |
| `cal.th.header.clef_max_width_deg` | `clef_max_width_deg` | 3.2 | deg | — | api.hpp:407 | — |
| `cal.th.header.clef_min_height_deg` | `clef_min_height_deg` | 3.3 | deg | — | api.hpp:408 | — |
| `cal.th.header.clef_max_height_deg` | `clef_max_height_deg` | 8.0 | deg | — | api.hpp:412 | — |
| `cal.th.header.clef_match_accept` | `clef_match_accept` | 0.4 | score | — | api.hpp:416 | — |
| `cal.th.header.clef_match_min_margin` | `clef_match_min_margin` | 0.3 | score | — | api.hpp:417 | — |
| `cal.th.header.clef_dot_max_deg` | `clef_dot_max_deg` | 0.9 | deg | — | api.hpp:418 | 谱号圆点外接框上限（deg） |
| `cal.th.header.clef_dot_min_height_deg` | `clef_dot_min_height_deg` | 0.2 | deg | — | api.hpp:419 | — |
| `cal.th.header.clef_dot_min_area_deg2` | `clef_dot_min_area_deg2` | 0.015 | deg^2 | — | api.hpp:420 | 圆点面积下限（deg^2；0.015deg²≈6px²@20deg） |
| `cal.th.header.clef_dot_reach_deg` | `clef_dot_reach_deg` | 1.5 | deg | — | api.hpp:421 | 圆点搜索窗：谱号右缘起（deg） |
| `cal.th.header.key_run_min_width_deg` | `key_run_min_width_deg` | 0.2 | deg | — | api.hpp:422 | 调号字形列段宽（deg） |
| `cal.th.header.key_run_max_width_deg` | `key_run_max_width_deg` | 2.2 | deg | — | api.hpp:423 | — |
| `cal.th.header.key_min_height_deg` | `key_min_height_deg` | 1.8 | deg | — | api.hpp:424 | 调号字形高度带（deg） |
| `cal.th.header.key_max_height_deg` | `key_max_height_deg` | 3.0 | deg | — | api.hpp:425 | — |
| `cal.th.header.key_max_accidentals` | `key_max_accidentals` | 7.0 | count | — | api.hpp:426 | 调号升降号数量上限 |
| `cal.th.header.key_match_accept` | `key_match_accept` | 0.8 | score | — | api.hpp:431 | — |
| `cal.th.header.key_match_min_margin` | `key_match_min_margin` | 0.03 | score | — | api.hpp:432 | — |
| `cal.th.header.key_match_min_width_deg` | `key_match_min_width_deg` | 0.45 | deg | — | api.hpp:438 | — |
| `cal.th.header.key_slot_tolerance_deg` | `key_slot_tolerance_deg` | 0.35 | deg | — | api.hpp:444 | — |
| `cal.th.header.key_head_gap_max_deg` | `key_head_gap_max_deg` | 0.9 | deg | — | api.hpp:450 | — |
| `cal.th.header.key_head_min_width_deg` | `key_head_min_width_deg` | 0.75 | deg | — | api.hpp:451 | — |
| `cal.th.header.key_head_max_width_deg` | `key_head_max_width_deg` | 1.4 | deg | — | api.hpp:452 | — |
| `cal.th.header.key_head_wide_max_width_deg` | `key_head_wide_max_width_deg` | 2.0 | deg | — | api.hpp:457 | — |
| `cal.th.header.key_head_min_height_deg` | `key_head_min_height_deg` | 0.3 | deg | — | api.hpp:461 | — |
| `cal.th.header.key_head_max_height_deg` | `key_head_max_height_deg` | 1.1 | deg | — | api.hpp:462 | — |
| `cal.th.header.key_head_min_dy_deg` | `key_head_min_dy_deg` | -0.15 | deg | — | api.hpp:463 | — |
| `cal.th.header.key_head_max_dy_deg` | `key_head_max_dy_deg` | 0.6 | deg | — | api.hpp:464 | — |
| `cal.th.header.key_head_min_fill_ratio` | `key_head_min_fill_ratio` | 0.25 | ratio | — | api.hpp:465 | — |
| `cal.th.header.key_cluster_min_width_deg` | `key_cluster_min_width_deg` | 1.5 | deg | — | api.hpp:471 | — |
| `cal.th.header.key_cluster_stem_min_span_deg` | `key_cluster_stem_min_span_deg` | 1.9 | deg | — | api.hpp:472 | — |
| `cal.th.header.key_cluster_stem_min_width_deg` | `key_cluster_stem_min_width_deg` | 0.1 | deg | — | api.hpp:476 | — |
| `cal.th.header.barline_like_width_deg` | `barline_like_width_deg` | 0.5 | deg | — | api.hpp:477 | 小节线形字形：宽/高（deg），终止 header 链 |
| `cal.th.header.barline_like_height_deg` | `barline_like_height_deg` | 4.2 | deg | — | api.hpp:478 | — |
| `cal.th.header.item_staff_tol_deg` | `item_staff_tol_deg` | 0.35 | deg | — | api.hpp:479 | header 字形必须落在谱表带内的容差（deg） |
| `cal.th.header.timesig_run_min_width_deg` | `timesig_run_min_width_deg` | 0.55 | deg | — | api.hpp:480 | 拍号列段宽（deg） |
| `cal.th.header.timesig_run_max_width_deg` | `timesig_run_max_width_deg` | 2.0 | deg | — | api.hpp:481 | — |
| `cal.th.header.timesig_min_height_deg` | `timesig_min_height_deg` | 3.2 | deg | — | api.hpp:482 | 拍号数字对高度带（deg） |
| `cal.th.header.timesig_max_height_deg` | `timesig_max_height_deg` | 4.2 | deg | — | api.hpp:483 | — |
| `cal.th.header.timesig_event_top_pad_deg` | `timesig_event_top_pad_deg` | 1.25 | deg | — | api.hpp:487 | — |
| `cal.th.header.timesig_event_bottom_pad_deg` | `timesig_event_bottom_pad_deg` | 1.0 | deg | — | api.hpp:488 | — |
| `cal.th.header.timesig_half_min_width_deg` | `timesig_half_min_width_deg` | 0.45 | deg | — | api.hpp:493 | — |
| `cal.th.header.change_digit_accept` | `change_digit_accept` | 0.8 | score | — | api.hpp:494 | 系统内拍号变更事件：数字模板分下限（0..1） |

### 4.6 marks（33 键，层内常量）

组规则 `cal.th.group.marks`（include/aiaomr/skeleton/api.hpp:499；evidence=none）。说明：marks.cpp：小节线/反复/xN/ending/导航判据。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.th.marks.bar_coverage` | `bar_coverage` | 0.85 | ratio | — | api.hpp:500 | 结构记号小节线贯穿率下限（0..1） |
| `cal.th.marks.bar_column_merge_deg` | `bar_column_merge_deg` | 0.1 | deg | — | api.hpp:501 | 小节线列合并间隙（deg；0.1deg≈2px@20deg） |
| `cal.th.marks.repeat_gap_deg` | `repeat_gap_deg` | 2.0 | deg | — | api.hpp:502 | 小节线簇合并间距（deg） |
| `cal.th.marks.boundary_tol_deg` | `boundary_tol_deg` | 0.8 | deg | — | api.hpp:503 | 线簇中心到 box 右缘的容差（deg） |
| `cal.th.marks.thick_line_deg` | `thick_line_deg` | 0.35 | deg | — | api.hpp:504 | 粗线（终止线）厚度下限（deg） |
| `cal.th.marks.text_digit_accept` | `text_digit_accept` | 0.75 | score | — | api.hpp:505 | 印刷小号数字模板分下限（0..1） |
| `cal.th.marks.beat_type_digit_accept` | `beat_type_digit_accept` | 0.87 | score | — | api.hpp:506 | 拍号数字 verify 分下限（BLSME 产品空间库，P0 标定） |
| `cal.th.marks.stroke_peak_ratio` | `stroke_peak_ratio` | 0.6 | ratio | — | api.hpp:507 | 竖笔列投影峰值比例（0..1） |
| `cal.th.marks.stroke_merge_deg` | `stroke_merge_deg` | 0.1 | deg | — | api.hpp:508 | 相邻竖笔列合并间隙（deg；0.1deg≈2px@20deg） |
| `cal.th.marks.stroke_min_width_deg` | `stroke_min_width_deg` | 0.06 | deg | — | api.hpp:509 | 竖笔宽度带（deg） |
| `cal.th.marks.stroke_max_width_deg` | `stroke_max_width_deg` | 0.4 | deg | — | api.hpp:510 | — |
| `cal.th.marks.stroke_pair_gap_deg` | `stroke_pair_gap_deg` | 0.9 | deg | — | api.hpp:511 | 双笔配对最大间距（deg） |
| `cal.th.marks.stroke_align_tol_deg` | `stroke_align_tol_deg` | 0.3 | deg | — | api.hpp:512 | 双笔齐平容差（deg） |
| `cal.th.marks.text_band_up_deg` | `text_band_up_deg` | 3.4 | deg | — | api.hpp:513 | 谱表上方文字带：上界（deg） |
| `cal.th.marks.text_band_gap_deg` | `text_band_gap_deg` | 0.5 | deg | — | api.hpp:514 | 文字带下界距谱线顶（deg） |
| `cal.th.marks.text_glyph_min_height_deg` | `text_glyph_min_height_deg` | 0.45 | deg | — | api.hpp:515 | 文字字形高度带（deg） |
| `cal.th.marks.text_glyph_max_height_deg` | `text_glyph_max_height_deg` | 1.8 | deg | — | api.hpp:516 | — |
| `cal.th.marks.text_glyph_min_aspect` | `text_glyph_min_aspect` | 0.1 | ratio | — | api.hpp:517 | 文字字形宽/高带 |
| `cal.th.marks.text_glyph_max_aspect` | `text_glyph_max_aspect` | 1.5 | ratio | — | api.hpp:518 | — |
| `cal.th.marks.text_glyph_min_area_deg2` | `text_glyph_min_area_deg2` | 0.005 | deg^2 | — | api.hpp:519 | 文字字形面积下限（deg^2） |
| `cal.th.marks.text_token_gap_deg` | `text_token_gap_deg` | 0.35 | deg | — | api.hpp:520 | 文字 token 内字形间隙（deg） |
| `cal.th.marks.x_times_back_deg` | `x_times_back_deg` | 5.0 | deg | — | api.hpp:521 | xN 候选区：末格右缘向左（deg） |
| `cal.th.marks.x_times_forward_deg` | `x_times_forward_deg` | 3.0 | deg | — | api.hpp:522 | xN 候选区：末格右缘向右（deg） |
| `cal.th.marks.ending_bracket_min_width_deg` | `ending_bracket_min_width_deg` | 5.0 | deg | — | api.hpp:523 | ending 括号宽度下限（deg） |
| `cal.th.marks.ending_bracket_max_height_deg` | `ending_bracket_max_height_deg` | 1.2 | deg | — | api.hpp:524 | ending 括号高度上限（deg） |
| `cal.th.marks.ending_bracket_min_thin_ratio` | `ending_bracket_min_thin_ratio` | 4 | ratio | — | api.hpp:525 | 括号宽/厚比下限 |
| `cal.th.marks.ending_bracket_min_lift_deg` | `ending_bracket_min_lift_deg` | 1.2 | deg | — | api.hpp:526 | 括号中心离谱线顶下限（deg） |
| `cal.th.marks.ending_hook_min_drop_deg` | `ending_hook_min_drop_deg` | 0.35 | deg | — | api.hpp:527 | 端点钩向下最短长度（deg） |
| `cal.th.marks.ending_hook_max_width_deg` | `ending_hook_max_width_deg` | 0.25 | deg | — | api.hpp:528 | 端点钩横向容差（deg） |
| `cal.th.marks.ending_pass_search_deg` | `ending_pass_search_deg` | 2.5 | deg | — | api.hpp:529 | pass 数字搜索窗宽（deg） |
| `cal.th.marks.navigation_min_glyphs` | `navigation_min_glyphs` | 3 | count | — | api.hpp:530 | 导航候选最少字形数 |
| `cal.th.marks.navigation_min_width_deg` | `navigation_min_width_deg` | 2.5 | deg | — | api.hpp:531 | 导航候选最小 token 宽（deg） |
| `cal.th.marks.printed_anchor_exclude_deg` | `printed_anchor_exclude_deg` | 2.0 | deg | — | api.hpp:532 | 与格首锚点重合的排除半径（deg） |

### 4.7 printed（17 键，层内常量）

组规则 `cal.th.group.printed`（include/aiaomr/skeleton/api.hpp:537；evidence=none）。说明：printed_chain.cpp：印刷小节号链（含 V 视频尺度一套）。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.th.printed.band_min_deg` | `band_min_deg` | 0.35 | deg | — | api.hpp:538 | 号底边到谱线上线的位置带（deg） |
| `cal.th.printed.band_max_deg` | `band_max_deg` | 3.0 | deg | — | api.hpp:539 | — |
| `cal.th.printed.search_min_deg` | `search_min_deg` | 0.2 | deg | — | api.hpp:540 | 宽搜带（记录位置带外原因用）（deg） |
| `cal.th.printed.search_max_deg` | `search_max_deg` | 3.6 | deg | — | api.hpp:541 | — |
| `cal.th.printed.anchor_tol_deg` | `anchor_tol_deg` | 0.5 | deg | — | api.hpp:542 | 号中心到小节线的最大水平距离（deg） |
| `cal.th.printed.glyph_min_height_deg` | `glyph_min_height_deg` | 0.6 | deg | — | api.hpp:543 | 印刷号字高带（deg） |
| `cal.th.printed.glyph_max_height_deg` | `glyph_max_height_deg` | 1.0 | deg | — | api.hpp:544 | — |
| `cal.th.printed.glyph_search_min_height_deg` | `glyph_search_min_height_deg` | 0.35 | deg | — | api.hpp:545 | 宽搜字号带（deg） |
| `cal.th.printed.glyph_search_max_height_deg` | `glyph_search_max_height_deg` | 2.6 | deg | — | api.hpp:546 | — |
| `cal.th.printed.glyph_min_aspect` | `glyph_min_aspect` | 0.12 | ratio | — | api.hpp:547 | 印刷号宽/高带 |
| `cal.th.printed.glyph_max_aspect` | `glyph_max_aspect` | 0.9 | ratio | — | api.hpp:548 | — |
| `cal.th.printed.glyph_min_area_deg2` | `glyph_min_area_deg2` | 0.008 | deg^2 | — | api.hpp:549 | 印刷号面积下限（deg^2） |
| `cal.th.printed.digit_accept` | `digit_accept` | 0.75 | score | — | api.hpp:550 | 模板分下限（0..1） |
| `cal.th.printed.digit_margin` | `digit_margin` | 0.05 | score | — | api.hpp:551 | 第一名与第二名分差下限（0..1） |
| `cal.th.printed.first_cell_inset_deg` | `first_cell_inset_deg` | 0.5 | deg | — | api.hpp:552 | 首格左界内缩（deg） |
| `cal.th.printed.sort_key_median_ratio` | `sort_key_median_ratio` | 4.0 | ratio | — | api.hpp:560 | key > 已知 key 中位数 × 该倍数 → 丢弃 |
| `cal.th.printed.sort_key_chain_jump_ratio` | `sort_key_chain_jump_ratio` | 6.0 | ratio | — | api.hpp:561 | 相邻已知 key 跳变 > 中位跳变 × 该倍数 → warning |

### 4.8 count（14 键，层内常量）

组规则 `cal.th.group.count`（include/aiaomr/skeleton/api.hpp:566；evidence=none）。说明：printed_chain.cpp：多小节休止计数大字（含 V 视频尺度一套）。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.th.count.band_up_deg` | `band_up_deg` | 3.3 | deg | — | api.hpp:567 | 计数带：谱线上线以上（deg） |
| `cal.th.count.band_bottom_deg` | `band_bottom_deg` | 0.05 | deg | — | api.hpp:568 | 计数带下界（deg） |
| `cal.th.count.digit_min_height_deg` | `digit_min_height_deg` | 1.4 | deg | — | api.hpp:569 | 计数字形高度带（deg） |
| `cal.th.count.digit_max_height_deg` | `digit_max_height_deg` | 3.2 | deg | — | api.hpp:570 | — |
| `cal.th.count.digit_min_aspect` | `digit_min_aspect` | 0.35 | ratio | — | api.hpp:571 | 计数字形宽/高带 |
| `cal.th.count.digit_max_aspect` | `digit_max_aspect` | 1.05 | ratio | — | api.hpp:572 | — |
| `cal.th.count.digit_accept` | `digit_accept` | 0.45 | score | — | api.hpp:573 | 模板分下限（0..1） |
| `cal.th.count.hole_centroid_tol` | `hole_centroid_tol` | 0.18 | ratio | — | api.hpp:574 | 最大内孔纵向重心容差（0..1） |
| `cal.th.count.bottom_clear_deg` | `bottom_clear_deg` | 0.1 | deg | — | api.hpp:575 | 字形底边离搜索带底边的最小距离（deg；0.1deg≈2px@20deg） |
| `cal.th.count.bar_min_coverage` | `bar_min_coverage` | 0.5 | ratio | — | api.hpp:576 | 多小节休止粗条：行覆盖率下限（0..1） |
| `cal.th.count.bar_min_run_ratio` | `bar_min_run_ratio` | 0.5 | ratio | — | api.hpp:577 | 粗条：行内最长连续墨迹/格宽下限（0..1） |
| `cal.th.count.bar_min_thickness_deg` | `bar_min_thickness_deg` | 0.2 | deg | — | api.hpp:578 | 粗条：厚度下限（deg）；须明显厚于谱线光栅 |
| `cal.th.count.bar_max_glyph_ratio` | `bar_max_glyph_ratio` | 0.02 | ratio | — | api.hpp:579 | 粗条列跨度内除谱线/粗条外的墨占比上限（音符/符干/beam） |
| `cal.th.count.bar_row_pad_deg` | `bar_row_pad_deg` | 0.1 | deg | — | api.hpp:580 | 谱线行 ±pad 不计入粗条（deg；0.1deg≈2px@20deg） |

## 5. measure 阈值结构（C4 第二阶段：4 结构 / 14 组 / 138 字段）

源码：`include/aiaomr/measure/api.hpp`。只登记可解析标量默认值与 `RestThresholds::global` 的 9 个 `[measure.rests]` 配置键；`RestThresholds` 无按类型槽位。组级规则不计入证据计数（§1）；字段级与组级 `evidence` 均如实记录注释映射。

| structure | kind | groups | fields | config_exposed | unregistered | source |
|---|---|---|---|---|---|---|
| `measure::AuditOptions` | options_with_thresholds | 1 | 1 | 0 | 0 | api.hpp:411 |
| `measure::StaffSymbolOptions` | options_with_thresholds | 8 | 108 | 0 | 0 | api.hpp:424 |
| `measure::RestThresholds` | thresholds | 1 | 9 | 9 | 0 | api.hpp:639 |
| `measure::MeasureThresholds` | thresholds | 4 | 20 | 0 | 0 | api.hpp:668 |

### 5.1 AuditOptions（1 组 / 1 字段）

结构记录 `cal.mst.audit_options`（include/aiaomr/measure/api.hpp:411；kind=options_with_thresholds）。说明：残差审计参数（单位：deg = 谱线间距）。

#### 5.1.1 audit_options（1 键，层内常量）

组规则 `cal.mt.group.audit_options`（include/aiaomr/measure/api.hpp:411；evidence=none）。说明：残差审计参数（单位：deg = 谱线间距）。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.mt.audit_options.min_uncovered_ratio` | `min_uncovered_ratio` | 0.06 | ratio | — | api.hpp:412 | uncovered_ink warning 阈值 |

### 5.2 StaffSymbolOptions（8 组 / 108 字段）

结构记录 `cal.mst.staff_symbols`（include/aiaomr/measure/api.hpp:424；kind=options_with_thresholds）。说明：符头/符干阈值；长度单位 deg。先给默认值，后续由 P+真实字体标定。

#### 5.2.1 noteheads（8 键，层内常量）

组规则 `cal.mt.group.staff_symbols.noteheads`（include/aiaomr/measure/api.hpp:425；evidence=none）。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.mt.staff_symbols.noteheads.line_tol_deg` | `line_tol_deg` | 0.2 | deg | — | api.hpp:426 | — |
| `cal.mt.staff_symbols.noteheads.space_tol_deg` | `space_tol_deg` | 0.22 | deg | — | api.hpp:427 | — |
| `cal.mt.staff_symbols.noteheads.off_staff_tol_deg` | `off_staff_tol_deg` | 0.55 | deg | — | api.hpp:431 | 合法谱线外符头（上方/下方延伸音）：网格已按边缘间距外推，但外推位附近允许更松容差； 只对“谱线外实心墨证据”够强且离谱外线不超过 max_gap 的候选生效（da_shi cell127/128）。 off_staff_min_evidence 对应 head_scan 的椭圆内部实心墨占比（0–1）。 |
| `cal.mt.staff_symbols.noteheads.off_staff_min_evidence` | `off_staff_min_evidence` | 0.78 | ratio | — | api.hpp:432 | — |
| `cal.mt.staff_symbols.noteheads.off_staff_max_gap_deg` | `off_staff_max_gap_deg` | 4.0 | deg | — | api.hpp:433 | — |
| `cal.mt.staff_symbols.noteheads.outer_ring_scale` | `outer_ring_scale` | 1.3 | ratio | — | api.hpp:434 | 外圈白环检查：椭圆放大倍数 |
| `cal.mt.staff_symbols.noteheads.outer_ring_white_min` | `outer_ring_white_min` | 0.55 | ratio | — | api.hpp:435 | 外圈（排除谱线行）白像素比例下限 |
| `cal.mt.staff_symbols.noteheads.dedup_dist_ratio` | `dedup_dist_ratio` | 0.6 | ratio | — | api.hpp:436 | — |

#### 5.2.2 stems（9 键，层内常量）

组规则 `cal.mt.group.staff_symbols.stems`（include/aiaomr/measure/api.hpp:440；evidence=none）。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.mt.staff_symbols.stems.group_x_tol_deg` | `group_x_tol_deg` | 0.25 | deg | — | api.hpp:441 | 和弦按符头 cx 分组容差；同组共享一根符干 |
| `cal.mt.staff_symbols.stems.length_min_deg` | `length_min_deg` | 2.0 | deg | — | api.hpp:442 | 符干最小长度；core 过滤和最终 band 各检查一次 |
| `cal.mt.staff_symbols.stems.x_right_min_ratio` | `x_right_min_ratio` | 0.2 | ratio | — | api.hpp:443 | 搜索窗内缘 = 组左 + ratio×组宽（向上/向下共用） |
| `cal.mt.staff_symbols.stems.x_right_max_deg` | `x_right_max_deg` | 0.9 | deg | — | api.hpp:444 | 搜索窗向左右两侧外扩上限（历史名，左右都用） |
| `cal.mt.staff_symbols.stems.width_max_deg` | `width_max_deg` | 0.45 | deg | — | api.hpp:445 | 符干带最大宽度；超过视为横梁/宽块 |
| `cal.mt.staff_symbols.stems.ink_coverage_min` | `ink_coverage_min` | 0.9 | ratio | — | api.hpp:446 | 符干沿途暗行覆盖率下限：几乎全墨、不能留空白 |
| `cal.mt.staff_symbols.stems.drift_max_deg` | `drift_max_deg` | 0.2 | deg | — | api.hpp:447 | 各列相对 core（最长）列自由端 y 差；不是 x 漂移 |
| `cal.mt.staff_symbols.stems.attach_gap_deg` | `attach_gap_deg` | 0.45 | deg | — | api.hpp:448 | 带中心到符头椭圆顶点的最大 x 距离 |
| `cal.mt.staff_symbols.stems.gap_deg` | `gap_deg` | 0.15 | deg | — | api.hpp:450 | 符干断口容差（deg，相对 staff spacing）：列追踪超过即停止，唯一判定点。 |

#### 5.2.3 beams（22 键，层内常量）

组规则 `cal.mt.group.staff_symbols.beams`（include/aiaomr/measure/api.hpp:455；evidence=none）。说明：横梁：从 stem 自由端向符头扫；单位 deg；见 docs/archive/plan/20261122beams_plan.md。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.mt.staff_symbols.beams.scan_max_deg` | `scan_max_deg` | 2.2 | deg | — | api.hpp:456 | 从 stem 自由端向符头方向的最大扫描距离 |
| `cal.mt.staff_symbols.beams.lead_in_deg` | `lead_in_deg` | 0.2 | deg | — | api.hpp:457 | 预测 y 到首个暗 run 的允许偏移 |
| `cal.mt.staff_symbols.beams.min_width_deg` | `min_width_deg` | 0.8 | deg | — | api.hpp:458 | 第一层梁最小宽度（逐 stem 首层计数）；非 build_band 宽度门 |
| `cal.mt.staff_symbols.beams.slope_tol` | `slope_tol` | 0.25 | ratio | — | api.hpp:459 | 上下边斜率差上限；≥4 个梁厚样本时 adaptive 按梁厚放大 |
| `cal.mt.staff_symbols.beams.thickness_min_deg` | `thickness_min_deg` | 0.25 | deg | — | api.hpp:462 | thickness_min/max_deg 是初始厚度门；≥4 个梁厚样本时 adaptive 会覆盖： min 可降到 0.5×量得厚度，max 可升到 1.1×量得厚度。 |
| `cal.mt.staff_symbols.beams.thickness_max_deg` | `thickness_max_deg` | 0.8 | deg | — | api.hpp:465 | 视频里 16 分的双梁会糊成一条厚梁（实测 yuai deg21 时 15px≈0.71deg）， 上限留到 0.80 才认得出；粗条/黑块没有两端符干，靠成对判据挡住。 |
| `cal.mt.staff_symbols.beams.on_staff_line_tol_deg` | `on_staff_line_tol_deg` | 0.1 | deg | — | api.hpp:468 | 贴谱线判定：run 中心到任一谱线 y 的距离上限（deg）。实测谱线行厚中位 0.05deg、 p95 0.118deg，0.10deg≈2× 中位线厚，覆盖光栅/AA。 |
| `cal.mt.staff_symbols.beams.on_staff_line_thin_ratio` | `on_staff_line_thin_ratio` | 1.0 | ratio | — | api.hpp:472 | 贴谱线细 run 丢弃：垂直厚度 < 本比例 × thickness_min_deg（×slope_factor）的贴线 run 不入层。实测真梁 1.08–2.35×（p50 2.0×）、on-line accepted 无 <1.0×；被丢的 0.5–1.0× 带是 1–14px 跨线竖片（未成梁），关掉此门合成 M27 丢第二层梁。 |
| `cal.mt.staff_symbols.beams.thickness_min_ratio` | `thickness_min_ratio` | 1.5 | ratio | — | api.hpp:473 | 梁厚/符干宽下限；只卡“梁比符干还薄” |
| `cal.mt.staff_symbols.beams.max_stack_gap_deg` | `max_stack_gap_deg` | 0.6 | deg | — | api.hpp:474 | 同一 stem 柱上相邻梁层之间允许的最大间隙 |
| `cal.mt.staff_symbols.beams.max_layers` | `max_layers` | 3 | count | — | api.hpp:475 | 最多梁层数；pair 扫描与层计数/灰度补层共用 |
| `cal.mt.staff_symbols.beams.attach_tol_deg` | `attach_tol_deg` | 0.15 | deg | — | api.hpp:477 | 非源 stem 的 x 认领容差；源 stem 用 max(attach_tol_deg, orphan_tol_deg) 且跳过 y 门。 |
| `cal.mt.staff_symbols.beams.attach_band_deg` | `attach_band_deg` | 0.5 | deg | — | api.hpp:478 | 非源 stem 自由端到梁中心线的 y 容差 |
| `cal.mt.staff_symbols.beams.orphan_tol_deg` | `orphan_tol_deg` | 0.25 | deg | — | api.hpp:481 | 源 stem x 容差下限 + 无主 band 的源 stem 救援容差；0.25deg≈4.25px@deg17， 对应梁墨从符干右侧起画、x0 右移约 3–4px（pair.cpp assign_stems）。 |
| `cal.mt.staff_symbols.beams.max_pair_gap_deg` | `max_pair_gap_deg` | 15.0 | deg | — | api.hpp:483 | 初始最大成对间距；≥2 个间距样本时 adaptive 按 max(option, 1.5×中位间距) 放大。 |
| `cal.mt.staff_symbols.beams.min_pair_gap_deg` | `min_pair_gap_deg` | 0.06 | deg | — | api.hpp:485 | 成对符干最小间距（deg）：<1px 视作同一列抗锯齿；按 deg 归一化后 P/V 同一含义。 |
| `cal.mt.staff_symbols.beams.stem_width_min_deg` | `stem_width_min_deg` | 0.08 | deg | — | api.hpp:488 | stem 框宽/deg 统一夹在该区间：pair 用两端框宽，adaptive/merge 用全格框宽中位； stem_px>=1 自带 1px AA 下限，默认 [0.08,0.15]。 |
| `cal.mt.staff_symbols.beams.stem_width_max_deg` | `stem_width_max_deg` | 0.15 | deg | — | api.hpp:489 | — |
| `cal.mt.staff_symbols.beams.max_column_gap_deg` | `max_column_gap_deg` | 0.25 | deg | — | api.hpp:490 | pair 分列与 merge 的最大列间隙 |
| `cal.mt.staff_symbols.beams.min_layer_width_deg` | `min_layer_width_deg` | 0.15 | deg | — | api.hpp:493 | build_band 默认最小宽度、后续层（layer>0）下限；≥2 个间距样本时 adaptive 可缩到 0.5×中位间距（至少 2px）。 |
| `cal.mt.staff_symbols.beams.thickness_layer_tolerance` | `thickness_layer_tolerance` | 0.2 | ratio | — | api.hpp:494 | 层归属：偏离该 stem 中位厚度的比例上限 |
| `cal.mt.staff_symbols.beams.min_ink_coverage` | `min_ink_coverage` | 0.8 | ratio | — | api.hpp:497 | 唯一 coverage 门：polygon 整体墨迹覆盖率下限（逐列两门在 10 个 dev 单元 3583 band 中 无边际贡献，已删）。 |

#### 5.2.4 flags（16 键，层内常量）

组规则 `cal.mt.group.staff_symbols.flags`（include/aiaomr/measure/api.hpp:506；evidence=none）。说明：符尾：从连通块真实墨迹提取，按白色空腔数拆钩；见 docs/archive/plan/20261124flag_bay_plan.md。 max_len/max_width 是 ROI 搜索边界；其余是接受阈值（原 flag_internal/scan/bays 的 constexpr/字面量迁入）。机械光栅 floor、根搜索 pad、bay margin、barrier 半径、细横线 run 长度、最多 2 bay / 3 hook 仍为内部实现常量，不是可调参数。 只在 beam_layers==0 的 stem 上运行；beam_layers>0 直接 0，未知(<0) 跳过。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.mt.staff_symbols.flags.max_len_deg` | `max_len_deg` | 4.0 | deg | — | api.hpp:507 | ROI：从 stem 自由端向符头方向的最大纵向长度 |
| `cal.mt.staff_symbols.flags.max_width_deg` | `max_width_deg` | 1.5 | deg | — | api.hpp:508 | ROI：从 stem 右侧向外的最大横向宽度 |
| `cal.mt.staff_symbols.flags.min_root_area_deg2` | `min_root_area_deg2` | 0.015 | deg^2 | — | api.hpp:509 | 根部连通块面积下限（0.015×17²≈4.3px²） |
| `cal.mt.staff_symbols.flags.min_ink_area_deg2` | `min_ink_area_deg2` | 0.042 | deg^2 | — | api.hpp:510 | 拆钩总墨量 / bay 计数入口面积下限 |
| `cal.mt.staff_symbols.flags.min_group_area_deg2` | `min_group_area_deg2` | 0.028 | deg^2 | — | api.hpp:511 | 清理谱线后总墨量 / 拆钩后每组墨量下限 |
| `cal.mt.staff_symbols.flags.min_box_deg` | `min_box_deg` | 0.24 | deg | — | api.hpp:512 | ROI/根块/bay 最小边长（0.24×17≈4.1px） |
| `cal.mt.staff_symbols.flags.min_glyph_width_deg` | `min_glyph_width_deg` | 0.55 | deg | — | api.hpp:513 | 符尾清理后 bbox 最小宽 |
| `cal.mt.staff_symbols.flags.min_glyph_height_deg` | `min_glyph_height_deg` | 0.9 | deg | — | api.hpp:514 | 符尾清理后 bbox 最小高 |
| `cal.mt.staff_symbols.flags.bay_thickness_min_deg` | `bay_thickness_min_deg` | 0.18 | deg | — | api.hpp:515 | 钩间白区厚度下限 |
| `cal.mt.staff_symbols.flags.bay_thickness_max_deg` | `bay_thickness_max_deg` | 0.6 | deg | — | api.hpp:516 | 钩间白区厚度上限 |
| `cal.mt.staff_symbols.flags.bay_mask_max_thickness_deg` | `bay_mask_max_thickness_deg` | 0.18 | deg | — | api.hpp:517 | bay 屏障中可穿越细横线厚度上限 |
| `cal.mt.staff_symbols.flags.min_barrier_thickness_deg` | `min_barrier_thickness_deg` | 0.06 | deg | — | api.hpp:518 | bay 围栏厚度下限 |
| `cal.mt.staff_symbols.flags.bay_min_area_deg2` | `bay_min_area_deg2` | 0.04 | deg^2 | — | api.hpp:519 | bay 面积下限 |
| `cal.mt.staff_symbols.flags.bay_max_area_fraction` | `bay_max_area_fraction` | 0.55 | ratio | — | api.hpp:520 | bay 面积 / bbox 上限 |
| `cal.mt.staff_symbols.flags.bay_min_contact_ratio` | `bay_min_contact_ratio` | 0.1 | ratio | — | api.hpp:521 | 接触像素 / 周长下限 |
| `cal.mt.staff_symbols.flags.bay_min_barrier_count` | `bay_min_barrier_count` | 3 | count | — | api.hpp:522 | 围栏厚度均值的接触点数量下限 |

#### 5.2.5 slides（13 键，层内常量）

组规则 `cal.mt.group.staff_symbols.slides`（include/aiaomr/measure/api.hpp:528；evidence=none）。说明：五线谱侧滑音斜线：去谱线/符干/梁/尾后按连通域拟合直线，端点贴符头才关联； 与 TAB slide 独立（TAB 斜线在 MeasureData）。长度/间隙单位 deg。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.mt.staff_symbols.slides.min_angle_deg` | `min_angle_deg` | 10.0 | deg | — | api.hpp:529 | 斜线与水平线的夹角下限（staff/TAB 统一 10°–75°） |
| `cal.mt.staff_symbols.slides.max_angle_deg` | `max_angle_deg` | 75.0 | deg | — | api.hpp:530 | 夹角上限（更陡的是符干/小节线） |
| `cal.mt.staff_symbols.slides.min_length_deg` | `min_length_deg` | 0.45 | deg | — | api.hpp:531 | 斜线最小跨度 |
| `cal.mt.staff_symbols.slides.pair_min_length_deg` | `pair_min_length_deg` | 1.5 | deg | — | api.hpp:534 | 符头对之间的 slide 线最小跨度：实测真 pair（v4/tenshi）1.9–2.8deg；弧端/♯ 残片 这类假 pair 候选 ≤1.3deg。单侧斜线仍用 min_length_deg。 |
| `cal.mt.staff_symbols.slides.min_fill` | `min_fill` | 0.04 | ratio | — | api.hpp:535 | 外接框填充率下限（排除点状噪声） |
| `cal.mt.staff_symbols.slides.max_fill` | `max_fill` | 0.38 | ratio | — | api.hpp:536 | 填充率上限（实心字形/圆点） |
| `cal.mt.staff_symbols.slides.max_thickness_deg` | `max_thickness_deg` | 0.35 | deg | — | api.hpp:537 | 面积/跨度得到的平均厚度上限 |
| `cal.mt.staff_symbols.slides.max_residual_deg` | `max_residual_deg` | 0.12 | deg | — | api.hpp:538 | 连通域到拟合直线的最大垂距（排除弯弧） |
| `cal.mt.staff_symbols.slides.merge_gap_deg` | `merge_gap_deg` | 0.7 | deg | — | api.hpp:539 | 被谱线切断的同一直线段合并间隙 |
| `cal.mt.staff_symbols.slides.merge_angle_tol_deg` | `merge_angle_tol_deg` | 8.0 | deg | — | api.hpp:540 | 合并时的方向一致性容差 |
| `cal.mt.staff_symbols.slides.head_gap_x_deg` | `head_gap_x_deg` | 3.0 | deg | — | api.hpp:541 | 端点 x 距符头框的水平上限 |
| `cal.mt.staff_symbols.slides.head_gap_y_deg` | `head_gap_y_deg` | 2.0 | deg | — | api.hpp:542 | 端点 y 距符头框的垂直上限 |
| `cal.mt.staff_symbols.slides.head_overlap_max` | `head_overlap_max` | 0.35 | ratio | — | api.hpp:543 | 斜线框与符头框重叠上限（超过=符头笔画） |

#### 5.2.6 connectors（11 键，层内常量）

组规则 `cal.mt.group.staff_symbols.connectors`（include/aiaomr/measure/api.hpp:550；evidence=comment_only: staff_gallery）。说明：连音弧（tie/slur）：去谱线/符干/梁/尾后找细弧，两端关联相邻符头； 长度单位 deg（五线间距），见 connector_scan.cpp。edge_tol 按 gallery deg=17 标定： 高声部 tie 的弧端离符头框边缘约 0.7–0.78deg（建议值 0.5 会漏），故取 0.8。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.mt.staff_symbols.connectors.head_x_tol_deg` | `head_x_tol_deg` | 0.9 | deg | — | api.hpp:551 | 端点 x 距符头中心的上限 |
| `cal.mt.staff_symbols.connectors.head_y_tol_deg` | `head_y_tol_deg` | 6.0 | deg | — | api.hpp:554 | 端点 y 距符头中心的上限：GP8 的 slur/legato 长弧常画在符干/横梁上方，端点可高出 符头中心 5–6deg（v4 bar25 实测 ~5.7deg）；x 仍贴同一符头列（head_x/edge_tol）约束。 |
| `cal.mt.staff_symbols.connectors.min_span_deg` | `min_span_deg` | 0.8 | deg | — | api.hpp:555 | 两符头/弧的最小水平跨度 |
| `cal.mt.staff_symbols.connectors.max_span_deg` | `max_span_deg` | 40.0 | deg | — | api.hpp:559 | 最大水平跨度：整小节/半小节长 slur 与 GP8 legato 长弧可横跨 4–8 个符头； v4 stress 实测 legato 弧跨度 13.8deg、整小节 slur 约 28deg，故上限放到 40deg （> 小节宽度上限，仍由端点贴符头/厚度/bow/平滑性门约束，不靠跨度截断长弧）。 |
| `cal.mt.staff_symbols.connectors.max_height_deg` | `max_height_deg` | 6.0 | deg | — | api.hpp:563 | 弧外接框高上限：GP8 长 legato 弧/整小节 slur 明显高于短连音弧；v4 stress 实测 legato 弧高约 4.4deg、整小节 slur 约 5–6deg，放到 6.0deg（仍远小于谱表/符干高， 由 bow/厚度/轨迹平滑/端点贴符头约束，不靠高度截断长弧）。 |
| `cal.mt.staff_symbols.connectors.min_thickness_deg` | `min_thickness_deg` | 0.08 | deg | — | api.hpp:564 | 弧厚度下限（逐列墨迹数的中位） |
| `cal.mt.staff_symbols.connectors.max_thickness_deg` | `max_thickness_deg` | 0.3 | deg | — | api.hpp:565 | 弧厚度上限（V 视频帧模糊加粗；P 扫描约 0.1–0.15deg） |
| `cal.mt.staff_symbols.connectors.fill_max` | `fill_max` | 0.45 | ratio | — | api.hpp:566 | 外接框填充率上限（细弧 vs 实心字形） |
| `cal.mt.staff_symbols.connectors.edge_tol_deg` | `edge_tol_deg` | 1.0 | deg | — | api.hpp:567 | 端点 x 距符头框边缘的上限（V 视频弧端常被截短） |
| `cal.mt.staff_symbols.connectors.min_bow_deg` | `min_bow_deg` | 0.06 | deg | — | api.hpp:568 | 弧顶偏离两端连线的下限（排除直线/谱线） |
| `cal.mt.staff_symbols.connectors.max_point_step_deg` | `max_point_step_deg` | 0.2 | deg | — | api.hpp:572 | 轨迹平滑性：逐列墨迹均值 y 的相邻跳变上限。连音弧一定是平滑弧线，实测真弧 逐列跳变 ≤0.07deg（staff_gallery 8 条 TP），而把符头/横梁残迹串起来的折线可达 0.58deg（parade M2 的 2 条 FP）；0.20deg 留 3 倍余量，不收紧 span/端点参数。 |

#### 5.2.7 accidentals（16 键，层内常量）

组规则 `cal.mt.group.staff_symbols.accidentals`（include/aiaomr/measure/api.hpp:577；evidence=none）。说明：小节内临时记号：连通域候选 → ♯/♭/♮ 模板匹配 → 关联右侧符头。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.mt.staff_symbols.accidentals.width_min_deg` | `width_min_deg` | 0.3 | deg | — | api.hpp:578 | — |
| `cal.mt.staff_symbols.accidentals.width_max_deg` | `width_max_deg` | 1.6 | deg | — | api.hpp:579 | — |
| `cal.mt.staff_symbols.accidentals.height_min_deg` | `height_min_deg` | 1.45 | deg | — | api.hpp:580 | — |
| `cal.mt.staff_symbols.accidentals.height_max_deg` | `height_max_deg` | 3.2 | deg | — | api.hpp:581 | — |
| `cal.mt.staff_symbols.accidentals.area_min_deg2` | `area_min_deg2` | 0.03 | deg^2 | — | api.hpp:582 | — |
| `cal.mt.staff_symbols.accidentals.aspect_min` | `aspect_min` | 0.15 | ratio | — | api.hpp:583 | — |
| `cal.mt.staff_symbols.accidentals.aspect_max` | `aspect_max` | 0.9 | ratio | — | api.hpp:584 | — |
| `cal.mt.staff_symbols.accidentals.coverage_min` | `coverage_min` | 0.82 | ratio | — | api.hpp:585 | — |
| `cal.mt.staff_symbols.accidentals.precision_min` | `precision_min` | 0.78 | score | — | api.hpp:586 | — |
| `cal.mt.staff_symbols.accidentals.score_min` | `score_min` | 0.86 | score | — | api.hpp:587 | — |
| `cal.mt.staff_symbols.accidentals.margin_min` | `margin_min` | 0.02 | score | — | api.hpp:588 | 第一名与第二名模板分之差下限 |
| `cal.mt.staff_symbols.accidentals.notehead_dy_max_deg` | `notehead_dy_max_deg` | 0.45 | deg | — | api.hpp:589 | — |
| `cal.mt.staff_symbols.accidentals.flat_dy_max_deg` | `flat_dy_max_deg` | 0.8 | deg | — | api.hpp:590 | ♭ 字形碗心定位误差比 ♯/♮ 大 |
| `cal.mt.staff_symbols.accidentals.notehead_dx_max_deg` | `notehead_dx_max_deg` | 2.5 | deg | — | api.hpp:591 | 临时记号右缘到符头中心的最大距离 |
| `cal.mt.staff_symbols.accidentals.notehead_overlap_max` | `notehead_overlap_max` | 0.4 | ratio | — | api.hpp:592 | 与符头框重叠比例超过则不候选 |
| `cal.mt.staff_symbols.accidentals.flat_bottom_offset_deg` | `flat_bottom_offset_deg` | 0.35 | deg | — | api.hpp:593 | ♭ 碗心≈音高：bbox 底边向上该值得到锚点 y |

#### 5.2.8 dots（13 键，层内常量）

组规则 `cal.mt.group.staff_symbols.dots`（include/aiaomr/measure/api.hpp:598；evidence=none）。说明：附点：小圆点候选，按“符头右侧、同空间中心”关联；线上音符的附点在线上方间。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.mt.staff_symbols.dots.width_min_deg` | `width_min_deg` | 0.12 | deg | — | api.hpp:599 | — |
| `cal.mt.staff_symbols.dots.width_max_deg` | `width_max_deg` | 0.62 | deg | — | api.hpp:600 | — |
| `cal.mt.staff_symbols.dots.height_min_deg` | `height_min_deg` | 0.12 | deg | — | api.hpp:601 | — |
| `cal.mt.staff_symbols.dots.height_max_deg` | `height_max_deg` | 0.62 | deg | — | api.hpp:602 | — |
| `cal.mt.staff_symbols.dots.area_min_deg2` | `area_min_deg2` | 0.01 | deg^2 | — | api.hpp:603 | — |
| `cal.mt.staff_symbols.dots.area_max_deg2` | `area_max_deg2` | 0.3 | deg^2 | — | api.hpp:604 | — |
| `cal.mt.staff_symbols.dots.aspect_min` | `aspect_min` | 0.55 | ratio | — | api.hpp:605 | — |
| `cal.mt.staff_symbols.dots.aspect_max` | `aspect_max` | 1.8 | ratio | — | api.hpp:606 | — |
| `cal.mt.staff_symbols.dots.notehead_dx_min_deg` | `notehead_dx_min_deg` | 0.75 | deg | — | api.hpp:607 | 附点中心相对符头中心的最小水平距离 |
| `cal.mt.staff_symbols.dots.notehead_dx_max_deg` | `notehead_dx_max_deg` | 2.5 | deg | — | api.hpp:608 | 临时记号右缘到符头中心的最大距离 |
| `cal.mt.staff_symbols.dots.notehead_dy_max_deg` | `notehead_dy_max_deg` | 0.4 | deg | — | api.hpp:609 | — |
| `cal.mt.staff_symbols.dots.line_dot_offset_deg` | `line_dot_offset_deg` | 0.5 | deg | — | api.hpp:610 | 线上音符：附点在线上方的空间中心 |
| `cal.mt.staff_symbols.dots.max_dots_per_note` | `max_dots_per_note` | 2 | count | — | api.hpp:611 | — |

### 5.3 RestThresholds（1 组 / 9 字段）

结构记录 `cal.mst.rest_thresholds`（include/aiaomr/measure/api.hpp:639；kind=thresholds）。说明：休止全局阈值：结构候选、碎片合并与辅助门。长度单位为五线间距 deg。 whole/half 是线位锚定的小矩形（矩形门在 rest_decision.hpp）；四分/八分/十六/三十二分走 模板匹配（模板门在 rest_template_match.cpp）。休止不再有按类型展开的配置槽位。

#### 5.3.1 global（9 键，TOML 可配）

组规则 `cal.mt.group.rest_thresholds.global`（include/aiaomr/measure/api.hpp:640；evidence=none）。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.mt.rest_thresholds.global.band_pad_deg` | `band_pad_deg` | 0.5 | deg | `measure.rests.band_pad_deg` | api.hpp:641 | — |
| `cal.mt.rest_thresholds.global.merge_overlap` | `merge_overlap` | 0.35 | ratio | `measure.rests.merge_overlap` | api.hpp:642 | — |
| `cal.mt.rest_thresholds.global.merge_gap_deg` | `merge_gap_deg` | 0.6 | deg | `measure.rests.merge_gap_deg` | api.hpp:643 | — |
| `cal.mt.rest_thresholds.global.min_area_deg2` | `min_area_deg2` | 0.02 | deg^2 | `measure.rests.min_area_deg2` | api.hpp:644 | — |
| `cal.mt.rest_thresholds.global.min_width_deg` | `min_width_deg` | 0.35 | deg | `measure.rests.min_width_deg` | api.hpp:645 | — |
| `cal.mt.rest_thresholds.global.max_width_deg` | `max_width_deg` | 1.7 | deg | `measure.rests.max_width_deg` | api.hpp:646 | — |
| `cal.mt.rest_thresholds.global.min_height_deg` | `min_height_deg` | 0.18 | deg | `measure.rests.min_height_deg` | api.hpp:647 | — |
| `cal.mt.rest_thresholds.global.max_height_deg` | `max_height_deg` | 3.6 | deg | `measure.rests.max_height_deg` | api.hpp:648 | — |
| `cal.mt.rest_thresholds.global.tab_pad_deg` | `tab_pad_deg` | 0.55 | deg | `measure.rests.tab_pad_deg` | api.hpp:649 | — |

### 5.4 MeasureThresholds（4 组 / 20 字段）

结构记录 `cal.mst.measure_thresholds`（include/aiaomr/measure/api.hpp:668；kind=thresholds）。说明：算法阈值：TAB 数字/滑音/模板阈值已内聚为本文件默认值，不再从 configs/measure.toml 覆盖； 用户可配项只剩 [measure.rests]（见 load_rest_options）。单位注释里的“弦距”= TAB tab_spacing。

#### 5.4.1 tab_digits（10 键，层内常量）

组规则 `cal.mt.group.measure_thresholds.tab_digits`（include/aiaomr/measure/api.hpp:670；evidence=none）。说明：tab_digits.cpp：TAB 数字块扫描与弦号分配。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.mt.measure_thresholds.tab_digits.band_pad_deg` | `band_pad_deg` | 0.5 | deg | — | api.hpp:671 | tab_lines 带上下各放宽（弦距） |
| `cal.mt.measure_thresholds.tab_digits.block_width_min_deg` | `block_width_min_deg` | 0.25 | deg | — | api.hpp:673 | M3 统一比例带（P/V 共用）：宽/高都是 TAB 弦距的倍数；P/V 差异只留成像域处理。 数字块宽带下限（弦距） |
| `cal.mt.measure_thresholds.tab_digits.block_width_max_deg` | `block_width_max_deg` | 0.8 | deg | — | api.hpp:674 | 数字块宽带上限（弦距） |
| `cal.mt.measure_thresholds.tab_digits.block_height_min_deg` | `block_height_min_deg` | 0.68 | deg | — | api.hpp:675 | 数字块高带下限（弦距） |
| `cal.mt.measure_thresholds.tab_digits.block_height_max_deg` | `block_height_max_deg` | 1.0 | deg | — | api.hpp:676 | 数字块高带上限（弦距） |
| `cal.mt.measure_thresholds.tab_digits.block_min_area_deg2` | `block_min_area_deg2` | 0.03 | deg^2 | — | api.hpp:677 | 数字块面积下限（弦距^2） |
| `cal.mt.measure_thresholds.tab_digits.glyph_gap_deg` | `glyph_gap_deg` | 0.35 | deg | — | api.hpp:678 | 同块多字形合并的最大间隙（弦距） |
| `cal.mt.measure_thresholds.tab_digits.string_center_max_deg` | `string_center_max_deg` | 0.5 | deg | — | api.hpp:679 | 块中心离最近弦线超过该值不判弦号（弦距） |
| `cal.mt.measure_thresholds.tab_digits.slide_height_ratio` | `slide_height_ratio` | 0.82 | ratio | — | api.hpp:680 | 滑弦斜线剔除：高 < 同弦中位高 x 该比例 |
| `cal.mt.measure_thresholds.tab_digits.slide_width_ratio` | `slide_width_ratio` | 0.9 | ratio | — | api.hpp:681 | 滑弦斜线剔除：宽 < 同弦中位宽 x 该比例 |

#### 5.4.2 tab_slides（7 键，层内常量）

组规则 `cal.mt.group.measure_thresholds.tab_slides`（include/aiaomr/measure/api.hpp:686；evidence=none）。说明：tab_slides.cpp（M3c）：TAB 滑音斜线；长度/间隙以 TAB 弦距为单位，角度单位为度。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.mt.measure_thresholds.tab_slides.min_angle_deg` | `min_angle_deg` | 10.0 | deg | — | api.hpp:687 | 斜线角度下限（更小是弦线；staff/TAB 统一 10°–75°） |
| `cal.mt.measure_thresholds.tab_slides.max_angle_deg` | `max_angle_deg` | 75.0 | deg | — | api.hpp:688 | 斜线角度上限（更大是小节线/符干） |
| `cal.mt.measure_thresholds.tab_slides.min_length_deg` | `min_length_deg` | 0.5 | deg | — | api.hpp:689 | 最短斜线长度；Hough 也用它做 minLineLength |
| `cal.mt.measure_thresholds.tab_slides.max_link_gap_deg` | `max_link_gap_deg` | 1.2 | deg | — | api.hpp:690 | 斜线到数字块的最大水平间隙 |
| `cal.mt.measure_thresholds.tab_slides.max_center_dy_deg` | `max_center_dy_deg` | 1.5 | deg | — | api.hpp:691 | 斜线中心与数字块中心的最大纵向偏差 |
| `cal.mt.measure_thresholds.tab_slides.self_overlap` | `self_overlap` | 0.5 | ratio | — | api.hpp:692 | 线段外接框与数字块重叠比例超过即视为数字笔画 |
| `cal.mt.measure_thresholds.tab_slides.hough_gap_deg` | `hough_gap_deg` | 0.2 | deg | — | api.hpp:693 | Hough 断线间隙（也是 Hough 投票阈值系数） |

#### 5.4.3 glyphs（2 键，层内常量）

组规则 `cal.mt.group.measure_thresholds.glyphs`（include/aiaomr/measure/api.hpp:698；evidence=none）。说明：tab_glyphs.cpp：0-9 模板分类双闸；归一化画布 16x24（见文件头口径）。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.mt.measure_thresholds.glyphs.accept_min` | `accept_min` | 0.75 | score | — | api.hpp:699 | 模板分下限（0..1） |
| `cal.mt.measure_thresholds.glyphs.margin_min` | `margin_min` | 0.02 | score | — | api.hpp:700 | 第一名与第二名分差下限（0..1；沿用旧 v0 口径 0.02） |

#### 5.4.4 columns（1 键，层内常量）

组规则 `cal.mt.group.measure_thresholds.columns`（include/aiaomr/measure/api.hpp:705；evidence=none）。说明：columns（装配）：同列判定与列内去重。

| rule_id | key | default | unit | config_key | source | 说明 |
|---|---|---|---|---|---|---|
| `cal.mt.measure_thresholds.columns.chord_gap_deg` | `chord_gap_deg` | 0.5 | deg | — | api.hpp:706 | 相邻数字块中心 x 差 <= 该值（弦距）视为同一列/和弦 |

## 6. constexpr 自动分类

| layer | 声明数 | 登记阈值候选 | 豁免 |
|---|---|---|---|
| api | 1 | 0 | 1 |
| assemble | 3 | 0 | 3 |
| cli | 6 | 0 | 6 |
| common | 9 | 2 | 7 |
| measure | 129 | 108 | 21 |
| purify | 128 | 80 | 48 |
| recognition | 4 | 0 | 4 |
| skeleton | 52 | 35 | 17 |
| writers | 3 | 0 | 3 |

> `api` = `include/aiaomr/*/api.hpp`（本阶段只纳入 2 条 constexpr，均为豁免项）。

### 6.1 已登记阈值候选（225 条）

默认单位按名字后缀推断；`unrecorded` 表示源码未标明单位（未编造）。证据只来自 §7 的注释映射。

#### 6.1 common（2 条）

| rule_id | default | unit | source | evidence |
|---|---|---|---|---|
| `cal.ce.common.glyph_match.binary_f1.kResponseMargin` | 0.0001 | score | src/common/glyph_match/binary_f1.cpp:265 | none |
| `cal.ce.common.review.internal.kReviewLowConfidenceThreshold` | 0.6 | score | src/common/review/internal.hpp:76 | comment_only |

#### 6.1 measure（108 条）

| rule_id | default | unit | source | evidence |
|---|---|---|---|---|
| `cal.ce.measure.audit.internal.kBorderMarginDeg` | 0.1 | deg | src/measure/audit/internal.hpp:22 | none |
| `cal.ce.measure.audit.internal.kContentZoneStaffDeg` | 1.6 | deg | src/measure/audit/internal.hpp:24 | none |
| `cal.ce.measure.audit.internal.kContentZoneTabDeg` | 1.5 | deg | src/measure/audit/internal.hpp:25 | none |
| `cal.ce.measure.audit.internal.kBeamMaskPadDeg` | 0.1 | deg | src/measure/audit/internal.hpp:27 | none |
| `cal.ce.measure.audit.internal.kMaskSuspiciousSymbolRatio` | 0.6 | ratio | src/measure/audit/internal.hpp:29 | none |
| `cal.ce.measure.audit.internal.kMaskSuspiciousTotalRatio` | 0.9 | ratio | src/measure/audit/internal.hpp:30 | none |
| `cal.ce.measure.staff.beam.scan.kPeak` | 0.55 | score | src/measure/staff/beam/scan.cpp:427 | none |
| `cal.ce.measure.staff.beam.scan.kValley` | 0.72 | score | src/measure/staff/beam/scan.cpp:428 | none |
| `cal.ce.measure.staff.cross_measure.kCrossSpanFactorRatio` | 2.0 | ratio | src/measure/staff/cross_measure.cpp:27 | none |
| `cal.ce.measure.staff.cross_measure.kAdjacencyTolDeg` | 1.2 | deg | src/measure/staff/cross_measure.cpp:29 | none |
| `cal.ce.measure.staff.cross_measure.kMaxLineShiftDeg` | 4.0 | deg | src/measure/staff/cross_measure.cpp:30 | none |
| `cal.ce.measure.staff.head.internal.kHalfHoleRatioMin` | 0.25 | ratio | src/measure/staff/head/internal.hpp:22 | comment_only |
| `cal.ce.measure.staff.head.internal.kHalfHoleRatioMax` | 0.72 | ratio | src/measure/staff/head/internal.hpp:23 | none |
| `cal.ce.measure.staff.head.internal.kWholeHoleRatioMin` | 0.2 | ratio | src/measure/staff/head/internal.hpp:24 | none |
| `cal.ce.measure.staff.head.internal.kWholeHoleRatioMax` | 0.6 | ratio | src/measure/staff/head/internal.hpp:25 | none |
| `cal.ce.measure.staff.head.internal.kHollowCoverageMin` | 0.7 | ratio | src/measure/staff/head/internal.hpp:28 | comment_only |
| `cal.ce.measure.staff.head.internal.kSolidNccMin` | 0.72 | score | src/measure/staff/head/internal.hpp:32 | none |
| `cal.ce.measure.staff.head.internal.kHollowNccMin` | 0.55 | score | src/measure/staff/head/internal.hpp:33 | none |
| `cal.ce.measure.staff.head.internal.kProposalSolidNccMin` | 0.53 | score | src/measure/staff/head/internal.hpp:38 | none |
| `cal.ce.measure.staff.head.internal.kProposalHalfNccMin` | 0.5 | score | src/measure/staff/head/internal.hpp:39 | none |
| `cal.ce.measure.staff.head.internal.kProposalWholeNccMin` | 0.35 | score | src/measure/staff/head/internal.hpp:40 | none |
| `cal.ce.measure.staff.head.internal.kHollowCoverageCheckMin` | 0.68 | ratio | src/measure/staff/head/internal.hpp:43 | comment_only |
| `cal.ce.measure.staff.head.internal.kHollowShapeAspectMax` | 2.2 | ratio | src/measure/staff/head/internal.hpp:44 | none |
| `cal.ce.measure.staff.head.internal.kHollowShapeCircularityMin` | 0.65 | ratio | src/measure/staff/head/internal.hpp:45 | none |
| `cal.ce.measure.staff.head.internal.kHollowMaxHoleAspect` | 3.0 | ratio | src/measure/staff/head/internal.hpp:47 | none |
| `cal.ce.measure.staff.head.internal.kHollowMinHoleCircularity` | 0.55 | ratio | src/measure/staff/head/internal.hpp:48 | none |
| `cal.ce.measure.staff.head.internal.kWzLineWeight` | 0.25 | ratio | src/measure/staff/head/internal.hpp:51 | none |
| `cal.ce.measure.staff.head.internal.kSolidCheckNccMin` | 0.58 | score | src/measure/staff/head/internal.hpp:54 | none |
| `cal.ce.measure.staff.head.internal.kSolidInteriorInkMin` | 0.85 | ratio | src/measure/staff/head/internal.hpp:55 | none |
| `cal.ce.measure.staff.head.internal.kHollowGeometryCheckNccMin` | 0.4 | score | src/measure/staff/head/internal.hpp:57 | none |
| `cal.ce.measure.staff.head.internal.kHollowCheckMinMeasuredAspect` | 1.2 | ratio | src/measure/staff/head/internal.hpp:58 | none |
| `cal.ce.measure.staff.head.internal.kHollowCheckMaxMeasuredAspect` | 2.6 | ratio | src/measure/staff/head/internal.hpp:59 | none |
| `cal.ce.measure.staff.head.internal.kSolidCheckRingWhiteMin` | 0.3 | ratio | src/measure/staff/head/internal.hpp:61 | none |
| `cal.ce.measure.staff.head.internal.kSolidCheckRingHorizontalWhiteMin` | 0.7 | ratio | src/measure/staff/head/internal.hpp:65 | comment_only: yuai |
| `cal.ce.measure.staff.head.internal.kWholeNoteGeometryMinCoverage` | 0.82 | ratio | src/measure/staff/head/internal.hpp:69 | comment_only |
| `cal.ce.measure.staff.head.internal.kWholeNoteGeometryMinHoleRatio` | 0.18 | ratio | src/measure/staff/head/internal.hpp:70 | none |
| `cal.ce.measure.staff.head.internal.kWholeNoteGeometryMinCircularity` | 0.65 | ratio | src/measure/staff/head/internal.hpp:71 | none |
| `cal.ce.measure.staff.head.internal.kWholeNoteGeometryMaxCentroidFraction` | 0.1 | ratio | src/measure/staff/head/internal.hpp:73 | none |
| `cal.ce.measure.staff.marks.accidental_scan.kAccidentalProposalMinCoverage` | 0.6 | ratio | src/measure/staff/marks/accidental_scan.cpp:50 | none |
| `cal.ce.measure.staff.marks.accidental_scan.kAccidentalProposalMinPrecision` | 0.65 | ratio | src/measure/staff/marks/accidental_scan.cpp:51 | none |
| `cal.ce.measure.staff.marks.accidental_scan.kAccidentalProposalMinScore` | 0.68 | score | src/measure/staff/marks/accidental_scan.cpp:52 | none |
| `cal.ce.measure.staff.marks.accidental_scan.kAccidentalVerifyMinCoverage` | 0.8 | ratio | src/measure/staff/marks/accidental_scan.cpp:56 | none |
| `cal.ce.measure.staff.marks.accidental_scan.kAccidentalVerifyMinPrecision` | 0.8 | ratio | src/measure/staff/marks/accidental_scan.cpp:57 | none |
| `cal.ce.measure.staff.marks.accidental_scan.kAccidentalVerifyMinScore` | 0.85 | score | src/measure/staff/marks/accidental_scan.cpp:58 | none |
| `cal.ce.measure.staff.marks.accidental_scan.kAccidentalVerifyMinMargin` | 0.025 | score | src/measure/staff/marks/accidental_scan.cpp:59 | none |
| `cal.ce.measure.staff.marks.accidental_scan.kAccidentalRestOutscoreMargin` | 0.02 | score | src/measure/staff/marks/accidental_scan.cpp:62 | none |
| `cal.ce.measure.staff.marks.connector_scan.kMaxCenterDyDeg` | 0.3 | deg | src/measure/staff/marks/connector_scan.cpp:27 | none |
| `cal.ce.measure.staff.marks.connector_scan.kMinChordDxDeg` | 0.2 | deg | src/measure/staff/marks/connector_scan.cpp:28 | none |
| `cal.ce.measure.staff.marks.connector_scan.kMinCenterlineHeightRatio` | 0.5 | ratio | src/measure/staff/marks/connector_scan.cpp:32 | comment_only |
| `cal.ce.measure.staff.marks.connector_scan.kMaxTrajectoryVariationRatio` | 5.0 | ratio | src/measure/staff/marks/connector_scan.cpp:35 | comment_only |
| `cal.ce.measure.staff.marks.connector_scan.kEndpointCostTieRatio` | 0.01 | ratio | src/measure/staff/marks/connector_scan.cpp:38 | none |
| `cal.ce.measure.staff.marks.dot_scan.kMinFillRatio` | 0.45 | ratio | src/measure/staff/marks/dot_scan.cpp:21 | none |
| `cal.ce.measure.staff.marks.dot_scan.kMinDotHeadSizeRatio` | 0.25 | ratio | src/measure/staff/marks/dot_scan.cpp:59 | comment_only: staff_gallery |
| `cal.ce.measure.staff.marks.mark_ink.kStemBridgeDeg` | 0.15 | deg | src/measure/staff/marks/mark_ink.cpp:16 | none |
| `cal.ce.measure.staff.marks.slide_fusion.kSameInkOverlapRatio` | 0.6 | ratio | src/measure/staff/marks/slide_fusion.cpp:23 | none |
| `cal.ce.measure.staff.marks.slide_fusion.kSameInkToleranceDeg` | 0.25 | deg | src/measure/staff/marks/slide_fusion.cpp:25 | comment_only |
| `cal.ce.measure.staff.marks.slide_fusion.kChainXEpsilonDeg` | 0.05 | deg | src/measure/staff/marks/slide_fusion.cpp:28 | none |
| `cal.ce.measure.staff.marks.slide_lines.kSlideResidualPercentileRatio` | 0.9 | ratio | src/measure/staff/marks/slide_lines.hpp:16 | comment_only |
| `cal.ce.measure.staff.marks.slide_scan.kSingleExtendDeg` | 1.0 | deg | src/measure/staff/marks/slide_scan.cpp:31 | comment_only |
| `cal.ce.measure.staff.marks.slide_scan.kPairFaceGapDeg` | 2.0 | deg | src/measure/staff/marks/slide_scan.cpp:34 | comment_only: night_dancer |
| `cal.ce.measure.staff.marks.slide_scan.kAccidentalGapDeg` | 0.5 | deg | src/measure/staff/marks/slide_scan.cpp:36 | none |
| `cal.ce.measure.staff.marks.slide_scan.kPairDuplicateOverlapRatio` | 0.6 | ratio | src/measure/staff/marks/slide_scan.cpp:38 | none |
| `cal.ce.measure.staff.rest.rest_candidates.kLineResidueMaxHeightDeg` | 0.05 | deg | src/measure/staff/rest/rest_candidates.cpp:26 | comment_only: kletka |
| `cal.ce.measure.staff.rest.rest_candidates.kLineSnap` | 0.3 | deg | src/measure/staff/rest/rest_candidates.cpp:191 | none |
| `cal.ce.measure.staff.rest.rest_decision.kMultiRestBarWidthFraction` | 0.5 | ratio | src/measure/staff/rest/rest_decision.hpp:46 | none |
| `cal.ce.measure.staff.rest.rest_decision.kMultiRestBarMaxHeightDeg` | 2.5 | deg | src/measure/staff/rest/rest_decision.hpp:47 | none |
| `cal.ce.measure.staff.rest.rest_decision.kDotNoiseMaxDeg` | 0.25 | deg | src/measure/staff/rest/rest_decision.hpp:48 | none |
| `cal.ce.measure.staff.rest.rest_decision.kTemplateOverlapBlockMin` | 0.25 | ratio | src/measure/staff/rest/rest_decision.hpp:51 | none |
| `cal.ce.measure.staff.rest.rest_decision.kRectMinWidthDeg` | 0.8 | deg | src/measure/staff/rest/rest_decision.hpp:67 | none |
| `cal.ce.measure.staff.rest.rest_decision.kRectMaxWidthDeg` | 1.6 | deg | src/measure/staff/rest/rest_decision.hpp:68 | none |
| `cal.ce.measure.staff.rest.rest_decision.kRectMinHeightDeg` | 0.18 | deg | src/measure/staff/rest/rest_decision.hpp:69 | none |
| `cal.ce.measure.staff.rest.rest_decision.kRectMaxHeightDeg` | 0.6 | deg | src/measure/staff/rest/rest_decision.hpp:70 | none |
| `cal.ce.measure.staff.rest.rest_decision.kRectMinFillRatio` | 0.82 | ratio | src/measure/staff/rest/rest_decision.hpp:71 | none |
| `cal.ce.measure.staff.rest.rest_decision.kRectMinAspectRatio` | 1.8 | ratio | src/measure/staff/rest/rest_decision.hpp:72 | none |
| `cal.ce.measure.staff.rest.rest_decision.kRectMaxAspectRatio` | 8.0 | ratio | src/measure/staff/rest/rest_decision.hpp:73 | none |
| `cal.ce.measure.staff.rest.rest_decision.kRectMinAreaDeg2` | 0.1 | deg^2 | src/measure/staff/rest/rest_decision.hpp:74 | none |
| `cal.ce.measure.staff.rest.rest_decision.kRectMaxAreaDeg2` | 0.95 | deg^2 | src/measure/staff/rest/rest_decision.hpp:75 | none |
| `cal.ce.measure.staff.rest.rest_decision.kSamePlaceCenterFraction` | 0.5 | ratio | src/measure/staff/rest/rest_decision.hpp:166 | none |
| `cal.ce.measure.staff.rest.rest_decision.kContentBoxMinWidthFraction` | 0.2 | ratio | src/measure/staff/rest/rest_decision.hpp:244 | none |
| `cal.ce.measure.staff.rest.rest_decision.kFullBarCenterToleranceFraction` | 0.1 | ratio | src/measure/staff/rest/rest_decision.hpp:245 | none |
| `cal.ce.measure.staff.rest.rest_template.kRestVerifyMinCoverage` | 0.85 | ratio | src/measure/staff/rest/rest_template.cpp:110 | comment_only |
| `cal.ce.measure.staff.rest.rest_template.kRestVerifyMinPrecisionRatio` | 0.775 | ratio | src/measure/staff/rest/rest_template.cpp:111 | none |
| `cal.ce.measure.staff.rest.rest_template.kRestVerifyMinScore` | 0.873 | score | src/measure/staff/rest/rest_template.cpp:112 | none |
| `cal.ce.measure.staff.rest.rest_template.kRestShortVerifyMinCoverage` | 0.9 | ratio | src/measure/staff/rest/rest_template.cpp:113 | none |
| `cal.ce.measure.staff.rest.rest_template.kRestShortVerifyMinPrecisionRatio` | 0.66 | ratio | src/measure/staff/rest/rest_template.cpp:114 | none |
| `cal.ce.measure.staff.rest.rest_template.kRestShortVerifyMinScore` | 0.8 | score | src/measure/staff/rest/rest_template.cpp:115 | none |
| `cal.ce.measure.staff.rest.rest_template.kRestAltVerifyMinScore` | 0.85 | score | src/measure/staff/rest/rest_template.cpp:120 | none |
| `cal.ce.measure.staff.rest.rest_template.kRestAltVerifyMinPrecision` | 0.75 | ratio | src/measure/staff/rest/rest_template.cpp:121 | none |
| `cal.ce.measure.staff.symbols.heads.kTopEdgeBandDeg` | 3.3 | deg | src/measure/staff/symbols/heads.cpp:46 | none |
| `cal.ce.measure.staff.symbols.heads.kTopEdgeAboveStaffMarginDeg` | 0.25 | deg | src/measure/staff/symbols/heads.cpp:47 | none |
| `cal.ce.measure.staff.symbols.heads.kTopEdgeMaxHeightDeg` | 0.8 | deg | src/measure/staff/symbols/heads.cpp:48 | none |
| `cal.ce.measure.staff.symbols.heads.kTopEdgeMinAspect` | 1.3 | ratio | src/measure/staff/symbols/heads.cpp:49 | none |
| `cal.ce.measure.staff.symbols.staff_symbols_extra.kHollowMinWidthDeg` | 1.05 | deg | src/measure/staff/symbols/staff_symbols_extra.cpp:22 | comment_only: staff_gallery |
| `cal.ce.measure.staff.symbols.staff_symbols_extra.kHollowMaxWidthDeg` | 2.05 | deg | src/measure/staff/symbols/staff_symbols_extra.cpp:23 | none |
| `cal.ce.measure.staff.symbols.staff_symbols_extra.kRefineMinAreaDeg2` | 0.028 | deg^2 | src/measure/staff/symbols/staff_symbols_extra.cpp:80 | comment_only |
| `cal.ce.measure.staff.symbols.stems_marks.kSlideEraseHalfWidthDeg` | 0.5 | deg | src/measure/staff/symbols/stems_marks.cpp:30 | comment_only |
| `cal.ce.measure.tab.digits.candidates.kParenMinHeightDeg` | 0.8 | deg | src/measure/tab/digits/candidates.cpp:18 | none |
| `cal.ce.measure.tab.digits.candidates.kParenMaxHeightDeg` | 1.6 | deg | src/measure/tab/digits/candidates.cpp:19 | none |
| `cal.ce.measure.tab.digits.candidates.kParenMaxWidthDeg` | 0.35 | deg | src/measure/tab/digits/candidates.cpp:20 | none |
| `cal.ce.measure.tab.digits.candidates.kParenMaxColumnInkRatio` | 0.92 | ratio | src/measure/tab/digits/candidates.cpp:22 | none |
| `cal.ce.measure.tab.digits.candidates.kBlockAspectMin` | 0.2 | ratio | src/measure/tab/digits/candidates.cpp:74 | none |
| `cal.ce.measure.tab.digits.candidates.kBlockAspectMax` | 1.6 | ratio | src/measure/tab/digits/candidates.cpp:75 | none |
| `cal.ce.measure.tab.tab_digits.kMinGraySpan` | 8 | luma8 | src/measure/tab/tab_digits.hpp:23 | none |
| `cal.ce.measure.tab.tab_glyphs.kMuteOverDigitMarginMin` | 0.1 | score | src/measure/tab/tab_glyphs.hpp:28 | comment_only |
| `cal.ce.measure.tab.tab_slides.kInkTrackHalfWidthDeg` | 0.18 | deg | src/measure/tab/tab_slides.cpp:33 | none |
| `cal.ce.measure.tab.tab_slides.kSlideContinuationMaxDeg` | 2.5 | deg | src/measure/tab/tab_slides.cpp:34 | none |
| `cal.ce.measure.tab.tab_slides.kHoughMinLengthRatio` | 0.3 | ratio | src/measure/tab/tab_slides.cpp:107 | comment_only: old_man_and_sea |
| `cal.ce.measure.tab.tab_slides.kMinHoughVotes` | 8 | count | src/measure/tab/tab_slides.cpp:108 | none |

#### 6.1 purify（80 条）

| rule_id | default | unit | source | evidence |
|---|---|---|---|---|
| `cal.ce.purify.config.kPMinDeskewDeg` | 2.0 | deg | src/purify/config.cpp:16 | none |
| `cal.ce.purify.crop.content_box.kEdgeBandInkFraction` | 0.5 | ratio | src/purify/crop/content_box.cpp:16 | none |
| `cal.ce.purify.crop.content_box.kContentInkFraction` | 0.002 | ratio | src/purify/crop/content_box.cpp:18 | none |
| `cal.ce.purify.crop.content_box.kMinGlobalInkFraction` | 0.0005 | ratio | src/purify/crop/content_box.cpp:20 | none |
| `cal.ce.purify.crop.row_ownership.kTouchBandDeg` | 0.45 | deg | src/purify/crop/row_ownership.cpp:18 | none |
| `cal.ce.purify.crop.row_ownership.kNearSideDeg` | 0.8 | deg | src/purify/crop/row_ownership.cpp:19 | none |
| `cal.ce.purify.crop.row_ownership.kLedgerResidualDeg` | 0.16 | deg | src/purify/crop/row_ownership.cpp:20 | none |
| `cal.ce.purify.crop.row_ownership.kLedgerMaxSpaces` | 6 | count | src/purify/crop/row_ownership.cpp:21 | none |
| `cal.ce.purify.crop.row_ownership.kLineBandDeg` | 0.16 | deg | src/purify/crop/row_ownership.cpp:22 | none |
| `cal.ce.purify.crop.row_ownership.kMinComponentArea` | 3 | count | src/purify/crop/row_ownership.cpp:23 | none |
| `cal.ce.purify.deskew.estimate.kMinInkFraction` | 0.0005 | ratio | src/purify/deskew/estimate.cpp:19 | none |
| `cal.ce.purify.deskew.estimate.kMaxInkFraction` | 0.6 | ratio | src/purify/deskew/estimate.cpp:20 | none |
| `cal.ce.purify.deskew.estimate.kMinScoreGain` | 0.02 | ratio | src/purify/deskew/estimate.cpp:22 | none |
| `cal.ce.purify.mask.ui.kDarkGray` | 70.0 | luma8 | src/purify/mask/ui.cpp:17 | none |
| `cal.ce.purify.mask.ui.kDarkRowFraction` | 0.9 | ratio | src/purify/mask/ui.cpp:18 | none |
| `cal.ce.purify.mask.ui.kUniformStd` | 8.0 | luma8 | src/purify/mask/ui.cpp:19 | none |
| `cal.ce.purify.mask.ui.kUniformDarkMean` | 170.0 | luma8 | src/purify/mask/ui.cpp:20 | none |
| `cal.ce.purify.mask.ui.kColoredSpread` | 30.0 | chroma8 | src/purify/mask/ui.cpp:21 | none |
| `cal.ce.purify.mask.ui.kColoredMean` | 220.0 | luma8 | src/purify/mask/ui.cpp:22 | none |
| `cal.ce.purify.mask.ui.kEdgeBandFraction` | 0.2 | ratio | src/purify/mask/ui.cpp:23 | none |
| `cal.ce.purify.mask.ui.kEdgeDarkFraction` | 0.55 | ratio | src/purify/mask/ui.cpp:24 | none |
| `cal.ce.purify.mask.ui.kEdgeDarkMean` | 130.0 | luma8 | src/purify/mask/ui.cpp:25 | none |
| `cal.ce.purify.mask.ui.kScrollbarEdgeFraction` | 0.06 | ratio | src/purify/mask/ui.cpp:26 | none |
| `cal.ce.purify.mask.ui.kScrollbarStd` | 15.0 | luma8 | src/purify/mask/ui.cpp:27 | none |
| `cal.ce.purify.mask.ui.kScrollbarColorDelta` | 25.0 | chroma8 | src/purify/mask/ui.cpp:28 | none |
| `cal.ce.purify.mask.ui.kMinBandFraction` | 0.004 | ratio | src/purify/mask/ui.cpp:29 | none |
| `cal.ce.purify.mask.ui.kOvermaskGuard` | 0.85 | ratio | src/purify/mask/ui.cpp:30 | none |
| `cal.ce.purify.p_flow.kGeometryThresholds` | [150, 170, 190, 205, 215] | luma8 | src/purify/p_flow.cpp:28 | none |
| `cal.ce.purify.stitch.match.kBlankVariance` | 4.0 | luma8^2 | src/purify/stitch/match.cpp:14 | none |
| `cal.ce.purify.stitch.order.kMinReorderGain` | 0.05 | score | src/purify/stitch/order.cpp:21 | none |
| `cal.ce.purify.stitch.order.kDuplicateOverlap` | 0.98 | ratio | src/purify/stitch/order.cpp:23 | none |
| `cal.ce.purify.stitch.order.kDuplicateCandidate` | 0.95 | ratio | src/purify/stitch/order.cpp:24 | none |
| `cal.ce.purify.stitch.order.kDuplicateScore` | 0.85 | score | src/purify/stitch/order.cpp:25 | none |
| `cal.ce.purify.stitch.overlap.kMinStitchScore` | 0.75 | score | src/purify/stitch/overlap.hpp:18 | none |
| `cal.ce.purify.stitch.row.row_fragments.kMinNumberRowInkRate` | 0.002 | ratio | src/purify/stitch/row/row_fragments.cpp:46 | none |
| `cal.ce.purify.stitch.row.row_geometry.kPartialBarlineMinMatch` | 0.05 | score | src/purify/stitch/row/row_geometry.cpp:14 | none |
| `cal.ce.purify.stitch.row.row_geometry.kPartialSpacingToleranceDeg` | 0.15 | deg | src/purify/stitch/row/row_geometry.cpp:16 | none |
| `cal.ce.purify.stitch.row.row_geometry.kPartialMaxGapDeg` | 8.0 | deg | src/purify/stitch/row/row_geometry.cpp:17 | none |
| `cal.ce.purify.stitch.row.row_geometry.kPartialMinHeightRatio` | 0.7 | ratio | src/purify/stitch/row/row_geometry.cpp:18 | none |
| `cal.ce.purify.stitch.row.row_geometry.kPartialMaxHeightRatio` | 2.0 | ratio | src/purify/stitch/row/row_geometry.cpp:19 | none |
| `cal.ce.purify.stitch.row.row_model.kRowDupClippedContentNcc` | 0.93 | score | src/purify/stitch/row/row_model.hpp:30 | none |
| `cal.ce.purify.stitch.row.row_residual.kMinCandidateScore` | 0.32 | score | src/purify/stitch/row/row_residual.cpp:176 | none |
| `cal.ce.purify.stitch.system.band.kBandPadTopSpacings` | 3.5 | deg | src/purify/stitch/system/band.cpp:31 | none |
| `cal.ce.purify.stitch.system.band.kBandPadBottomSpacings` | 1.5 | deg | src/purify/stitch/system/band.cpp:32 | none |
| `cal.ce.purify.stitch.system.band.kBandPadMinSpacings` | 0.5 | deg | src/purify/stitch/system/band.cpp:33 | none |
| `cal.ce.purify.stitch.system.band.kPageBandGapSpacings` | 4.0 | deg | src/purify/stitch/system/band.cpp:36 | none |
| `cal.ce.purify.stitch.system.merge.kMergeMinConfidence` | 0.8 | score | src/purify/stitch/system/merge.cpp:26 | none |
| `cal.ce.purify.stitch.system.merge.kStripMaxFraction` | 0.35 | ratio | src/purify/stitch/system/merge.cpp:29 | none |
| `cal.ce.purify.stitch.system.merge.kMergeMinHeightRatio` | 0.9 | ratio | src/purify/stitch/system/merge.cpp:30 | none |
| `cal.ce.purify.stitch.system.merge.kMergeMaxHeightRatio` | 1.9 | ratio | src/purify/stitch/system/merge.cpp:31 | none |
| `cal.ce.purify.stitch.system.merge.kMergeDegTolerance` | 1.0 | ratio | src/purify/stitch/system/merge.cpp:32 | none |
| `cal.ce.purify.stitch.system.merge.kMergeGridMinConfidence` | 0.8 | score | src/purify/stitch/system/merge.cpp:33 | none |
| `cal.ce.purify.stitch.system.merge.kMergePixelFloor` | 0.6 | score | src/purify/stitch/system/merge.cpp:34 | none |
| `cal.ce.purify.stitch.system.merge.kMergeNccWeight` | 0.25 | ratio | src/purify/stitch/system/merge.cpp:35 | none |
| `cal.ce.purify.stitch.system.seam_dedupe.kRowDupMaxDegDelta` | 1.0 | deg | src/purify/stitch/system/seam_dedupe.cpp:16 | none |
| `cal.ce.purify.stitch.system.seam_dedupe.kRowDupMinHeightRatio` | 0.85 | ratio | src/purify/stitch/system/seam_dedupe.cpp:17 | none |
| `cal.ce.purify.stitch.system.seam_dedupe.kRowDupMaxHeightRatio` | 1.2 | ratio | src/purify/stitch/system/seam_dedupe.cpp:18 | none |
| `cal.ce.purify.stitch.system.seam_dedupe.kRowDupContentWithoutNumberNcc` | 0.93 | score | src/purify/stitch/system/seam_dedupe.cpp:20 | none |
| `cal.ce.purify.stitch.system.seam_dedupe.kRowDupClippedContentNcc` | 0.95 | score | src/purify/stitch/system/seam_dedupe.cpp:22 | none |
| `cal.ce.purify.stitch.system.seam_dedupe.kRowDupClippedNumberNcc` | 0.88 | score | src/purify/stitch/system/seam_dedupe.cpp:23 | none |
| `cal.ce.purify.stitch.system.seam_projection.kDarkThreshold` | 170.0 | luma8 | src/purify/stitch/system/seam_projection.cpp:16 | none |
| `cal.ce.purify.stitch.system.seam_projection.kLinePixelFraction` | 0.35 | ratio | src/purify/stitch/system/seam_projection.cpp:17 | none |
| `cal.ce.purify.stitch.system.seam_projection.kContentInkCut` | 210 | luma8 | src/purify/stitch/system/seam_projection.cpp:19 | none |
| `cal.ce.purify.stitch.system.seam_projection.kContentBlankRun` | 6 | count | src/purify/stitch/system/seam_projection.cpp:21 | none |
| `cal.ce.purify.stitch.system_internal.kRowDupContentNcc` | 0.9 | score | src/purify/stitch/system_internal.hpp:22 | none |
| `cal.ce.purify.stitch.system_internal.kRowDupNumberNcc` | 0.82 | score | src/purify/stitch/system_internal.hpp:23 | none |
| `cal.ce.purify.system.detect.kMinRowFraction` | 0.25 | ratio | src/purify/system/detect.cpp:190 | none |
| `cal.ce.purify.system.detect.kRelativeRowFraction` | 0.75 | ratio | src/purify/system/detect.cpp:191 | none |
| `cal.ce.purify.system.detect.kMinResidualRows` | 40 | count | src/purify/system/detect.cpp:192 | none |
| `cal.ce.purify.system.detect.band_spacing.kSpacingGapToleranceRatio` | 0.05 | ratio | src/purify/system/detect/band_spacing.cpp:51 | measured |
| `cal.ce.purify.system.detect.internal.kDarkThreshold` | 170.0 | luma8 | src/purify/system/detect/internal.hpp:20 | none |
| `cal.ce.purify.video.frame_cleanup.kMinChroma` | 8 | chroma8 | src/purify/video/frame_cleanup.cpp:27 | none |
| `cal.ce.purify.video.frame_cleanup.kMinBright` | 120 | luma8 | src/purify/video/frame_cleanup.cpp:28 | none |
| `cal.ce.purify.video.frame_cleanup.kStrongChroma` | 60 | chroma8 | src/purify/video/frame_cleanup.cpp:29 | none |
| `cal.ce.purify.video.frame_cleanup.kMinNoiseSamplePixels` | 4096 | count | src/purify/video/frame_cleanup.cpp:34 | comment_only: hanabi |
| `cal.ce.purify.video.frame_cleanup.kSolidRunMinPageFraction` | 0.1 | ratio | src/purify/video/frame_cleanup.cpp:289 | measured |
| `cal.ce.purify.video.music_roi.kLineRowFraction` | 0.15 | ratio | src/purify/video/music_roi.cpp:74 | comment_only: hanabi |
| `cal.ce.purify.warnings.kSkewSearchDeg` | 15.0 | deg | src/purify/warnings.hpp:14 | none |
| `cal.ce.purify.warnings.kFallbackSkewThresholds` | [215, 205, 190, 170, 150] | luma8 | src/purify/warnings.hpp:17 | none |
| `cal.ce.purify.warnings.kScrollSplitOverlap` | 0.2 | ratio | src/purify/warnings.hpp:19 | none |

#### 6.1 skeleton（35 条）

| rule_id | default | unit | source | evidence |
|---|---|---|---|---|
| `cal.ce.skeleton.api.finalize.kKnownGlyphMinConfidence` | 0.5 | score | src/skeleton/api/finalize.cpp:89 | none |
| `cal.ce.skeleton.api.measure_cell.kMaxInkExtendDeg` | 12.0 | deg | src/skeleton/api/measure_cell.cpp:280 | none |
| `cal.ce.skeleton.api.ui_barline.kUiBarlineMaxWidthDeg` | 3.0 | deg | src/skeleton/api/ui_barline.cpp:23 | comment_only: da_shi |
| `cal.ce.skeleton.api.ui_barline.kUiBarlineColoredRatio` | 0.5 | ratio | src/skeleton/api/ui_barline.cpp:24 | none |
| `cal.ce.skeleton.api.ui_barline.kUiBarlineMaxGlyphRatio` | 0.01 | ratio | src/skeleton/api/ui_barline.cpp:25 | none |
| `cal.ce.skeleton.api.ui_barline.kUiBarlineChromaMin` | 60 | chroma8 | src/skeleton/api/ui_barline.cpp:26 | none |
| `cal.ce.skeleton.api.ui_barline.kUiBarlineLuminanceMax` | 170 | luma8 | src/skeleton/api/ui_barline.cpp:27 | none |
| `cal.ce.skeleton.api.ui_barline.kUiBarlineGlyphChromaMax` | 40 | chroma8 | src/skeleton/api/ui_barline.cpp:28 | none |
| `cal.ce.skeleton.api.ui_barline.kUiBarlineGlyphLuminanceMax` | 110 | luma8 | src/skeleton/api/ui_barline.cpp:29 | none |
| `cal.ce.skeleton.api.ui_barline.kUiMaskPageCoverageMin` | 0.0002 | ratio | src/skeleton/api/ui_barline.cpp:116 | none |
| `cal.ce.skeleton.api.ui_barline.kUiMaskBoundaryMin` | 0.2 | ratio | src/skeleton/api/ui_barline.cpp:117 | none |
| `cal.ce.skeleton.api.ui_barline.kUiMaskBoxCoverageMin` | 0.01 | ratio | src/skeleton/api/ui_barline.cpp:118 | none |
| `cal.ce.skeleton.crop.kDetachedLineMinRunRatio` | 0.5 | ratio | src/skeleton/crop.cpp:17 | comment_only |
| `cal.ce.skeleton.crop.kLedgerMaxGapDeg` | 6.0 | deg | src/skeleton/crop.cpp:163 | none |
| `cal.ce.skeleton.crop.kLedgerPadDeg` | 1.0 | deg | src/skeleton/crop.cpp:164 | none |
| `cal.ce.skeleton.crop.kLedgerMinWidthDeg` | 1.15 | deg | src/skeleton/crop.cpp:165 | none |
| `cal.ce.skeleton.crop.kLedgerMaxWidthDeg` | 3.0 | deg | src/skeleton/crop.cpp:166 | none |
| `cal.ce.skeleton.crop.kLedgerMaxThicknessDeg` | 0.2 | deg | src/skeleton/crop.cpp:167 | none |
| `cal.ce.skeleton.measure_split.kBarlineStrokeMinWidthDeg` | 0.15 | deg | src/skeleton/measure_split.cpp:23 | comment_only: staff_gallery |
| `cal.ce.skeleton.measure_split.kBarlineStrokeMaxWidthDeg` | 0.21 | deg | src/skeleton/measure_split.cpp:24 | none |
| `cal.ce.skeleton.measure_split.kMaxArmDeg` | 0.6 | deg | src/skeleton/measure_split.cpp:169 | none |
| `cal.ce.skeleton.measure_split.kNeighborRowsDeg` | 2.0 | deg | src/skeleton/measure_split.cpp:170 | none |
| `cal.ce.skeleton.measure_split.kAboveStaffMinArmDeg` | 1.5 | deg | src/skeleton/measure_split.cpp:174 | comment_only: staff_gallery |
| `cal.ce.skeleton.meta.measure_signatures.kSignatureWindowDeg` | 6.0 | deg | src/skeleton/meta/measure_signatures.cpp:25 | none |
| `cal.ce.skeleton.system.printed.count_bar.kBarMinThicknessLineMultiple` | 3.0 | ratio | src/skeleton/system/printed/count_bar.cpp:87 | comment_only |
| `cal.ce.skeleton.system.printed.count_bar.kBarMinThicknessFloorDeg` | 0.15 | deg | src/skeleton/system/printed/count_bar.cpp:88 | none |
| `cal.ce.skeleton.system.printed.count_bar.kBarMinThicknessCapDeg` | 0.5 | deg | src/skeleton/system/printed/count_bar.cpp:89 | none |
| `cal.ce.skeleton.system.printed.count_bar.kLongBarMinRatio` | 0.45 | ratio | src/skeleton/system/printed/count_bar.cpp:94 | comment_only: hanabi |
| `cal.ce.skeleton.system.printed.count_bar.kUnambiguousBarThicknessDeg` | 0.6 | deg | src/skeleton/system/printed/count_bar.cpp:199 | comment_only |
| `cal.ce.skeleton.system.printed.glyph_split.kSplitMinScore` | 0.6 | score | src/skeleton/system/printed/glyph_split.cpp:15 | none |
| `cal.ce.skeleton.system.printed.glyph_split.kSplitMinMargin` | 0.1 | score | src/skeleton/system/printed/glyph_split.cpp:19 | comment_only |
| `cal.ce.skeleton.system.printed.glyph_split.kSplitMinHeightRatio` | 0.7 | ratio | src/skeleton/system/printed/glyph_split.cpp:20 | none |
| `cal.ce.skeleton.system.printed.glyph_split.kSplitMinAspect` | 0.12 | ratio | src/skeleton/system/printed/glyph_split.cpp:21 | none |
| `cal.ce.skeleton.system.printed.glyph_split.kSplitMaxAspect` | 1.0 | ratio | src/skeleton/system/printed/glyph_split.cpp:22 | none |
| `cal.ce.skeleton.system.printed.glyph_window.kRecoverAreaRatio` | 16.0 | ratio | src/skeleton/system/printed/glyph_window.cpp:20 | none |

### 6.2 豁免（110 条）

豁免由脚本内显式名字表分类；`reason` 逐条记录（未登记为阈值候选，不参与阈值校验）。

#### 6.2.1 format_invariant（43 条）

| rule_id | value | source | reason |
|---|---|---|---|
| `cal.ex.api.skeleton.kStaffLineCount` | `5` | include/aiaomr/skeleton/api.hpp:346 | 五线谱固定 5 条谱线（格式不变量） |
| `cal.ex.assemble.layout.rhythm_events.kDefaultTimeBeats` | `4` | src/assemble/layout/rhythm_events.cpp:19 | 默认拍号 4/4 的分子（格式默认） |
| `cal.ex.assemble.layout.rhythm_events.kDefaultTimeBeatType` | `4` | src/assemble/layout/rhythm_events.cpp:20 | 默认拍号 4/4 的分母（格式默认） |
| `cal.ex.assemble.layout.ticks.kTicksPerQuarter` | `960` | src/assemble/layout/ticks.hpp:11 | 内部 measure truth 每四分音符 960 ticks（固定分辨率，非校准阈值） |
| `cal.ex.cli.core.events.kExitCodeOk` | `0` | src/cli/core/events.hpp:15 | CLI 退出码契约 |
| `cal.ex.cli.core.events.kExitCodeRuntime` | `1` | src/cli/core/events.hpp:16 | CLI 退出码契约 |
| `cal.ex.cli.core.events.kExitCodeWriteOrTool` | `2` | src/cli/core/events.hpp:17 | CLI 退出码契约 |
| `cal.ex.cli.core.events.kExitCodeBadArguments` | `3` | src/cli/core/events.hpp:18 | CLI 退出码契约 |
| `cal.ex.cli.core.events.kEventSchemaVersion` | `1` | src/cli/core/events.hpp:26 | 事件 schema 版本契约 |
| `cal.ex.measure.internal.image.kNeighborX` | `{-1, 0, 1, -1, 1, -1, 0, 1}` | src/measure/internal/image.cpp:62 | 8 邻域 x 偏移表（算法定义） |
| `cal.ex.measure.internal.image.kNeighborY` | `{-1, -1, -1, 0, 0, 1, 1, 1}` | src/measure/internal/image.cpp:63 | 8 邻域 y 偏移表（算法定义） |
| `cal.ex.measure.staff.rest.rests.kStaffLineCount` | `5` | src/measure/staff/rest/rests.cpp:28 | 五线谱固定 5 条谱线（格式不变量） |
| `cal.ex.measure.staff.symbols.stem_scan.kPi` | `3.14159265358979323846` | src/measure/staff/symbols/stem_scan.cpp:19 | 圆周率常量（数学常量） |
| `cal.ex.measure.tab.digits.blocks.kMaxGlyphsPerBlock` | `2` | src/measure/tab/digits/blocks.cpp:18 | TAB 数字块最多 2 字形（记谱表示上限） |
| `cal.ex.measure.tab.tab_glyphs.kCanonicalWidth` | `16` | src/measure/tab/tab_glyphs.cpp:33 | 字形归一化画布 16×24（表示格式） |
| `cal.ex.measure.tab.tab_glyphs.kCanonicalHeight` | `24` | src/measure/tab/tab_glyphs.cpp:34 | 字形归一化画布 16×24（表示格式） |
| `cal.ex.measure.tab.tab_glyphs.kSoftLevels` | `63.0` | src/measure/tab/tab_glyphs.cpp:36 | 软模板 6-bit 量化满量程 63（表示格式） |
| `cal.ex.measure.tab.tab_glyphs.kGlyphCanvasWidth` | `16` | src/measure/tab/tab_glyphs.hpp:4 | TAB 字形画布 16×24（表示格式） |
| `cal.ex.measure.tab.tab_glyphs.kGlyphCanvasHeight` | `24` | src/measure/tab/tab_glyphs.hpp:5 | TAB 字形画布 16×24（表示格式） |
| `cal.ex.measure.tab.tab_glyphs.kGlyphClassCount` | `11` | src/measure/tab/tab_glyphs.hpp:24 | TAB 字形类别数 11（表示格式） |
| `cal.ex.measure.tab.tab_glyphs.kMuteLabel` | `10` | src/measure/tab/tab_glyphs.hpp:25 | TAB 闷音标签 10（表示格式） |
| `cal.ex.purify.internal.system_band.kStaffLineCount` | `5` | src/purify/internal/system_band.hpp:15 | 五线谱固定 5 条谱线（格式不变量） |
| `cal.ex.purify.internal.system_band.kCompleteTabStrings` | `4` | src/purify/internal/system_band.hpp:16 | 完整 TAB 行 4 弦（格式不变量） |
| `cal.ex.purify.internal.system_band.kMinStaffLines` | `kStaffLineCount - 2` | src/purify/internal/system_band.hpp:17 | 最小可识别 staff 线数 = 5−2（格式派生，非校准阈值） |
| `cal.ex.purify.internal.system_band.kMinTabLines` | `kCompleteTabStrings - 1` | src/purify/internal/system_band.hpp:18 | 最小可识别 TAB 弦数 = 4−1（格式派生，非校准阈值） |
| `cal.ex.purify.internal.system_band.kMaxMissingStaffLines` | `kStaffLineCount - kMinStaffLines` | src/purify/internal/system_band.hpp:19 | 缺失带最多 2 根 staff 线 = 5−3（格式派生，非校准阈值） |
| `cal.ex.purify.internal.system_band.kMaxSingleStaffBlockLines` | `kStaffLineCount + 1` | src/purify/internal/system_band.hpp:23 | 单 staff 块行数上限 = kStaffLineCount + 1（格式派生容差，非校准阈值） |
| `cal.ex.purify.stitch.row.row_model.kRowCompleteStaffLines` | `5` | src/purify/stitch/row/row_model.hpp:26 | 行配对假设的 staff 线数 5（格式不变量） |
| `cal.ex.purify.stitch.row.row_model.kRowMinTabLines` | `3` | src/purify/stitch/row/row_model.hpp:27 | 行配对假设的 TAB 最少 3 弦（格式不变量） |
| `cal.ex.purify.stitch.system.merge.kCompleteStaffLines` | `5` | src/purify/stitch/system/merge.cpp:28 | 完整 staff 行 5 线（格式不变量） |
| `cal.ex.purify.system.layout.kTabLineGapToDeg` | `1.5` | src/purify/system/layout.cpp:19 | TAB 弦距→staff 线距的固定换算系数 1.5（格式关系，非校准阈值） |
| `cal.ex.purify.system.layout.kDegRoundScale` | `10.0` | src/purify/system/layout.cpp:20 | deg 保留 1 位小数的量化尺度 10（输出精度，非判定阈值） |
| `cal.ex.skeleton.internal.barline_evidence.kRepeatDotRows` | `{1.5, 2.5}` | src/skeleton/internal/barline_evidence.cpp:12 | 反复圆点所在行位 {1.5, 2.5}deg（记谱格式） |
| `cal.ex.skeleton.system.common.kWidth` | `16` | src/skeleton/system/common.hpp:134 | 16×24 字形画布宽（表示格式） |
| `cal.ex.skeleton.system.common.kHeight` | `24` | src/skeleton/system/common.hpp:135 | 16×24 字形画布高（表示格式） |
| `cal.ex.skeleton.system.printed.chain.kCanvasWidth` | `16` | src/skeleton/system/printed/chain.hpp:34 | 印刷号画布 16×24（表示格式） |
| `cal.ex.skeleton.system.printed.chain.kCanvasHeight` | `24` | src/skeleton/system/printed/chain.hpp:35 | 印刷号画布 16×24（表示格式） |
| `cal.ex.skeleton.system.printed.chain.kCanvasPixels` | `kCanvasWidth * kCanvasHeight` | src/skeleton/system/printed/chain.hpp:36 | 字形画布像素数 = 宽×高（表示格式） |
| `cal.ex.skeleton.system.printed.chain.kPrintedMaxDigits` | `4` | src/skeleton/system/printed/chain.hpp:40 | 印刷小节号最多 4 位（格式限制） |
| `cal.ex.skeleton.system.printed.chain.kCountMaxDigits` | `2` | src/skeleton/system/printed/chain.hpp:41 | 多小节休止计数最多 2 位（格式限制） |
| `cal.ex.skeleton.system.printed.glyph.kTemplateBlurSigma` | `0.8` | src/skeleton/system/printed/glyph.cpp:31 | 字形模板归一化固定高斯 σ=0.8（模板表示参数，不参与样本判定） |
| `cal.ex.writers.musicxml.kDefaultVoiceStride` | `4` | src/writers/musicxml.cpp:37 | MusicXML 每 staff 预留的 voice 编号步长 4（格式布局常量） |
| `cal.ex.writers.musicxml_plan.kDivisions` | `960` | src/writers/musicxml_plan.hpp:17 | MusicXML divisions=960（每四分音符 tick 数；格式常量） |

#### 6.2.2 operational_limit（55 条）

| rule_id | value | source | reason |
|---|---|---|---|
| `cal.ex.cli.review.review_internal.kReviewPageHeightRatio` | `1.5` | src/cli/review/review_internal.hpp:54 | review 输出页高比例（输出布局，不参与判定） |
| `cal.ex.common.review.canvas.kAabbPad` | `2` | src/common/review/canvas.cpp:14 | review 画布 AABB ROI 外扩 2px（输出布局/抗锯齿 padding，不参与判定） |
| `cal.ex.common.review.canvas.kLabelPadX` | `3` | src/common/review/canvas.cpp:17 | review 标签背景水平内边距 3px（输出布局，不参与判定） |
| `cal.ex.common.review.canvas.kLabelPadY` | `2` | src/common/review/canvas.cpp:18 | review 标签背景垂直内边距 2px（输出布局，不参与判定） |
| `cal.ex.common.review.canvas.kLabelUnderline` | `2` | src/common/review/canvas.cpp:19 | review 标签底边对象色下划线厚度 2px（输出布局，不参与判定） |
| `cal.ex.common.review.canvas.kLabelMinGap` | `4` | src/common/review/canvas.cpp:20 | review 标签与 bbox 的最小间距 4px（输出布局，不参与判定） |
| `cal.ex.common.review.canvas.kLabelThickness` | `1` | src/common/review/canvas.cpp:21 | review 标签文字线宽 1（输出布局，不参与判定） |
| `cal.ex.common.review.canvas.kLabelScaleFactor` | `0.9` | src/common/review/canvas.cpp:22 | review 标签字号相对页面短边尺度的 0.9 系数（输出布局，不参与判定） |
| `cal.ex.measure.audit.internal.kSoftLineBandPx` | `2.0` | src/measure/audit/internal.hpp:23 | audit 软带半径 2px（仅残差审计降权，非判定阈值） |
| `cal.ex.measure.staff.head.scan.kMaxCoarsePeaks` | `64` | src/measure/staff/head/scan.cpp:130 | 符头粗筛候选峰值上限（性能限制） |
| `cal.ex.measure.staff.head.verify.kShift` | `2` | src/measure/staff/head/verify.cpp:105 | WZNCC 局部对齐搜索半径 ±2px（模板匹配机械搜索窗） |
| `cal.ex.purify.config.kPBudgetPx` | `8192` | src/purify/config.cpp:17 | P 页输入尺寸预算（降采样/内存保护） |
| `cal.ex.purify.config.kVSBudgetPx` | `5120` | src/purify/config.cpp:18 | V/S 页输入尺寸预算（降采样/内存保护） |
| `cal.ex.purify.crop.content_box.kAnalysisMaxSide` | `2048` | src/purify/crop/content_box.cpp:14 | 分析用降采样长边上限（性能限制） |
| `cal.ex.purify.deskew.estimate.kAnalysisMaxSide` | `1600` | src/purify/deskew/estimate.cpp:17 | 分析用降采样长边上限（性能限制） |
| `cal.ex.purify.deskew.estimate.kCoarseStep` | `0.25` | src/purify/deskew/estimate.cpp:23 | deskew 粗搜索步长（搜索参数，非判定阈值） |
| `cal.ex.purify.deskew.estimate.kMidStep` | `0.05` | src/purify/deskew/estimate.cpp:24 | deskew 中搜索步长（搜索参数，非判定阈值） |
| `cal.ex.purify.deskew.estimate.kFineStep` | `0.01` | src/purify/deskew/estimate.cpp:25 | deskew 细搜索步长（搜索参数，非判定阈值） |
| `cal.ex.purify.evidence.dump.kMaxMaskRegions` | `24` | src/purify/evidence/dump.cpp:18 | evidence dump mask 区域上限（输出限制） |
| `cal.ex.purify.evidence.dump.kFrameLabelX` | `4` | src/purify/evidence/dump.cpp:19 | evidence dump 帧标签布局 |
| `cal.ex.purify.evidence.dump.kFrameLabelY` | `48` | src/purify/evidence/dump.cpp:20 | evidence dump 帧标签布局 |
| `cal.ex.purify.evidence.dump.kFrameLabelWidth` | `48` | src/purify/evidence/dump.cpp:21 | evidence dump 帧标签布局 |
| `cal.ex.purify.evidence.dump.kFrameLabelHeight` | `32` | src/purify/evidence/dump.cpp:22 | evidence dump 帧标签布局 |
| `cal.ex.purify.evidence.dump.kMaxSourceIdLabel` | `60` | src/purify/evidence/dump.cpp:23 | evidence dump 标签长度上限（输出限制） |
| `cal.ex.purify.evidence.dump.kRowLineThickness` | `1` | src/purify/evidence/dump.cpp:29 | evidence dump 行线宽（输出布局） |
| `cal.ex.purify.mask.ui.kAnalysisMaxSide` | `1536` | src/purify/mask/ui.cpp:16 | 分析用降采样长边上限（性能限制） |
| `cal.ex.purify.p_flow.kMinMeasurableStaffSpacingPx` | `5.0` | src/purify/p_flow.cpp:25 | 可测性 guard：线距过小直接 abort，非音符判定 |
| `cal.ex.purify.stitch.match.kSampleWidth` | `384` | src/purify/stitch/match.cpp:13 | 拼接匹配采样宽（采样/性能） |
| `cal.ex.purify.stitch.match.kMaxRefineRows` | `3` | src/purify/stitch/match.cpp:16 | 拼接精修半径（搜索范围） |
| `cal.ex.purify.stitch.order.kOrderSampleWidth` | `96` | src/purify/stitch/order.cpp:16 | 页序比较采样宽（采样/性能） |
| `cal.ex.purify.stitch.order.kFullMatrixLimit` | `16` | src/purify/stitch/order.cpp:18 | 页序全矩阵比较的页数上限（性能限制） |
| `cal.ex.purify.stitch.order.kOrderWindow` | `8` | src/purify/stitch/order.cpp:19 | 页序邻域窗口（性能限制） |
| `cal.ex.purify.stitch.row.row_pairing.kMaxVerifyCandidates` | `4` | src/purify/stitch/row/row_pairing.cpp:83 | 页序校验候选数上限（性能限制） |
| `cal.ex.purify.stitch.row.row_residual.kMaxGraphDistance` | `2` | src/purify/stitch/row/row_residual.cpp:175 | overlap graph 搜索距离上限（搜索参数） |
| `cal.ex.purify.stitch.system.seam_dedupe.kRowSampleCols` | `160` | src/purify/stitch/system/seam_dedupe.cpp:29 | 行去重采样列数（采样/性能） |
| `cal.ex.purify.stitch.system.seam_dedupe.kSegmentRows` | `24` | src/purify/stitch/system/seam_dedupe.cpp:327 | 行去重分段行数（采样/性能） |
| `cal.ex.purify.stitch.system.seam_dedupe.kMaxRowShift` | `6` | src/purify/stitch/system/seam_dedupe.cpp:328 | 去重行移搜索上限（搜索范围） |
| `cal.ex.purify.stitch.system.seam_dedupe.kNumberStripRows` | `36` | src/purify/stitch/system/seam_dedupe.cpp:421 | 号条采样行数（采样/性能） |
| `cal.ex.purify.stitch.system.seam_dedupe.kMaxRowShift.occ2` | `6` | src/purify/stitch/system/seam_dedupe.cpp:464 | 去重行移搜索上限（搜索范围） |
| `cal.ex.purify.stitch.system_seam.kMaxOverlapBands` | `3` | src/purify/stitch/system_seam.cpp:17 | 拼接重叠带上限（性能限制） |
| `cal.ex.purify.system.apply.kPageLabelWidth` | `3` | src/purify/system/apply.cpp:24 | 页标签编号宽度（输出布局） |
| `cal.ex.purify.system.strip.kSystemFrameContextDeg` | `3.0` | src/purify/system/strip.cpp:18 | 系统条为 skeleton 读取 header/局部上下文保留的 3deg 余量（非判定阈值） |
| `cal.ex.purify.warnings.kMinPageSidePx` | `8` | src/purify/warnings.hpp:21 | 输入页边长合法性下限（流程保护，不是检测阈值） |
| `cal.ex.recognition.classify.prompt.prompt.kSuffixMaxChars` | `500` | src/recognition/classify/prompt/prompt.hpp:20 | 识别请求后缀字符上限（运行限制） |
| `cal.ex.recognition.classify.request_builder.kMaxTokens` | `300` | src/recognition/classify/request_builder.cpp:10 | 识别请求 max tokens（运行限制） |
| `cal.ex.recognition.classify.thumbnail.kLowResolutionPixels` | `350000` | src/recognition/classify/thumbnail.hpp:15 | 低分辨率缩略图判定像素数（运行限制） |
| `cal.ex.recognition.layout.rows.kMaxRows` | `8` | src/recognition/layout/rows.hpp:12 | recognition 行布局上限（输入契约） |
| `cal.ex.skeleton.api.measure_cell.kMaxCropPx` | `6144` | src/skeleton/api/measure_cell.cpp:16 | 裁片尺寸上限（保护限制） |
| `cal.ex.skeleton.system.preprocess.kFlattenTilePx` | `64` | src/skeleton/system/preprocess.cpp:18 | 预平铺 tile 尺寸（性能参数） |
| `cal.ex.skeleton.system.preprocess.kFlattenMinSpread` | `8` | src/skeleton/system/preprocess.cpp:19 | 预平铺最小灰度跨度（性能/保护参数） |
| `cal.ex.skeleton.system.preprocess.kFlattenTargetPaper` | `250` | src/skeleton/system/preprocess.cpp:21 | 预平铺目标纸白灰度（性能参数） |
| `cal.ex.skeleton.system.preprocess.kFlattenMinPaper` | `180` | src/skeleton/system/preprocess.cpp:22 | 预平铺纸白灰度下限（性能参数） |
| `cal.ex.skeleton.system.printed.chain_check.kMaxBackfilledCount` | `99` | src/skeleton/system/printed/chain_check.cpp:53 | 印刷号回填数量上限（保护限制） |
| `cal.ex.skeleton.system.printed.count_bar.kSamples` | `16` | src/skeleton/system/printed/count_bar.cpp:27 | 粗条测厚均匀采样数（测量协议，不是判定阈值） |
| `cal.ex.writers.gp7.gpif.kMaxMeasuresShown` | `6` | src/writers/gp7/gpif.cpp:240 | GP7 key 冲突 warning 最多列出的小节数 6（仅错误消息省略号阈值） |

#### 6.2.3 mechanical_pixel（7 条）

| rule_id | value | source | reason |
|---|---|---|---|
| `cal.ex.measure.staff.cross_measure.kAdjacencyTolPx` | `2` | src/measure/staff/cross_measure.cpp:28 | 相邻格边界 ±2px 坐标重叠/间隙容差（机械边界） |
| `cal.ex.measure.staff.marks.geometry.kExpandPx` | `1` | src/measure/staff/marks/geometry.hpp:24 | 几何检查 ROI 外扩 1px 抗锯齿 padding（机械量） |
| `cal.ex.measure.tab.tab_slides.kEdgeBandPx` | `2` | src/measure/tab/tab_slides.cpp:305 | TAB 滑线贴边边界带 ±2px（吸收抗锯齿/取整误差） |
| `cal.ex.measure.tab.tab_slides.kEdgeTouchPx` | `2` | src/measure/tab/tab_slides.cpp:342 | TAB 滑线 Hough 端点贴边容差 ±2px（端点取整） |
| `cal.ex.purify.stitch.system.seam_dedupe.kRowDupClippedPhasePx` | `3` | src/purify/stitch/system/seam_dedupe.cpp:24 | 行去重裁剪相位搜索 3px（拼接相位对齐机械量） |
| `cal.ex.purify.stitch.system.seam_dedupe.kRowNoiseSmoothHalfSpanPx` | `2` | src/purify/stitch/system/seam_dedupe.cpp:27 | 行样本 5×5 平滑核半宽（噪声降方差；legacy_fixed_kernel） |
| `cal.ex.skeleton.api.header_cut.kEdgeIgnorePx` | `5` | src/skeleton/api/header_cut.cpp:48 | 页边小节线宽度机械余量 5px（避免把小节线当行内容） |

#### 6.2.4 sentinel_or_guard（5 条）

| rule_id | value | source | reason |
|---|---|---|---|
| `cal.ex.measure.staff.marks.accidental_scan.kNoKind` | `gm::kAccidentalCandidateKinds.size()` | src/measure/staff/marks/accidental_scan.cpp:245 | T22 accidental 候选 kind 哨兵 = kAccidentalCandidateKinds.size()（派生计数，非校准阈值） |
| `cal.ex.measure.staff.symbols.heads.kNoEvidence` | `static_cast<std::size_t>(-1)` | src/measure/staff/symbols/heads.cpp:41 | 证据下标哨兵值 |
| `cal.ex.purify.deskew.rotate.kZeroAngleDeg` | `1e-6` | src/purify/deskew/rotate.cpp:17 | 数值保护 epsilon（角度≈0 不旋转） |
| `cal.ex.purify.stitch.match.kFlatVariance` | `1e-6` | src/purify/stitch/match.cpp:15 | 数值保护 epsilon（方差≈0 判平） |
| `cal.ex.purify.stitch.row.row_pairing.kInf` | `1 << 20` | src/purify/stitch/row/row_pairing.cpp:233 | 页序匹配代价哨兵值（无穷大） |

## 7. 样本引用映射（188 行）

未映射原因分布：

| reason | 行数 |
|---|---|
| api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明） | 15 |
| 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） | 80 |
| 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） | 40 |
| 注释块紧随 constexpr 豁免项（非阈值候选） | 2 |

| id | source | sample_names | tags | mapping / reason |
|---|---|---|---|---|
| sr-001 | include/aiaomr/measure/api.hpp:385 | — | task_ref | unmapped: api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明） |
| sr-002 | include/aiaomr/measure/api.hpp:429 | da_shi | cell_bar, sample_name | attached_comment: `cal.mt.staff_symbols.noteheads.off_staff_tol_deg` |
| sr-003 | include/aiaomr/measure/api.hpp:463 | yuai | measured, sample_name | attached_comment: `cal.mt.staff_symbols.beams.thickness_max_deg` |
| sr-004 | include/aiaomr/measure/api.hpp:466 | — | measured | attached_comment: `cal.mt.staff_symbols.beams.on_staff_line_tol_deg` |
| sr-005 | include/aiaomr/measure/api.hpp:470 | — | measured | attached_comment: `cal.mt.staff_symbols.beams.on_staff_line_thin_ratio` |
| sr-006 | include/aiaomr/measure/api.hpp:532 | — | measured | attached_comment: `cal.mt.staff_symbols.slides.pair_min_length_deg` |
| sr-007 | include/aiaomr/measure/api.hpp:548 | staff_gallery | sample_name | attached_comment: `cal.mt.group.staff_symbols.connectors` |
| sr-008 | include/aiaomr/measure/api.hpp:553 | — | cell_bar, measured | attached_comment: `cal.mt.staff_symbols.connectors.head_y_tol_deg` |
| sr-009 | include/aiaomr/measure/api.hpp:557 | — | measured | attached_comment: `cal.mt.staff_symbols.connectors.max_span_deg` |
| sr-010 | include/aiaomr/measure/api.hpp:560 | — | measured | attached_comment: `cal.mt.staff_symbols.connectors.max_height_deg` |
| sr-011 | include/aiaomr/measure/api.hpp:569 | — | measured | attached_comment: `cal.mt.staff_symbols.connectors.max_point_step_deg` |
| sr-012 | include/aiaomr/measure/api.hpp:570 | staff_gallery | sample_name | attached_comment: `cal.mt.staff_symbols.connectors.max_point_step_deg` |
| sr-013 | include/aiaomr/measure/api.hpp:571 | parade | sample_name | attached_comment: `cal.mt.staff_symbols.connectors.max_point_step_deg` |
| sr-014 | include/aiaomr/purify/api.hpp:133 | — | task_ref | unmapped: api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明） |
| sr-015 | include/aiaomr/purify/api.hpp:134 | — | measured | unmapped: api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明） |
| sr-016 | include/aiaomr/purify/api.hpp:137 | — | measured | unmapped: api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明） |
| sr-017 | include/aiaomr/purify/api.hpp:180 | — | measured, task_ref | unmapped: api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明） |
| sr-018 | include/aiaomr/skeleton/api.hpp:271 | — | m_ref | unmapped: api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明） |
| sr-019 | include/aiaomr/skeleton/api.hpp:436 | night_dancer | measured, sample_name | unmapped: api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明） |
| sr-020 | include/aiaomr/skeleton/api.hpp:439 | — | measured | unmapped: api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明） |
| sr-021 | include/aiaomr/skeleton/api.hpp:440 | — | measured | unmapped: api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明） |
| sr-022 | include/aiaomr/skeleton/api.hpp:446 | — | measured | unmapped: api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明） |
| sr-023 | include/aiaomr/skeleton/api.hpp:455 | — | measured | unmapped: api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明） |
| sr-024 | include/aiaomr/skeleton/api.hpp:466 | hanabi, parade | sample_name | unmapped: api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明） |
| sr-025 | include/aiaomr/skeleton/api.hpp:470 | hanabi, parade | sample_name | unmapped: api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明） |
| sr-026 | include/aiaomr/skeleton/api.hpp:473 | hanabi, parade | sample_name | unmapped: api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明） |
| sr-027 | include/aiaomr/skeleton/api.hpp:474 | parade | sample_name | unmapped: api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明） |
| sr-028 | src/assemble/layout/rhythm_events.cpp:305 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-029 | src/assemble/layout/rhythm_events.cpp:361 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-030 | src/assemble/layout/rhythm_events.cpp:391 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-031 | src/common/image.cpp:193 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-032 | src/common/review/internal.hpp:74 | — | measured | attached_comment: `cal.ce.common.review.internal.kReviewLowConfidenceThreshold` |
| sr-033 | src/measure/api/internal.hpp:24 | — | m_ref | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-034 | src/measure/api/internal.hpp:58 | — | m_ref | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-035 | src/measure/api/tab_slide_binding.cpp:10 | — | m_ref | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-036 | src/measure/api/tab_slide_binding.cpp:11 | — | cell_bar | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-037 | src/measure/api/tab_slide_binding.cpp:44 | — | cell_bar, m_ref | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-038 | src/measure/audit/audit.cpp:1 | — | task_ref | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-039 | src/measure/audit/audit.cpp:2 | — | task_ref | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-040 | src/measure/staff/beam/scan.cpp:272 | — | measured | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-041 | src/measure/staff/beam/scan.cpp:273 | — | measured | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-042 | src/measure/staff/beam/scan.cpp:274 | — | measured | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-043 | src/measure/staff/head/candidate.cpp:57 | night_dancer | measured, sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-044 | src/measure/staff/head/candidate.cpp:329 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-045 | src/measure/staff/head/hollow.cpp:34 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-046 | src/measure/staff/head/hollow.cpp:36 | staff_gallery | cell_bar, sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-047 | src/measure/staff/head/hollow.cpp:37 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-048 | src/measure/staff/head/internal.hpp:19 | — | measured | attached_comment: `cal.ce.measure.staff.head.internal.kHalfHoleRatioMin` |
| sr-049 | src/measure/staff/head/internal.hpp:26 | — | measured | attached_comment: `cal.ce.measure.staff.head.internal.kHollowCoverageMin` |
| sr-050 | src/measure/staff/head/internal.hpp:27 | — | measured | attached_comment: `cal.ce.measure.staff.head.internal.kHollowCoverageMin` |
| sr-051 | src/measure/staff/head/internal.hpp:41 | — | measured | attached_comment: `cal.ce.measure.staff.head.internal.kHollowCoverageCheckMin` |
| sr-052 | src/measure/staff/head/internal.hpp:42 | — | measured | attached_comment: `cal.ce.measure.staff.head.internal.kHollowCoverageCheckMin` |
| sr-053 | src/measure/staff/head/internal.hpp:63 | yuai | measured, sample_name | attached_comment: `cal.ce.measure.staff.head.internal.kSolidCheckRingHorizontalWhiteMin` |
| sr-054 | src/measure/staff/head/internal.hpp:68 | — | measured | attached_comment: `cal.ce.measure.staff.head.internal.kWholeNoteGeometryMinCoverage` |
| sr-055 | src/measure/staff/head/verify.cpp:99 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-056 | src/measure/staff/marks/accidental_scan.cpp:135 | staff_gallery | cell_bar, sample_name | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-057 | src/measure/staff/marks/accidental_scan.cpp:140 | — | m_ref | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-058 | src/measure/staff/marks/accidental_scan.cpp:142 | — | measured | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-059 | src/measure/staff/marks/accidental_scan.hpp:19 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-060 | src/measure/staff/marks/connector_scan.cpp:30 | — | measured | attached_comment: `cal.ce.measure.staff.marks.connector_scan.kMinCenterlineHeightRatio` |
| sr-061 | src/measure/staff/marks/connector_scan.cpp:33 | — | measured | attached_comment: `cal.ce.measure.staff.marks.connector_scan.kMaxTrajectoryVariationRatio` |
| sr-062 | src/measure/staff/marks/dot_scan.cpp:57 | staff_gallery | sample_name | attached_comment: `cal.ce.measure.staff.marks.dot_scan.kMinDotHeadSizeRatio` |
| sr-063 | src/measure/staff/marks/slide_fusion.cpp:24 | — | measured | attached_comment: `cal.ce.measure.staff.marks.slide_fusion.kSameInkToleranceDeg` |
| sr-064 | src/measure/staff/marks/slide_fusion.cpp:74 | — | measured | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-065 | src/measure/staff/marks/slide_fusion.cpp:75 | — | cell_bar | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-066 | src/measure/staff/marks/slide_lines.cpp:27 | — | cell_bar | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-067 | src/measure/staff/marks/slide_lines.cpp:152 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-068 | src/measure/staff/marks/slide_lines.hpp:15 | — | measured | attached_comment: `cal.ce.measure.staff.marks.slide_lines.kSlideResidualPercentileRatio` |
| sr-069 | src/measure/staff/marks/slide_scan.cpp:30 | — | measured | attached_comment: `cal.ce.measure.staff.marks.slide_scan.kSingleExtendDeg` |
| sr-070 | src/measure/staff/marks/slide_scan.cpp:32 | night_dancer | measured, sample_name | attached_comment: `cal.ce.measure.staff.marks.slide_scan.kPairFaceGapDeg` |
| sr-071 | src/measure/staff/rest/rest_candidates.cpp:18 | — | measured | attached_comment: `cal.ce.measure.staff.rest.rest_candidates.kLineResidueMaxHeightDeg` |
| sr-072 | src/measure/staff/rest/rest_candidates.cpp:21 | kletka | sample_name | attached_comment: `cal.ce.measure.staff.rest.rest_candidates.kLineResidueMaxHeightDeg` |
| sr-073 | src/measure/staff/rest/rest_candidates.cpp:61 | kletka | sample_name | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-074 | src/measure/staff/rest/rest_candidates.cpp:276 | hanabi | cell_bar, sample_name | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-075 | src/measure/staff/rest/rest_dots.cpp:17 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-076 | src/measure/staff/rest/rest_template.cpp:108 | — | measured | attached_comment: `cal.ce.measure.staff.rest.rest_template.kRestVerifyMinCoverage` |
| sr-077 | src/measure/staff/staff_common.hpp:31 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-078 | src/measure/staff/staff_common.hpp:42 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-079 | src/measure/staff/staff_common.hpp:52 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-080 | src/measure/staff/staff_grid.cpp:17 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-081 | src/measure/staff/symbols/flag_bays.cpp:196 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-082 | src/measure/staff/symbols/flag_scan.cpp:106 | — | m_ref | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-083 | src/measure/staff/symbols/flag_scan.cpp:229 | staff_gallery | measured, sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-084 | src/measure/staff/symbols/staff_symbols_extra.cpp:18 | — | measured | attached_comment: `cal.ce.measure.staff.symbols.staff_symbols_extra.kHollowMinWidthDeg` |
| sr-085 | src/measure/staff/symbols/staff_symbols_extra.cpp:21 | staff_gallery | cell_bar, sample_name | attached_comment: `cal.ce.measure.staff.symbols.staff_symbols_extra.kHollowMinWidthDeg` |
| sr-086 | src/measure/staff/symbols/staff_symbols_extra.cpp:79 | — | m_ref | attached_comment: `cal.ce.measure.staff.symbols.staff_symbols_extra.kRefineMinAreaDeg2` |
| sr-087 | src/measure/staff/symbols/stems_marks.cpp:29 | — | measured | attached_comment: `cal.ce.measure.staff.symbols.stems_marks.kSlideEraseHalfWidthDeg` |
| sr-088 | src/measure/staff/symbols/stems_marks.cpp:201 | — | measured | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-089 | src/measure/staff/symbols/stems_marks.cpp:285 | — | measured | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-090 | src/measure/staff/symbols/stems_marks.cpp:293 | — | cell_bar | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-091 | src/measure/tab/digits/candidates.cpp:34 | da_shi | sample_name | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-092 | src/measure/tab/digits/candidates.cpp:40 | — | measured | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-093 | src/measure/tab/digits/candidates.cpp:42 | — | measured | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-094 | src/measure/tab/digits/candidates.cpp:45 | — | measured | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-095 | src/measure/tab/digits/candidates.cpp:145 | — | measured | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-096 | src/measure/tab/tab_digits.cpp:8 | hanabi | measured, sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-097 | src/measure/tab/tab_glyphs.cpp:25 | staff_gallery | measured, sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-098 | src/measure/tab/tab_glyphs.hpp:26 | — | measured | attached_comment: `cal.ce.measure.tab.tab_glyphs.kMuteOverDigitMarginMin` |
| sr-099 | src/measure/tab/tab_slides.cpp:105 | old_man_and_sea | cell_bar, measured, sample_name | attached_comment: `cal.ce.measure.tab.tab_slides.kHoughMinLengthRatio` |
| sr-100 | src/measure/tab/tab_slides.cpp:386 | — | m_ref | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-101 | src/measure/tab/tab_slides.cpp:466 | old_man_and_sea | cell_bar, sample_name | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-102 | src/measure/tab/tab_slides.hpp:36 | — | m_ref | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-103 | src/purify/api.cpp:145 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-104 | src/purify/api.cpp:231 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-105 | src/purify/api.cpp:297 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-106 | src/purify/api.cpp:367 | — | task_ref | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-107 | src/purify/internal/input_scale.hpp:3 | — | task_ref | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-108 | src/purify/p_flow.cpp:23 | — | measured | unmapped: 注释块紧随 constexpr 豁免项（非阈值候选） |
| sr-109 | src/purify/p_flow.cpp:30 | — | task_ref | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-110 | src/purify/p_flow.hpp:11 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-111 | src/purify/stitch/cut_plan.hpp:5 | — | task_ref | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-112 | src/purify/stitch/overlap.hpp:43 | — | task_ref | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-113 | src/purify/stitch/stitch.cpp:168 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-114 | src/purify/stitch/system.cpp:81 | yuai | sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-115 | src/purify/stitch/system/band_metrics.cpp:130 | hanabi | sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-116 | src/purify/stitch/system/pages.cpp:113 | — | task_ref | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-117 | src/purify/stitch/system/seam_dedupe.cpp:40 | hanabi | sample_name | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-118 | src/purify/stitch/system/sequence.cpp:325 | hanabi | sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-119 | src/purify/system/detect.cpp:184 | hanabi | sample_name | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-120 | src/purify/system/detect.hpp:35 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-121 | src/purify/system/detect/band_spacing.cpp:45 | kletka | sample_name | attached_comment: `cal.ce.purify.system.detect.band_spacing.kSpacingGapToleranceRatio` |
| sr-122 | src/purify/system/detect/band_spacing.cpp:47 | kletka, old_man_and_sea, staff_gallery | measured, sample_name | attached_comment: `cal.ce.purify.system.detect.band_spacing.kSpacingGapToleranceRatio` |
| sr-123 | src/purify/system/detect/band_spacing.cpp:157 | hanabi | sample_name | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-124 | src/purify/system/detect/band_spacing.cpp:248 | — | measured | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-125 | src/purify/system/detect/band_spacing.cpp:334 | kletka | sample_name | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-126 | src/purify/video/frame_cleanup.cpp:31 | hanabi | measured, sample_name | attached_comment: `cal.ce.purify.video.frame_cleanup.kMinNoiseSamplePixels` |
| sr-127 | src/purify/video/frame_cleanup.cpp:170 | da_shi | sample_name | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-128 | src/purify/video/frame_cleanup.cpp:266 | da_shi, hanabi | sample_name | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-129 | src/purify/video/frame_cleanup.cpp:267 | — | measured | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-130 | src/purify/video/music_roi.cpp:71 | hanabi | sample_name | attached_comment: `cal.ce.purify.video.music_roi.kLineRowFraction` |
| sr-131 | src/purify/video/stitch_plan.cpp:27 | hanabi | sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-132 | src/purify/video/ui_trim.cpp:100 | stay_with_me | measured, sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-133 | src/skeleton/api/measure_cell_rows.cpp:11 | — | m_ref | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-134 | src/skeleton/api/measure_cell_rows.cpp:469 | — | m_ref | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-135 | src/skeleton/api/ui_barline.cpp:20 | da_shi | cell_bar, sample_name | attached_comment: `cal.ce.skeleton.api.ui_barline.kUiBarlineMaxWidthDeg` |
| sr-136 | src/skeleton/crop.cpp:15 | — | measured | attached_comment: `cal.ce.skeleton.crop.kDetachedLineMinRunRatio` |
| sr-137 | src/skeleton/crop.cpp:115 | staff_gallery | cell_bar, measured, sample_name | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-138 | src/skeleton/measure_split.cpp:19 | — | measured | attached_comment: `cal.ce.skeleton.measure_split.kBarlineStrokeMinWidthDeg` |
| sr-139 | src/skeleton/measure_split.cpp:22 | staff_gallery | sample_name | attached_comment: `cal.ce.skeleton.measure_split.kBarlineStrokeMinWidthDeg` |
| sr-140 | src/skeleton/measure_split.cpp:162 | staff_gallery | measured, sample_name | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-141 | src/skeleton/measure_split.cpp:165 | — | measured | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-142 | src/skeleton/measure_split.cpp:172 | staff_gallery | sample_name | attached_comment: `cal.ce.skeleton.measure_split.kAboveStaffMinArmDeg` |
| sr-143 | src/skeleton/measure_split.cpp:173 | — | measured | attached_comment: `cal.ce.skeleton.measure_split.kAboveStaffMinArmDeg` |
| sr-144 | src/skeleton/measure_split.cpp:180 | staff_gallery | measured, sample_name | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-145 | src/skeleton/measure_split.cpp:535 | stay_with_me | sample_name | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-146 | src/skeleton/meta/key_match.cpp:96 | hanabi | sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-147 | src/skeleton/meta/key_match.cpp:97 | parade | sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-148 | src/skeleton/meta/key_match.cpp:308 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-149 | src/skeleton/meta/key_match.cpp:480 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-150 | src/skeleton/meta/measure_signatures.cpp:252 | — | measured | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-151 | src/skeleton/meta/meta.cpp:163 | staff_gallery | cell_bar, sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-152 | src/skeleton/meta/meta.cpp:196 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-153 | src/skeleton/meta/meta.cpp:204 | night_dancer | sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-154 | src/skeleton/meta/meta.cpp:245 | parade | sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-155 | src/skeleton/meta/meta.cpp:403 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-156 | src/skeleton/meta/meta.cpp:413 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-157 | src/skeleton/meta/meta.cpp:440 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-158 | src/skeleton/meta/meta_shared.cpp:165 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-159 | src/skeleton/meta/meta_shared.cpp:198 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-160 | src/skeleton/meta/meta_shared.cpp:235 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-161 | src/skeleton/meta/meta_shared.cpp:492 | staff_gallery, yuai | measured, sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-162 | src/skeleton/meta/meta_shared.cpp:615 | hanabi, parade | sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-163 | src/skeleton/meta/stacked_digits.cpp:104 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-164 | src/skeleton/system/common.hpp:98 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-165 | src/skeleton/system/line_ink.cpp:29 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-166 | src/skeleton/system/line_ink.cpp:95 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-167 | src/skeleton/system/line_ink.cpp:377 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-168 | src/skeleton/system/marks/barlines.cpp:54 | kletka | sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-169 | src/skeleton/system/marks/marks.cpp:107 | kletka | sample_name | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-170 | src/skeleton/system/printed/chain.cpp:10 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-171 | src/skeleton/system/printed/chain.cpp:13 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-172 | src/skeleton/system/printed/chain_check.cpp:51 | da_shi | sample_name | unmapped: 注释块紧随 constexpr 豁免项（非阈值候选） |
| sr-173 | src/skeleton/system/printed/count_bar.cpp:14 | — | measured | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-174 | src/skeleton/system/printed/count_bar.cpp:63 | da_shi | measured, sample_name | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-175 | src/skeleton/system/printed/count_bar.cpp:85 | — | measured | attached_comment: `cal.ce.skeleton.system.printed.count_bar.kBarMinThicknessLineMultiple` |
| sr-176 | src/skeleton/system/printed/count_bar.cpp:92 | — | measured | attached_comment: `cal.ce.skeleton.system.printed.count_bar.kLongBarMinRatio` |
| sr-177 | src/skeleton/system/printed/count_bar.cpp:93 | hanabi | cell_bar, sample_name | attached_comment: `cal.ce.skeleton.system.printed.count_bar.kLongBarMinRatio` |
| sr-178 | src/skeleton/system/printed/count_bar.cpp:153 | da_shi | sample_name | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-179 | src/skeleton/system/printed/count_bar.cpp:197 | — | measured | attached_comment: `cal.ce.skeleton.system.printed.count_bar.kUnambiguousBarThicknessDeg` |
| sr-180 | src/skeleton/system/printed/glyph_split.cpp:17 | — | measured | attached_comment: `cal.ce.skeleton.system.printed.glyph_split.kSplitMinMargin` |
| sr-181 | src/skeleton/system/printed/glyph_split.cpp:88 | — | measured | unmapped: 注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明） |
| sr-182 | src/skeleton/system/printed/internal.hpp:8 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-183 | src/skeleton/system/printed/number.cpp:112 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-184 | src/skeleton/system/printed/number.cpp:113 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-185 | src/skeleton/system/printed/number_match.cpp:14 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-186 | src/skeleton/system/printed/number_tokens.cpp:159 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-187 | src/skeleton/system/printed/number_tokens.cpp:223 | — | measured | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |
| sr-188 | src/writers/musicxml_plan.cpp:12 | — | task_ref | unmapped: 所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量） |

## 8. 未覆盖 / 豁免 / 风险

C4 第二阶段已把 measure 的 4 个阈值型结构可解析标量默认值纳入 registry（§5；skeleton thresholds 口径仍独立，不改 check_spec_counts 的 SkeletonThresholds 口径）。以下项仍不在可校验阈值规则覆盖内或为部分覆盖，如实列出：

未覆盖/限制：

- B6 rescue budget / 决策 trace 的命中统计与消融（由 B6 产出，本阶段不登记）
- 正负样本分布 p25/median、选择方法、owner 未填：源码注释只有零散实测数字（样本集/正负定义/计算脚本未固定），未整理成可复核分布，不编造
- ctest health：已接入 `health_calibration_registry --strict-evidence`（CAL-1 C4 证据准入（不依赖 C1）：基线内 default/unit 未变的 legacy 规则放行；新/改规则须 measured 分布或显式 derivation + owner + selection_method；calibrated 不得回退，uncalibrated/comment_only/owner/selection/px/legacy 预算只减不增；迁移后用 `python tools/calibration_evidence.py --freeze` 下调基线，拒绝上调）
- registry 是 2026-12-23 快照：`include/aiaomr/skeleton/api.hpp`、`include/aiaomr/measure/api.hpp`、`configs/measure.toml`、constexpr 或源码样本引用变化都会让 checker 报 drift，需重跑 `--build`；并行改动期间以合并后的树重建为准。
- 自动分类只按名字与显式豁免表，不判断规则语义；measure 单位按后缀/字段名/注释推断，`unrecorded` 不编造；`comment_only` 证据不等于标定成立。
- 回滚：registry/脚本/文档均为离线数据与工具，不参与运行判定；删除本组文件不影响运行时。

## 9. 复现与校验

```powershell
python tools/calibration_registry.py --inventory build/tmp/c4/inventory.json
python tools/calibration_registry.py --build
python tools/calibration_registry.py --render
python tools/check_calibration_registry.py --verbose
python tools/check_calibration_registry.py --strict-evidence
python tools/calibration_evidence.py
.venv\Scripts\python.exe -m pytest python/aiaomr_assess/tests -q
python tools/check_spec_counts.py
```

`check_calibration_registry.py` 退出码：0 通过（非 strict 模式缺 measured/owner/selection 只 warn）；1 校验失败；2 环境/解析错误。`--strict-evidence` 是 C4 证据准入门（与 C1 无关）：基线（`tools/calibration_evidence_manifest.json`）内 default/unit 未变的 legacy 规则按只减不增预算放行；新/改规则必须 measured 分布或显式几何推导 + owner + selection_method；`comment_only`/`uncalibrated` 不得作为新默认门；unit=px 规则/豁免、px 清单 legacy 预算超出即 fail。已接入 ctest health：`aiaomr_add_health_test(health_calibration_registry tools/check_calibration_registry.py ARGS --strict-evidence)`。
