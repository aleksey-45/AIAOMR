# 20261121 单一真相来源与代码瘦身计划 v0.1

> 范围：清理旧 review/overlay 死链路、死字段与多源副本；建立“单一真相来源”规则与最小校验；
> 拆分超限文件。**行为不变**（除删除调试输出产物）。依据 [outline](../../architecture/outline.md)、
> [skeleton_spec](../../spec/skeleton_spec.md)、[measure_spec](../../spec/measure_spec.md)、
> [AGENTS.md](../../../AGENTS.md)。不写时间估计。

## 0. 目标、边界与原则

- 目标：
  1. 代码减法优先：删死代码，再拆文件；目标 `tools/check_layers.py` 非豁免超限清零、豁免逐步清零。
  2. 每类数据只有一个 owner，其余为“创建时派生、之后只读”的快照；禁止第二处写。
  3. 用最小校验（配置 parity、跨层一致性、dump schema）替代“相信副本”。
- 非目标：改识别算法、改阈值默认值、改 assessment truth、改 review 规范（只同步文档/产物列表）。
- 原则：
  - 删除优先于拆分；拆分优先于保留豁免；**不允许新增豁免**。
  - 每步行为不变：ctest 与 assessment 计数不动，gallery 拍号 88/88 不动。
  - 中间产物只写 `assessment/review/<ts>/` 或 `build/tmp`；`archive/` 只读。

## 1. 现状证据（2026-11-21 审计）

> P0/P1 执行前的审计快照；实际完成情况见 §8、§9。

### 1.1 超限文件

| 文件 | 行数 | 豁免 | 处置 |
|---|---|---|---|
| `src/skeleton/review.cpp` | 1449 | 是 | **整文件删除**（死链路，见 P0-1） |
| `src/skeleton/system/printed_chain.cpp` | 1143 | 是 | P1 按子功能拆 |
| `src/skeleton/api.cpp` | 1090 | 是 | P1 拆 json/cell 两个 TU |
| `src/skeleton/system/marks.cpp` | 1007 | 是 | P1 按记号族拆 |
| `src/measure/staff/staff_symbols.cpp` | 746 | **否** | P1 必拆 |
| `src/cli/pipeline.cpp` | 568 | **否** | P1 必拆 |
| `src/purify/stitch/system.cpp` | 528 | 是 | P1 小拆 |
| `src/measure/tab/tab_digits.cpp` | 500 | 否 | 已到上限，后续不得增长 |

### 1.2 死代码 / 死字段证据

- `skeleton::review_dump`：唯一调用 `src/cli/pipeline.cpp:299`（`--dump` 分支）；
  review 规范已只认 CLI `page_XXX.<stage>.review.png`。
- `measure::review_dump`：全仓库**无调用者**（`src/measure/evidence/review.cpp` 共 111 行）。
- `measure` overlay/contact：`pipeline.cpp` 两个 dump 入口都传 `images=false`；`overlay_columns`、
  `overlay_evidence`、`write_result_overlays`、`write_result_contacts`、`find_frame` 只在
  `images=true` 分支；`rest_dump.cpp` 图像分支同理。
- `MeasureFrame` + `MeasureResult.frames`：只为上述 overlay 服务，pipeline 仍逐格拷贝图像（白开销）。
- `MeasureCrop.staff_binary/tab_binary`：全仓库仅 `api.cpp` 两处赋值，**零读取**（每格还做两次 Otsu）。
- `TimeSigKind` / `TimeSigEvent.kind`：事件永远写 `kDigit`，无分支消费。
- `SkeletonOptions.enable_ai_review`：skeleton 层从未读取（measure 层同名选项仍在用，保留）。
- `measure/staff` 两处 `sub.box = row->box;`：`sub` 从不下钻读 `box`，死赋值。
- 配置：`configs/skeleton.toml` 141 键全部有映射，138 个阈值字段全部在 src 至少被读一次；
  唯一零读取是上述 `enable_ai_review`。
- 文档漂移：`skeleton_spec` 写“137 阈值 / 140 键”，实际 **138 / 141**（靠人工维护会继续漂）。

### 1.3 多源副本（单一真相审计）

