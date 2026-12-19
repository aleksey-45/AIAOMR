# 符干/横梁/符尾参数职责整理计划（2026-12-19）

## 背景与结论

2026-12-19 审计发现：符干、横梁、符尾的主干判定各有真实失败模式，不是“参数多就可删”；
问题集中在 **参数职责与实现不一致、少量恒真门、重复几何实现、符尾接受阈值未进入参数契约**。
本计划不追求减少参数数量，也不在没有 A/B 证据时调阈值或删除承重守卫。

## 目标

1. 消除参数与实现不一致：`Beams::max_layers` 在 pair 扫描阶段生效。
2. 删除已证明没有独立作用的重复检查与重复几何实现，默认行为不变。
3. 把参数职责写清楚：`min_width_deg` vs `min_layer_width_deg`、初始厚度 vs 自适应厚度、
   `attach_tol_deg` 的源 stem 特例、`Flags` 只是 ROI 等。
4. 明确哪些是内部/救援常量、哪些暂不参数化，以及后续需要什么证据。

## 非目标（本计划明确不做）

- 不改默认阈值数值，不伪造 measured 分布；不删 coverage / 厚度 / 斜率 / ratio 等承重门。
- 不把符尾 20+ 个内部常量一次性加进公开 `StaffSymbolOptions::Flags`：新增阈值会触发
  C4 `--strict-evidence`（新规则无 measured 证据不能过），需先补分布/owner/selection。
- 不把 `synthesize_dangling_beam_stems` 的救援常量塞进 `Stems`；先保持内部救援路径并记录，
  避免把未经标定的常量伪装成可调参数。
- 不改 `archive/`、`assessment/V/`、truth/原图；生成物只写 `build/tmp/` 或 `assessment/review/`。
- 不为“代码更短”删测试；只在行为变化处补最小行为回归。

## Wave 1（本次执行）

### A. 符干：删除恒真门 + 合并顶点公式

写作用域：`src/measure/staff/symbols/stem_scan.hpp`、`stem_scan.cpp`、`stems_marks.cpp`。

- `column_stroke()` 已在 `gap > gap_px` 时停止；`ColumnInfo.good` 再要求
  `stroke.max_gap <= max(1, gap_px)` 恒真。删除 `ColumnStroke::max_gap` 字段与该检查，
  保留 `gap_deg` 在追踪停止条件中的唯一职责。
- `beam_stem_vertex`（`stems_marks.cpp`）与 `head_stem_vertex`（`stem_scan.cpp`）是同一套
  旋转椭圆顶点公式。抽出 `head_stem_vertex` 到 `stem_scan.hpp` 内部接口，两处共用。
- 默认行为逐位不变；不新增参数，不动 `gap_deg` 数值。

### B. 横梁：`max_layers` 生效 + 职责注释

写作用域：`src/measure/staff/beam/pair.cpp`、`beam/internal.hpp`、`src/measure/tests/unit/test_beam_merge.cpp`。

- `scan_pair()` 当前用 `std::array<..., 3>` 并硬编码 `layer >= 3`，不读 `options.max_layers`。
  改为按 `max(0, options.max_layers)` 动态建层列；`dark_runs_y` 的 run 上限至少 6、随
  `max_layers` 增大，保证选项真正生效；默认 `max_layers=3` 时行为不变。
- 补一个最小行为回归：同一合成双梁在默认 options 下为 2 层，`max_layers=1` 时只有 1 层。
- 注释写清 pair 的厚度 `0.5×/1.6×` 是预筛，终审在 `build_band` 的 adaptive 门；
  `attach_tol_deg` 的源 stem 特例与 `orphan_tol=0.25deg` 是已有救援策略，不改变行为。
- 不统一 `stem_width_min_deg` 的 pair/adaptive 语义；该项需要 P/V A/B，留到 Wave 2（已完成）。

### C. 符尾与参数契约：文档先行，不改阈值

写作用域：`docs/spec/measure_parameters.md`、`docs/spec/measure_spec.md`、`include/aiaomr/measure/api.hpp` 注释。

- 说明 `Flags::max_len_deg/max_width_deg` 是 ROI 边界，不是符尾接受阈值；列出
  `flag_internal.hpp` / `flag_scan.cpp` / `flag_bays.cpp` 的主要接受常量及它们所在阶段。