| 数据 | 现有副本 | 风险 | 建议 owner |
|---|---|---|---|
| 行结构 | `SystemLayout.rows`、`MeasureCrop.rows`、legacy `staff_lines/tab_lines`、`MeasureRow.lines` | 新增行类型/字段要改多处 | `SystemLayout.rows`（页面坐标）；其余派生只读 |
| 行几何 | `MeasureRow.box`（页面）+ `local_box`（相对） | 后续改 box 忘同步 | 创建时一次算 `local_box`，之后只读 |
| header | 内部 `SystemHeader.rows` + 聚合字段 + public `SystemRow` 10 字段 + `meta.*` | 聚合字段只是第一行副本 | 内部 rows 为检测真相；聚合字段删；public 仅 dump 视图 |
| 拍号 | `meta.time_sig_events` → `measures[].time` → `MeasureData.time`/`MeasureContext.time` | 已单向派生 | 事件为输入真相，传播结果为消费真相；`meta.time_signatures` 仅由传播重建 |
| TAB 弦数 | recognition `string_count` → `meta.string_count`（取首系统）→ `MeasureContext.strings` → `crop.tab_lines.size()` | 不一致时 measure 静默 abstain/读错 | 每格 `crop.tab_lines.size()` 为检测真相；不一致记 warning |
| 页面字段进 measure | `MeasureFrame.printed/multi_rest_count/header_clipped` | 违反层契约 + 副本漂移 | 删除 frames；measure 不接收页面字段 |
| 配置默认 | 代码 struct 默认 + `configs/*.toml` | 已漂移（文档计数） | toml 与默认值加 parity 测试 |
| dump 序列化 | `skeleton/api.cpp::to_json` 手工重算/复制字段 | struct 改名/加字段易漏写 | dump 只读 model 直出 + schema 测试 |
| 文档/脚本产物名 | `manual_review.md`、`skeleton_spec §5`、`python/aiaomr_assess` 的 `REVIEW_RENDER_NAMES` | 删旧链路后过期 | P0 同步清理 |
| courtesy 拍号 | 检测窗口 + `TimeSigSource::kCourtesy` + 传播分支 | 真实语料 **0 次触发**（未验证代码） | T5 拿真实页验收，否则删除 |

## 2. 单一真相来源规则（写入 spec）

1. **owner 唯一**：页面几何 = `SystemLayout`；每格几何 = `MeasureCrop`（创建后只读）；
   header/拍号 = skeleton 检测与传播结果；measure 不接收页面字段；dump 只读 model。
2. **派生字段**：注释标 `derived`，初始化后禁止二次写；需要新副本时必须说明“为何不能引用 owner”。
3. **校验代替信任**：
   - 配置：`load_options(toml)` 必须等于 `load_options(空)`（defaults parity）。
   - 弦数：skeleton 内首系统弦数 vs 各系统 tab 行数不一致 → warning `string_count_mismatch`；
     measure 入口 `crop.tab_lines.size() != context.strings` → warning（不改变读数）。
   - dump：schema 测试锁定关键字段；字段变更必须同步测试与 spec。
   - 文档计数：由测试/脚本守护，不再手写死数字。

## 3. 任务分解

### P0 删除死代码（行为不变，约 −1900 行）

**P0-1 skeleton 旧 review 链路**
- 删 `src/skeleton/review.cpp`（整文件）、`skeleton::review_dump` 声明（api.hpp）与调用
  （`cli/pipeline.cpp:299`）；`skeleton::dump` 保留 `skeleton.json` + `measure_XXX.crop.png`。
- 验收：`--dump` 不再产生 `page_*.systems.png/measures.png/systems_contact/measures_contact/
  annotations.skeleton.json`；`--review` 产物不变；assessment 不受影响。

**P0-2 measure overlay/contact/review + frames**
- 删 `src/measure/evidence/review.cpp`、`measure::review_dump` 声明与其内部 helper；
- 删 `evidence/dump.cpp` 的 `overlay_columns/overlay_evidence/write_result_overlays/
  write_result_contacts/find_frame`（保留 `write_result_json`）；
- 删 `rest_dump.cpp` 的图像/overlay 分支（保留 rests.json + annotations.rests.json）；
- 删 `MeasureFrame`、`MeasureResult.frames`、`internal.hpp find_frame` 声明、pipeline 的
  `want_frames`/frames 构建；`measure::dump` 继续按 `DumpOptions{json}` 写 JSON。
- 验收：measure dump 仍产出 `measure.json`、`rests.json`、`annotations.rests.json`；
  assessment measure 指标不变；measure 阶段内存/耗时下降（记录 `measure_cell_ms` 前后对照即可，不设阈值）。

**P0-3 死字段/死参数**
- 删 `MeasureCrop.staff_binary/tab_binary` + `api.cpp` 两处 binarize（连 `binarize.hpp` include 若不再用）。
- 删 `TimeSigKind` + `TimeSigEvent.kind` + dump 的 `kind` 字段 + `time_sig_kind_name`。
- 删 `SkeletonOptions.enable_ai_review`（skeleton 侧）及无用注释。
- 删 measure/staff 两处 `sub.box = row->box;`。
- 验收：grep 上述符号为 0；ctest/assessment 不变。

**P0-4 文档与脚本同步**
- `skeleton_spec §5` 删除 review_dump 产物；`manual_review.md` 删除 `page_*.systems.png` 指引；
  `python/aiaomr_assess/cli.py` 的 `REVIEW_RENDER_NAMES` 删 `annotations.skeleton.json`；
  `docs/archive/review/m2_skeleton_review.md` 若引用旧产物加“已废弃”标注（历史计划文档不改）。
- 验收：grep 旧产物名（`systems_contact/measures_contact/page_*.systems.png/review_dump`）
  只在历史 plan 文档中出现。

### P0.5 单源校验（小步，不改变行为）

**P0.5-1 配置 defaults parity**
- 在 `src/cli/tests`（已有 config 加载路径）加测试：对 `configs/{skeleton,measure,purify,recognition}.toml`
  分别比较 `load_options(解析 toml)` 与 `load_options(空 Json)`；不相等即失败并打印差异键。
- 验收：测试绿；故意改一个 toml 值应失败（手工验证一次后还原）。

**P0.5-2 弦数一致性**
- skeleton：记录首系统 TAB 行数后，后续系统行数不同 → `warning string_count_mismatch`（不改变输出）。
- measure：`read_measure` 入口若 `context.strings>0 && crop.tab_lines.size()!=strings` →
  `warning tab_strings_mismatch`（不改变读数/abstain 语义）。
- 验收：P/V 计数不变且无新 warning；构造/找到不一致真实页（gallery 或真实页）确认 warning 出现。

**P0.5-3 dump schema 守卫**
- `src/skeleton/tests/api/dump_schema_test.cpp`：构造最小 `SkeletonResult`（空/or 1 系统 1 格），
  断言 `skeleton.json` 关键字段存在且类型正确（meta/systems/rows/measures/time/glyph_exclusions）。
- 验收：schema 字段改动时测试先红；现有 dump 通过。

**P0.5-4 文档计数**
- 用测试/脚本校验 spec 的“阈值/键”数字 = `SkeletonThresholds` 字段数 / toml 键数；
  修正现有 137/140 → 138/141。
- 验收：数字不一致时测试失败。

**gallery 回归脚本（P0.5 一并加）**
- 新增 `tools/assessment/gallery_time_sig_check.py`（只读 `archive/.../gallery`）：跑 CLI 5 页 →
  比较 `measures[].time` 与 `gallery.gp5`、`meta.time_signatures` 12 个变更点；
  输出 pass/fail + 差异列表。
- 验收基线：88/88 相等、12 个变更点、0 差异。

### P1 拆分超限（非豁免优先，豁免清零）

**P1-1 `staff_symbols.cpp`（746）**
- 抽 `staff/staff_common.hpp/.cpp`：`to_gray/binary_ink/median/is_dark/flat_glyph_evidence` 等共用；
- 抽 `staff/stem_scan.cpp`：`StemCandidate/HeadVertex/ColumnStroke/ColumnInfo/BandCandidate/
  column_stroke/find_band/best_side_candidate/find_stem_for_group`；
- `staff_symbols.cpp` 保留 `read_staff_symbols` 编排 + 符头后处理；目标各 ≤500。
- 验收：ctest、assessment 计数、gallery staff 符头 630/符干 549 不变。

**P1-2 `pipeline.cpp`（568）**
- 抽 `cli/pipeline_stages.cpp/.hpp`：recognition/purify、skeleton、staff、measure、report+review
  各一段；共享小 struct（`RunOptions`、`timings`、`paths`、`song`），`run_command` 只留参数/时序/早退。