- 说明符尾只处理 `beam_layers == 0` 的 stem；`beam_layers > 0` 清零，`< 0` 未知跳过。
- 在参数表补清：`min_width_deg` 只卡第一层宽度；`min_layer_width_deg` 同时是 `build_band`
  默认最小宽度和后续层宽度；`thickness_*` 是初始值，会被 adaptive 覆盖；`aspect_min` 在默认
  deg/options 下基本被 length/width 隐含（Wave 2-A 已删除该字段）；`gap_deg` 的唯一作用；
  `x_right_*` 左右都用。
- 不改 `Flags` 字段数，不改任何 flag 常量值。

### D. 集成与门禁

负责人：lead。

- 串行构建/测试（禁止并发构建）：C++ 7 个测试 exe、pytest 64、health 7/7、
  `check_layers`（默认+strict）、`check_format`、`check_config_defaults`、`check_spec_counts`、
  `check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`、`git diff --check`。
- 改动 `api.hpp` 行号/注释后：`tools/calibration_registry.py --build` → `--render` →
  `--strict-evidence`；C4 规则数应保持 414（无增删规则）。
- 结果：C++ **222 cases / 13,960 assertions**（新增 1 个 `max_layers` 回归、12 assertions）；
  pytest 64；health 7/7；C4 414 条；px 0/0、legacy 59/59 不变。
- 生产净行数：`src+include` 非测试 **+16**（`api.hpp` 注释 +10，`src` +6；`stem_scan.cpp`/
  `stems_marks.cpp` 净减，`pair.cpp` 动态层与注释净增）；测试 +62；docs/registry 另计。
- 汇报：真实命令/结果、未验证项、生产净行数、C4/px 状态。

## 团队分工

| 角色 | 任务 | 写作用域 |
|---|---|---|
| lead | plan、API 注释、docs 集成、构建/门禁、提交 | plan/docs、`api.hpp`、集成 |
| stems-owner | Wave 1-A 符干清理与顶点去重 | `src/measure/staff/symbols/stem_scan.*`、`stems_marks.cpp` |
| beams-owner | Wave 1-B `max_layers` + 回归用例 | `src/measure/staff/beam/pair.cpp`、`internal.hpp`、`test_beam_merge.cpp` |
| flags-owner | Wave 1-C 符尾职责/隐藏常量清单与 docs 初稿 | `docs/spec/measure_parameters.md`、`measure_spec.md`（与 lead 协调） |
| reviewer | 基线确认、独立 diff 审查、门禁复核 | 只读（不写生产代码） |

并行纪律：各 owner 只改自己的写作用域；**构建/测试由 lead 串行执行**，owner 不并发运行构建；
完成后在共享 task 汇报改动/风险/未验证项。

## Wave 2 候选清单（2026-12-19 评估；#1 与 #3 的 aspect_min 已在续作完成）

1. `stem_width_min_deg`：统一 pair / adaptive / merge 的符干宽定义，跑 P/V/staff fixture A/B 后决定。
2. `attach_tol_deg` 源 stem 特例与 `orphan_tol=0.25deg`：是否显式参数化；需样本验证。
3. 三重 coverage 门、`thickness_min_ratio`/adaptive 双源：用现有 fixture/grid 做消融 A/B，
   只删被证明无贡献的门。
4. 符尾接受阈值：先补正负样本分布与 owner/selection，再考虑把稳定子集纳入 `Flags`；
   在此之前只做职责文档，不新建未标定参数。
5. `synthesize_dangling_beam_stems`：评估是否将救援常量显式化；需 V 低对比样例的 measured 依据。

## Wave 2（2026-12-19 续，本次执行）

基线：Wave 1 的 `aiaomr.exe` 在 10 个 dev 单元（P 5 + V 5）上跑 `--until measure --dump
--no-review` 的 `staff.json`/`measure.json` 等产物已存 `build/tmp/wave2/baseline/`。