- 验收：CLI 事件流/退出码/产物不变；assessment 全过。

**P1-3 `skeleton/api.cpp`（1090）**
- 抽 `skeleton/api_json.cpp`（`to_json/dump` 序列化，只读 model）；
- 抽 `skeleton/measure_cells.cpp`（每格 box/裁剪/header 切割/rows 构建）；
- 验收：skeleton.json 逐字节不变（同输入），review 图不变。

**P1-4 `purify/stitch/system.cpp`（528）**
- 拆 seam/trim 与 stitch 主流程两文件；豁免删除。
- 验收：purify 产物不变、assessment 不变。

**P1-5 `marks.cpp`（1007）**
- 按记号族拆：barline+repeat、ending、navigation（public 入口不变，内部 TU 拆分）。
- 验收：`meta.barlines/repeat_counts/endings/navigations` dump 不变。

**P1-6 `printed_chain.cpp`（1143）**
- 拆：印刷号读取、多小节计数、号链校验三块。
- 验收：`printed/multi_rest_count/printed_chain_broken` 行为不变。

P1 完成标准：`tools/check_layers.py` 0 失败（豁免列表清空）。

### P2 单源收口

- `SystemHeader` 聚合字段（clef/key/time/header_right…）删除，api 用 `rows.front()`；
- public `SystemRow` header 字段定位为“dump 视图”，不允许下游计算（注释 + review）；
- legacy `SystemLayout.staff_lines/tab_lines` 与 `MeasureCrop.staff_image/tab_image/staff_box/tab_box`：
  逐个确认消费者后迁移到 `rows`，再删；
- `MeasureCrop.time_source` 若仅 dump 使用，保留或随 schema 简化；
- courtesy 链路：T5 无真实页则删除（含检测窗口/`kCourtesy`/传播 warning 分支），有真实页再恢复。

## 4. 验收基线（每步都跑）

```text
cmake --build build --config Release
ctest --test-dir build -C Release                       # 6/6（含 config parity、dump schema）
python -m pytest python/aiaomr_assess/tests -q           # 103 passed / 5 skipped
run_assessment.py --until measure                        # 7/7 pass
P/kletka=479、P/night_dancer=346、P/old_man=111
V/hanabi=247 音 / 11 休止（其余 dev smoke 不计分）
gallery_time_sig_check.py                                # measures[].time 88/88、12 变更点
python tools/check_spec_counts.py                        # 138 阈值 / 141 键，PASS
tools/check_layers.py                                    # 0 失败（行数白名单为空）
```

## 5. 风险与回退

- 删旧 review 只影响 `--dump` 调试产物，不影响 `--review`/assessment；文档与 assessment 文件名列表
  需同步，否则出现“拷贝不到”告警（当前 review 模式本来就没有该文件）。
- `MeasureFrame` 删除后，若未来需要单格 overlay 调试，改为 CLI `--measure-index`（已有能力），
  不再恢复全量 overlay 链路。
- 配置 parity 测试要求“toml 值 = 代码默认值”，未来改默认值必须同时改 toml；这是**期望的**约束。
- 拆分是纯结构改动，用同输入逐字节 dump（skeleton.json/measure.json）作为回归；任何字段/顺序变化
  都视为行为变化，先停手。
- courtesy 删除是行为变化（虽然真实语料 0 触发），需在计划中单列并等待确认。

## 6. 未决问题（P2 已结）

1. courtesy 拍号：**保留**。T5 已验证“courtesy→下一系统首格”的传播与单测；检测层等真实样张，
   不随本次清理删除（见 20261120 拍号计划 §11）。
2. legacy 几何字段：`SystemLayout.staff_lines/tab_lines`（纯 dump 副本）与 `MeasureCrop.staff_box`
   （零消费者）已删；`MeasureCrop.staff_image/tab_image/tab_lines/staff_lines/tab_box` 是
   measure 输入契约 / review 所需的真实输入，保留并写入契约注释与 spec。
3. `SystemRow` header 字段：保留为“检测 + dump/review 视图”，并在 api.hpp 注明语义真相在
   `meta.clef/key/time_signatures`，下游不得回查副本。
4. gallery 验证：保持 `tools/assessment/gallery_time_sig_check.py` 手工/回归脚本，暂不并入
   assessment dev-only 单元（避免把外部 archive 数据变成评分依赖）。

## 7. 参考

- [skeleton_spec](../../spec/skeleton_spec.md)、[measure_spec](../../spec/measure_spec.md)、
  [manual_review_spec](../../spec/manual_review_spec.md)、[manual_review](../architecture/manual_review.md)
- 审计数据：本文件 §1（行数、grep 证据、配置/文档计数）
- 历史计划：[20261120 拍号计划](20261120time_signature_plan.md)（T1–T4 已完成，T5/T6/T7 未做）

## 8. 执行记录（2026-11-21）

### P0 已完成（行为不变）

- P0-1：删除 `src/skeleton/review.cpp`（1449 行）、`skeleton::review_dump`（api.hpp/api.cpp）、
  `internal.hpp` 的 `ReviewOptions/render_review`、`cli/pipeline.cpp` 的调用；
  `--dump` 只剩 `skeleton.json` + `measure_XXX.crop.png`。
- P0-2：删除 `src/measure/evidence/review.cpp`、`measure::review_dump`、`MeasureFrame` /
  `MeasureResult.frames`、`overlay_columns/overlay_evidence/write_result_overlays/
  write_result_contacts/find_frame/evidence_color/overlay_file_name`；`dump.cpp` 425→32 行、
  `rest_dump.cpp` 223→77 行（只留 JSON），pipeline 不再逐格拷贝裁片。
- P0-3：删除 `MeasureCrop.staff_binary/tab_binary`+两次 Otsu、`TimeSigKind`/事件 `kind`/dump 字段、
  skeleton 侧 `SkeletonOptions.enable_ai_review`、`staff_symbols.cpp` 的 `sub.box = row->box`。
- P0-4：`skeleton_spec §3/§4/§5`、`measure_spec §5/§6`、`manual_review_spec §8`、
  `manual_review.md`、`m2_skeleton_review.md`（标已废弃）同步；
  `python/aiaomr_assess` 的 overlay 期望一并删除（`REVIEW_RENDER_NAMES` 去
  `annotations.skeleton.json`、`canonical_digest` 只 hash measure.json、smoke/报告/冲突清单不再提
  overlay，相关测试同步）。
- 回归：build 绿；ctest 6/6；assessment 7/7（P 479/346/111、V/hanabi 247 音）；
  gallery_time_sig_check PASS（88/88、12 变更点）；check_layers 只剩 P1 两项必拆。

### P0.5 已完成

- P0.5-1：`src/cli/tests/api/config_defaults_test.cpp`——4 份 toml（含 `[measure.rests]`）的
  `load_options` 必须等于空配置默认值（49 断言；cli 测试 target 链接四层并带 `AIAOMR_CONFIGS_DIR`）。
  为满足 parity 把 `PurifyOptions.target_tab_band_px` 默认值 0→76（与 toml 一致；CLI 本来就加载 toml，
  行为不变）。顺带修复 `Header::operator==` 被并进上一行注释导致 defaulted `==` 被静默删除的问题。
- P0.5-2：skeleton 新增 `string_count_mismatch`（后续系统 TAB 弦数 ≠ 首系统；只告警）；
  measure 在弦数不一致 abstain 时补 `tab_strings_mismatch` warning（abstain 语义不变）。
  现有语料 0 触发（gallery 30 系统、assessment 7/7 无新 warning）。
- P0.5-3：`src/skeleton/tests/api/dump_schema_test.cpp`——空结果字段表 + 1 系统 1 格的
  meta/systems/rows/measures/time/glyph_exclusions 字段与类型，并锁死 `time_sig_events` 不再有 `kind`。
- P0.5-4：`tools/check_spec_counts.py`——阈值字段数（138）/阈值组（8）/options（3）/
  toml 键（141）与 spec 数字互相校验；当前 PASS。
- 回归：ctest 6/6（skeleton 87 断言/8 用例）；python assessment tests 103 passed/5 skipped；
  assessment 7/7；gallery PASS；`python tools/check_spec_counts.py` PASS。

### 下一步

- P1：已完成 P1-1～P1-6（见下节）。
- P2 未开始。

## 9. P1 拆分记录（2026-11-21，行为不变）