- **W2-A `Stems::aspect_min`**：默认 `length_min_deg=2.0`、`width_max_deg=0.45` 下，按
  `width_max_px=max(1,lround(0.45×deg))` 与整数 length/width 复核：`deg>=10` 时
  `length>=2deg >= 4×width` 恒成立；计入长度整数性后真实触发仅在 `(0,1.5]∪[3.334,3.5]`
  （length 为整数，最大宽 2）。正常 purify 目标为 V/S 20px 起、P 归一 20–30deg（V/S 仅
  estimated<16 才上拉到 20 且 upscale≤2×；P 可被 `page_max_side` 压缩，降级页可能更低），
  常规尺度下该门被长度/宽度门隐含；仓库内没有调用方覆写该字段。A/B 10 单元默认输出
  逐字节一致后删除字段与门，同步 API/参数表/计数/C4（规则数 414→413）。
- **W2-B `stem_width_min_deg`**：候选 A（adaptive/merge 也按 `[min,max]` clamp，兑现原参数
  说明）已采用：10/10 dev 单元 `staff.json`/`measure.json`/`rests.json`/`audit.json`/
  `annotations.rests.json` 逐字节一致（`build/tmp/wave2/AB_REPORT.md`）；未改字段数。
  候选 B（删字段）不再需要。
- **W2-C 注释/文档/计数**：修正 `scan.cpp` 仍写“adaptive 夹 min”的过期注释；按字段删除结果
  同步 `StaffSymbolOptions` 95→94 字段计数、Stems 10→9、exemptions 与 C4 registry。
- **验证**：全量 C++/pytest/health/门禁；10 单元 A/B 对比报告写入 `build/tmp/wave2/`；reviewer
  独立复核。未验证的 Wave 2 项继续留在本清单上方。

## 执行结果（2026-12-19）

- Wave 1-A/B/C 全部落地：恒真 `max_gap` 门删除、`head_stem_vertex` 合并、`max_layers` 在
  pair 生效并新增双梁回归、参数职责与 `Flags` 契约文档写入 spec。
- Wave 2（同日续）落地：`Stems::aspect_min` 删除（Stems 10→9，StaffSymbolOptions 95→94）；
  adaptive/merge 与 pair 统一按 `[stem_width_min_deg, stem_width_max_deg]` clamp；10 个 dev
  单元 A/B 的 5 个 staff/measure JSON 共 50/50 逐字节一致；递归哈希 2868 个产物文件 2858 个
  相同，余 10 个均为 `dump/purify/report.json` 且仅 `duration_ms` 不同；C4 413 条
  （uncalibrated 390、comment_only 21、px 0/0）。
- reviewer 独立复核提出 2 处文档措辞（`drift_max_deg` 相对 core 列；adaptive 间距自适应需
  ≥2 个间距样本）及 `slope_tol` 的 ≥4 样本条件，已在最终树修正；无阻断项。
- 最终验证：C++ 7 exe 全过（222 cases / 13,960 assertions）；pytest 64 passed；health 7/7；
  `check_layers`（默认+strict）、`check_format`、`check_config_defaults`、`check_spec_counts`、
  `check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`、
  `git diff --check` 全过。
- 文档同步：`measure_parameters.md` 的 124 个 api.hpp 字段行号已按最终源码核对；
  C4 registry：Wave 1 时 414 条，Wave 2 删除 aspect_min 后为 413 条（calibrated 2 /
  comment_only 21 / uncalibrated 390）；`calibration_evidence_manifest` 已 freeze 到
  rules_total 413 / uncalibrated 390 / owner_unassigned 410。
- 未验证：无 `max_layers>3` 或负值的合成运行用例（动态层列/run 上限经静态复核，默认 3 行为
  由现有测试与 fixture 覆盖）；Wave 2 其余项（符尾阈值参数化、coverage/ratio 消融等）未做。

## Wave 1 验收清单

- [x] 默认 options 下符干/横梁/符尾行为不变（现有 C++ 测试 + staff fixture 通过）。
- [x] `max_layers=1` 的合成双梁回归通过，默认仍为 2 层。
- [x] `ColumnInfo.good` 不再包含恒真 `max_gap` 检查；顶点公式只剩一份实现。
- [x] `Flags` 是 ROI 的契约、接受常量和 `beam_layers` 关系写进 docs。
- [x] 上述门禁全绿；C4 414 条；px 暴露不增。
- [x] 提交需 Conventional Commit（建议 `refactor(measure): ...`），推送 origin/master。

## Wave 2 验收清单

- [x] 10 个 dev 单元 A/B：5 个 staff/measure JSON 共 50/50 逐字节一致；除 10 个
  `purify/report.json` 的 `duration_ms` 外全部产物一致。
- [x] `Stems::aspect_min` 字段与门删除；常规谱表尺度下门被 length/width 隐含；Stems 10→9、
  `StaffSymbolOptions` 95→94、C4 414→413；无调用方覆写。
- [x] `stem_width_min_deg`/`stem_width_max_deg` 在 pair/adaptive/merge 统一 clamp；过期注释
  修正；10 单元 A/B 表明默认输出不变。
- [x] 文档/计数/生成器同步：measure_parameters 124 行号、exemptions 291、generator 124、
  registry/manifest freeze（413/390/410）、AGENTS 与 live plan 计数。
- [x] C++ 7 exe 全过（222 cases / 13,960 assertions）、pytest 64、health 7/7、全部门禁通过；
  reviewer 独立复核无阻断，文档/计数残留已按复核修正。
- [x] 提交并推送 origin/master。

## Wave 3（2026-12-19 续，A/B 消融：thickness_cv_max）

候选：`Beams::thickness_cv_max`（默认 0.50）。`band.cpp` 已先把每列厚度限制在
`[0.6, 1.6] × median`，再对 `filtered` 计算 CV；该区间内 CV 的数学上界约 **0.5103**
（均值约 0.873×median 时取到），故 0.50 只在 (0.50, 0.5103] 的极窄窗口可能拒绝。
先做 10 单元 A/B：若默认输出不变（5 个 staff/measure JSON 逐字节一致），删除字段与 CV 门，
Beams 22→21、StaffSymbolOptions 94→93、C4 413→412；否则保留并记录该门可能承重的证据。
基线为 Wave 2 候选产物 `build/tmp/wave2/candidate/`。

### Wave 3 结果

- A/B：10 个 dev 单元 5 个 staff/measure JSON 共 50/50 逐字节一致；递归 2868 个产物 2858 个
  相同，余 10 个为各单元 `dump/purify/report.json` 且仅 `duration_ms` 不同
  （`build/tmp/wave3/AB_REPORT.md`）。
- `band.cpp` 删除 mean/var/CV 闸（−16 行），保留 `[0.6,1.6]×median` 列过滤、厚度/斜率/
  ratio/coverage 等门；C++ 222 cases / 13,960 assertions 全过。
- 计数：Beams 22→21、`StaffSymbolOptions` 94→93、measure 字段 124→123、exemptions 291→290；
  C4 413→412（calibrated 2 / comment_only 21 / uncalibrated 389）；evidence baseline freeze
  到 rules_total 412 / uncalibrated 389 / owner_unassigned 409。
- 文档：`measure_parameters.md` 123 个 api 字段行号、generator 123/93/114、`measure_spec`
  §4.3、`exemptions.py`、AGENTS/remaining/assessment/threshold_policy 计数同步。

### Wave 3 验收清单

- [x] `thickness_cv_max` 字段与 CV 门删除；A/B 默认输出一致；数学上界与窗口说明写入文档。
- [x] Beams 22→21、StaffSymbolOptions 94→93、C4 413→412；无新阈值/px 规则。
- [x] C++ 222 cases / 13,960 assertions、pytest 64、health 7/7、全部门禁通过。
- [x] 提交并推送 origin/master。

## Wave 4（全部剩余项，2026-12-19 团队目标）

目标：不再按单项收尾，将剩余项全部纳入团队 goal/tasks 并逐项验收：

1. **attach_tol / orphan_tol 显式化**：新增 `Beams::orphan_tol_deg{0.25}`，替换 pair.cpp
   的隐藏 `0.25*deg`（源 stem 容差下限 + 无主 band 救援）；默认行为 A/B 不变，C4 以几何
   推导登记（owner/selection），参数表/spec 同步。
2. **coverage/thickness A/B 消融**：对 `min_ink_coverage`、`min_column_coverage`、
   `min_column_fraction`、`thickness_min_ratio`、pair 预筛 vs adaptive 厚度门做逐项 A/B；
   记录“承重/近惰性”结论，只删除有证据的冗余项。