拆分原则：纯搬移（阈值/判断顺序/警告文本/浮点表达式逐字保留），只做必要的跨 TU 声明头；
文件全部 ≤500 行，`tools/check_layers.py` 的 `LINE_EXEMPTIONS` 已清空。

| 原文件（行） | 拆分结果 |
|---|---|
| `src/skeleton/review.cpp`（1449） | P0 整文件删除 |
| `src/measure/staff/staff_symbols.cpp`（745） | `staff_symbols.cpp` 404 + `staff_common.*` + `stem_scan.*` |
| `src/cli/pipeline.cpp`（555） | `pipeline.cpp` 101 + `pipeline_stages.*` + `pipeline_measure_stages.cpp` |
| `src/skeleton/api.cpp`（1063） | `api.cpp` 237 + `api_json.cpp` 299 + `measure_cells.cpp` 359 + `api_meta.cpp` 216 + `api_internal.hpp` |
| `src/purify/stitch/system.cpp`（528） | `system.cpp` 216 + `system_seam.cpp` 327 + `system_internal.hpp` |
| `src/skeleton/system/marks.cpp`（1007） | `marks.cpp` 49 + `marks_common.*` + `marks_templates.cpp` + `marks_barlines.cpp` + `marks_ending.cpp` + `marks_navigation.cpp` |
| `src/skeleton/system/printed_chain.cpp`（1143） | `printed_chain.cpp` 121 + `printed_chain.hpp` + `printed_glyph.cpp` + `printed_number.cpp` + `printed_count.cpp` + `printed_chain_check.cpp` |

行为不变证据：同一输入（P/kletka + gallery 5 页）拆分前后 `skeleton.json`、`measure.json`、
`rests.json` 与 4 个阶段 review PNG 全部**逐字节一致**；gallery 拍号 88/88、12 变更点不变；
assessment 7/7、P 479/346/111、V/hanabi 247 音不变；ctest 6/6；python tests 103/5；check_layers 0 豁免。

## 10. P2 单源收口记录（2026-11-21）

已做（行为不变，dump schema 按计划收缩）：

1. `SystemHeader` 聚合字段（clef/key/time/header_right）删除：检测真相只剩逐行 `rows`；
   读取处改用 `first_staff_row()`（语义 = 首个 staff 行）与 `max_header_right()`（header 切线取行最大值），
   `meta.clef/key_changes/time_signatures` 结果不变。
2. `SystemLayout.staff_lines/tab_lines` 删除（纯首行副本，唯一消费是 dump 与自身赋值）；
   `skeleton.json` 的 `systems[]` 只保留 `index/page/band/deg/rows[]`，行线位在 `rows[].lines`。
3. `MeasureCrop.staff_box` 删除（零消费者，只有 dump 与赋值）；`tab_box` 保留（review 标注用）。
4. 契约注释 + spec 同步：
   - `skeleton/api.hpp`：`SystemRow` header 字段注明“检测 + dump/review 视图，语义真相在 meta”；
     `MeasureCrop` 明确分“measure 输入契约字段”与“dump/review 视图字段”。
   - `measure/api.hpp` + `measure_spec §1`：输入契约补 `staff_image/tab_image`，禁止字段补 `tab_box`。
   - `skeleton_spec §5`：记录 systems/measures 的新字段形态。
5. 测试随字段迁移：`dump_schema_test` 改用 `rows[]` 并断言旧字段不再输出；
   `test_staff_fixture` 从 `systems[].rows` 重建行线位、去掉 `staff_box`。

行为验证：同一输入（P/kletka）与 P1 基线对比——`measure.json`、`rests.json`、全部 review PNG
**逐字节一致**；`skeleton.json` 语义相等，差异恰好只有删除的
`systems[].staff_lines/tab_lines` 与 `measures[].staff_box` 三组键。
回归：ctest 6/6；assessment 7/7（P 479/346/111、V/hanabi 247 音）；gallery PASS（88/88、12 变更）；
python tests 103/5；check_layers 0 失败；check_spec_counts PASS。

保留（有意不删）：`MeasureCrop` 的 `staff_image/tab_image/staff_lines/tab_lines/tab_box` 是
measure 真实输入或 review 标注所需；`time_source` 仍被 dump/传播单测消费；courtesy 链路按 T5 保留。