3. **Flags 接受阈值参数化**：把稳定、非机械的符尾接受阈值迁入
   `StaffSymbolOptions::Flags`（ROI 之外），旧 constexpr/字面量删除；每项在 C4 中给出
   基于既有实测注释/几何的 derivation + owner + selection；不得新建无证据 px 门。
4. **synthesize_dangling_beam_stems 常量**：评估并把可参数化常量显式化（或给出保留
   internal 的证据/理由），同步 spec 与 C4；不得把未标定 px 决策门塞进 options。
5. **max_layers 边界**：补 `max_layers>3` 与负值（按 0）的最小行为验证。
6. 每项：A/B、C++/pytest/health/门禁、计数/生成器/文档、reviewer 复核、提交推送。

### Wave 4 已落地（2026-12-19，A/B 进行中）

- **W4-A**：`Beams::orphan_tol_deg{0.25}` 显式化；pair.cpp 不再硬编码 0.25；C4 以几何推导登记
  （`measure.staff.beam`）。
- **W4-C**：`Flags` 14 个接受阈值迁入（2 ROI + 14 接受阈值 = 16 字段）；旧 8 个 flag constexpr
  删除；机械 floor/pad/margin/radius/run 留内部；C4 17 条新/改规则均为 derived（14 flags +
  orphan + 2 rescue）。
- **W4-D**：`Stems::rescue_x_tol_deg{1.0}`、`rescue_min_len_deg{1.5}`；3px 救援框宽、0.5
  confidence 留内部并注释。
- **W4-E**：`max_layers` 测试扩为 4 层 + 负值（case 仍 1 个，assertions +4）。
- A/B：10 单元 5 个 staff/measure JSON 50/50 逐字节一致；C++ 222 cases / 13,964 assertions
  全过；C4 421（raw cal 2/comment 19/uncal 400，derived 17；freeze 预算 uncal 383 /
  unmeasured 402 / owner/selection 401）；exemptions 307；docs 140 行号。
- **W4-B**（coverage 三门、thickness_min_ratio、pair/adaptive 双源消融）由 ab-owner 生成变体，
  lead 串行构建/对比；结果待补。

### Wave 4-B 结果（coverage / thickness_min_ratio / adaptive 双源）

- 诊断（10 单元，3583 个 band 评估）：`only-column=0`、`both=31`、`only-overall=12`；整体
  `min_ink_coverage` 实际拒绝 43 个 raw<0.80 的带，列门拒绝的 31 个全部同时被整体门拒。
- `cov-no-columns` A/B：10/10 五 JSON 逐字节一致（changed_file_count=0）⇒ 删除
  `min_column_coverage`/`min_column_fraction` 两列门，`polygon_ink_coverage` 只返回整体
  覆盖率；保留 `min_ink_coverage`（唯一 coverage 门）。Beams 22→20、StaffSymbolOptions
  110→108、measure 字段 140→138、exemptions 307→305、C4 421→419。
- `pair-adaptive` A/B：**2 个单元、4 个文件 diff**（P/staff_gallery：beams 255→254、cell43
  丢第 3 层；V/tenshi：cell63 quad x0 429→427，summary 不变）；其余 8 单元一致 ⇒ 不能把 pair
  预筛统一到 adaptive；保留 pair 初始 options 预筛 + build_band adaptive 终审双源。
- `ratio-off` A/B：10/10 五 JSON 一致（changed=0），但 baseline `ratio` 实际拒收 64 次
  （da_shi 63 + tenshi 1）；A/B 输出惰性≠无贡献，删除会连带废掉 stem-width 链 ⇒ 保留
  `thickness_min_ratio` 与 stem-width 链。
- 未跑 A/B（仅 counters/静态，REPORT 已披露）：`pair-none`（min_skips=124964、
  max_breaks=16702）、`band-no-thickness`（under=596、over=1、retry=0）⇒ 保留双源与终审；
  `cov-no-ink` 未跑，但 only-overall=12（night 2/da_shi 2/stay 4/tenshi 4）显示整体门被实际
  触发 ⇒ 保留。
- 最终：C4 419（raw cal 2/comment 19/uncal 398，derived 17；admission 预算 uncal 381 /
  unmeasured 400 / owner/selection 399）；tests 222 cases / 13,964 assertions；生产净行数
  见提交报告（列门删除约 −24 行 src+include）。
