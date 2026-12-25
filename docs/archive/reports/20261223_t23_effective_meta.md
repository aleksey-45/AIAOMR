# T23 逐轨/逐 staff 有效 clef/key 元数据与 dump（2026-12-23）

- 状态：**代码与测试就绪；lead 已构建 skeleton 并通过本任务 `effective_meta_test`**（当前仅 2 个
  T21 `key_signature` 测试失败，由 clef-key 修复中）；`aiaomr_assemble_tests`/T03/T30/T31
  全量回归由 lead 在 T21 修复后重建确认（本会话不 build）。
- 任务：task-22（T23）；写作用域：`include/aiaomr/skeleton/api.hpp`、`src/skeleton/api/**`、
  `src/assemble/evidence/**`、`src/assemble/layout/tracks/validate.cpp`、`src/skeleton/tests/**`、
  `src/assemble/tests/**`、`schemas/assemble/score_doc.schema.json`、`tools/file_size_tiers.py`
  （另经 lead 批准：`tools/check_layers.py` 公共头预算 490→510）。**未改** `src/skeleton/meta/**`
  （T20/T21 范围）、measure 层、writers、CLI、Python/expected/truth。
- 依赖/协调：T15 行元数据、T20 treble、T21 调号（`RowHeader.key_explicit/key_fifths` +
  `SignatureGlyph{row_index,kind,clef/fifths,confidence}` 契约不变；T21 仅加
  `Header.key_match_accept/key_match_min_margin`）、T18A/T18B/T18B-Consumer（model-track 按本
  任务冻结字段改 `tracks/model.*`、`assemble.cpp`、`rhythm.cpp`、`rows.cpp` 与测试）。

## 1. 冻结的字段/口径

### 1.1 逐行生效字段（复用 T15/T16 字段名，无新行字段）

`build_skeleton` 末尾（`finalize_meta` → `apply_signature_meta_changes` → 新增
`propagate_effective_meta`）把 `SystemRow`/`MeasureRow` 的以下字段从“header 检测证据”改写为
**生效写谱值**：

| 字段 | 语义（T23 起） |
|---|---|
| `clef` | 生效谱号 `bass/treble/unknown`（`MeasureRow`=本显示格；`SystemRow`=本系统首显示格） |
| `clef_explicit` | 生效谱号**已知**（bass/treble，含继承/首值）；`false` = unknown |
| `key_fifths` | 生效调号 fifths（`key_explicit=false` 时忽略，不作真值） |
| `key_explicit` | 生效调号**已知**（含继承/首值；`fifths=0` 是合法 C/Am）；`false` = unknown（≠0） |

- 原始 header 检测证据仍在 skeleton 内部 `RowHeader`/`HeaderRef`（`src/skeleton/internal/header.hpp`）；
  T15 目标选择 `assign_system_tracks` 在传播之前用 `RowHeader`，不受影响。
- `meta.systems[].rows[]` 与 `meta.measures[].rows[]` JSON 继续输出上述字段（值已是生效值；
  无需新 key 对象；T30/T03 对齐用 `meta.tracks`）。
- T17 `measure/internal/row_frame.hpp::row_meta` 原样复制 `MeasureRow.clef/key_fifths/key_explicit`
  到 `StaffRowSymbols` → **measure 层零改动**即把每格生效值交给 T18B-Consumer；`key_explicit=true`
  即可信已知键（含继承/首值/0），`false`=unknown。
- legacy 单 staff+TAB（`crop.rows` 全空）：不改写 `MeasureRow`（无 rows），`meta.tracks` 由全局
  `meta.clef/key/clef_changes/key_changes` 合成，`SystemRow` 首格生效值取全局曲线；旧 target-only
  路径（`TargetStaffMeta.legacy_curves=true` → `effective_clef/key`）完全不变。

### 1.2 传播规则（`src/skeleton/api/finalize.cpp::propagate_effective_meta`）

按 `(TrackId, staff)` 独立维护状态与 `meta.tracks`：

1. 轨道/staff 顺序 = `meta.systems[].rows` 首次出现自上而下（只收 `kind=staff` 且非空 track 的行，
   TAB/kNumber 行不进 tracks；`staff` 0 起）。
2. 系统首显示格：该行 `RowHeader` 证据（`SystemRow` 上已回填）若 `clef_explicit`/`key_explicit`
   才更新；系统内其它格由 `mid_measure_glyphs`（`detect_measure_signature_glyphs` 原始输出）
   按 `row_index→(track,staff)` 归属、按 x 序应用。
   - 已知字形门：`confidence >= 0.5`（T21 契约：1.0=已读出，含 ♮ 抵消后的已知 `fifths=0`；
     0.4=几何命中但读数不确定 → 不参与、不改变状态）。这是置信度语义判别，不是检测阈值。
   - `kKey` 的合法值 `-7..7`（含 0）；`kClef` 只接受 `bass/treble`（`unknown` 不改变状态）。
3. **首个已知值 = 初始**（不计 `change`）；之前未知格保持 unknown。`meta.tracks` 的 `clef/key`
   取首个已知值（`key` 空 = null）。后续与当前生效值不同才记 `change`，measure = **显示格 index**
   （与 `meta.clef_changes/key_changes`、T03/T30 一致）；与当前值相同/未知/低置信不记。
   同格多次变化折叠为该格最终值（回退到前值则撤销），保证每 (track,staff,kind) 每 measure 至多一条。
4. 变化字形应用到该显示格的生效值；不存在“系统内变化向后续系统反推”——后续系统无 explicit
   header 时继承。
5. 有效值回填：`MeasureRow`（每显示格，仅 staff 行）与 `SystemRow`（该行本系统首显示格的生效值，
   含该格 glyph）。

### 1.3 `meta.tracks` JSON 形状（T30 expected / T03 `signature_meta` 同形）

```json
"meta": {
  "time_signatures": [{"measure": 1, "beats": 4, "beat_type": 4}],
  "tracks": [
    {"track": "bass", "staves": [
      {"staff": 0, "clef": "bass", "key": {"fifths": -2, "major": true},
       "clef_changes": [{"measure": 12, "clef": "treble"}],
       "key_changes": [{"measure": 33, "fifths": 2, "major": true}]}
    ]}
  ],
  "string_count": 4
}
```

- `key`：`{"fifths": -7..7, "major": bool}` 或 `null`（unknown ≠ 0；0 是合法 C/Am）。
- `key_changes`：纯变化、显示格 index、`{measure, fifths, major}`，真实 `fifths=0` 可出现；
  `clef_changes`：纯变化 `{measure, clef}`（仅 bass/treble）。
- `time_signatures` 仍为顶层曲级 shared，不按轨各存，不写进 tracks。
- 旧的全局 `meta.clef/key/clef_changes/key_changes` 字段**保留**（legacy 目标路径/旧评估 fallback/
  T20 JSON 测试兼容）；`skeleton.json` schema_version 仍 1（additive 字段）。多轨系统的旧全局
  字段仍按旧规则取首 staff 行（仅兼容视图），逐轨真相在 `meta.tracks`。

## 2. 改动清单

| 文件 | 改动 |
|---|---|
| `include/aiaomr/skeleton/api.hpp` | `StaffMeta`/`TrackMeta` + `ScoreMeta.tracks`；`SystemRow`/`MeasureRow` 生效字段与 `ScoreMeta` 注释（budget 498→含 T21 后 504 非空行） |
| `src/skeleton/api/internal.hpp` | 声明 `propagate_effective_meta(result, mid_measure_glyphs)` |
| `src/skeleton/api/finalize.cpp`（S→M，78→479 行） | 保留 `finalize_meta`/`reorder_summary`；合并 T23 传播（原独立文件合并以保持 `src/skeleton/api` 平铺 ≤15 文件）；含 legacy 合成 |
| `src/skeleton/api/build.cpp` | `apply_signature_meta_changes` 后调用 `propagate_effective_meta`（+1 行） |
| `src/skeleton/api/json.cpp` | `meta.tracks` 输出（`key` null/object、clef/key_changes、staff 0 起）；旧 meta 字段不变 |
| `tools/check_layers.py` | skeleton 公共头预算 490→510（T23 + T21 字段；+约 2% 余量） |
| `tools/file_size_tiers.py` | `finalize.cpp` S→M；新增 2 个测试登记（S/M）；`effective_meta.cpp` 未成文件 |
| `schemas/assemble/score_doc.schema.json` | 描述补 T23 逐 staff 初始+变化/每小节生效口径；`key_changes.fifths` 允许 `integer|null`（缺省/null=unknown≠0，0=C/Am） |
| `src/skeleton/tests/unit/effective_meta_test.cpp`（新，M 档） | 4 个 TEST_CASE（见 §3） |
| `src/assemble/tests/unit/effective_meta_dump_test.cpp`（新，S 档） | 2 个 TEST_CASE（见 §3） |
| `docs/archive/reports/20261223_t23_effective_meta.md` | 本文 |

未改（经核对无需改或属他人范围）：`src/assemble/evidence/dump.cpp`（T18A/T20 已按 canonical
`tracks[].staves[]` 输出初始 clef/key/changes 与每小节 `StaffMeasure.clef/key`；T23 只需 consumer
喂入生效值）；`src/assemble/layout/tracks/validate.cpp`（已校验 `StaffMeasure` 与 `Staff` 初始+
变化一致、fifths 范围/升序、`key=null`/未知变更可表达；未新增更严校验以免破坏 legacy/旧测试）；
`src/assemble/layout/tracks/{model,rows}.{hpp,cpp}`、`assemble.cpp`、`rhythm.{hpp,cpp}` 与
`track_rows_test.cpp` 由 model-track 按冻结字段改（非本任务写入）；measure 层、writers、CLI、
`src/skeleton/meta/**` 未改。

### 2.1 T18B-Consumer（model-track，按本任务字段适配，简要）

- `TargetStaffMeta` 增 per-display `effective`；`resolve_target_meta` 从 `crop.rows` 目标行读生效
  clef/key（unknown 保留），`assemble.cpp prepare_crop`/`rhythm.cpp pitch_context_for` 用 per-display
  生效值（替换多行路径的目标初始常量）；legacy `legacy_curves=true` 仍走旧全局曲线。
- 非目标 `rows.cpp`：逐格 `StaffRowSymbols` 生效值 → `clef` 直接作为生效值（unknown 也是值）、
  `key_explicit` true=已知 / false=unknown；与当前不同即记 change（含 unknown→known / known→
  unknown，`KeyChange.fifths` 可空）；不再读 global meta。
- `build_canonical_tracks` 目标 `Staff` 初始/变化按 T23 effective 序列推导。
- 故意口径差异：canonical `Staff` 初始 = **首物理小节生效值**（leading unknown 保留 unknown，
  首个已知处记 change）；`meta.tracks` 初始 = **首个已知值**（lead 批准；领先 unknown 格保持
  unknown，首次显式/已知不算 change）。正常“首小节即已知”分数两者一致；T03 比较 skeleton
  dump（meta.tracks），不比较 score_doc。已在 §5 记录为已知边界。

## 3. 测试

### 3.1 `src/skeleton/tests/unit/effective_meta_test.cpp`（4 cases；lead 已跑通过）

1. **逐 staff 传播**：vocal(treble/2 → m2 clef 变化为 bass) + bass(bass/-2 → m2 key 1 → m3 key 0
   → m4 同格 2 再回 0 撤销) + 第二系统未重印继承；`key 0` 已知；低置信 `confidence=0.4` key 字形
   (fifths -4) 被忽略；断言 `MeasureRow` 每格生效值、`SystemRow` 首格生效值（含继承=known）、
   `meta.tracks` 初始/纯变化/显示格 index、旧全局 meta 不被改写；JSON `meta.tracks` 形状 +
   旧字段保留 + shared time_signatures + measures/systems 行生效值（`key_explicit`/`clef`）。
2. **首个已知=初始**：m1 未知、m2 由系统内 glyph 首次读出 → 初始无 change；vocal 在 m3 首次
   header 显式 treble/2 → 初始无 change；未知格 `clef_explicit=false/key_explicit=false`，
   tracks key 分别为 -2/2（不落 0）。
3. **从未读出的轨**：keys 双 staff 全程未知 → tracks `clef=unknown`、`key=null`（不是 0）；
   bass 显式 header `fifths=0` → key `{0}` 已知、`key_explicit=true`。
4. **legacy 合成**：`crop.rows` 全空 + 全局 `clef/key/clef_changes/key_changes` → `meta.tracks`
   1 轨/staff 0 与全局曲线一致；各系统 `SystemRow` 首格生效值（m2 key 1、m3 clef treble）；
   JSON 保留旧全局字段且 `measures[].rows` 仍空。

### 3.2 `src/assemble/tests/unit/effective_meta_dump_test.cpp`（2 cases；待 lead 构建 assemble）

1. **canonical 校验/JSON/roundtrip**：3 轨（vocal 非目标 treble→bass@2、D→C/Am@3；bass 目标
   Bb→0@2→unknown@3 + treble@3、key `null` 与 `fifths=0` 区分；keys 非目标 key 一直 null）；
   `validate_score` errors 空；`to_json` tracks/staves/measures 字段；`from_json` 往返保留
   treble/clef_changes/null key/0 change，二次 `to_json` 相等。
2. **dump(score_doc.json)**：`assemble::dump` 写盘 → `parse_json_file` 读回等于 `to_json`；
   逐 staff 生效 meta 可读回且 `validate_score` errors 空；临时目录清理。

### 3.3 现有回归（lead）

- lead 已确认：T23 skeleton 构建成功，`effective_meta_test` 通过；当前仅 T21 `key_signature`
  2 个失败待 clef-key 修复。
- 待 lead/T31：`aiaomr_assemble_tests`（含 model-track T23 consumer 用例与本文 dump 用例）、
  `aiaomr_skeleton_tests` 全量、T03 指标（expected `meta.tracks` vs 新 dump）、T30
  `make_expected.py --check`/pytest、staff truth 5/5、target-only GP5 golden、P/V 回归。
- 本会话未单独 build/run C++；所有新增/改动 TU 用 `g++ -fsyntax-only` 语法检查通过，
  `check_format`（本任务文件）、`check_layers --strict-submodules`（本任务目录/登记；
  当前唯一报错为 T21 未登记新文件 `src/skeleton/meta/key_match.cpp`）、
  `check_px_thresholds --strict`、`check_config_defaults`、`check_spec_counts`、
  `git diff --check` 通过。

## 4. 阈值 / C4 / px

- **无检测阈值/px 新增**：`kKnownGlyphMinConfidence = 0.5`（`src/skeleton/api/finalize.cpp`）
  是 T21 置信度契约的语义判别（`SignatureGlyph.confidence` 1.0=已读出 / 0.4=几何命中不可读），
  不是从样本调出的检测门；不改变任何识别判定，只决定变化字形是否进入有效 meta。
- px 新增 0；`check_px_thresholds --strict` PASS。
- T24 handoff：如 registry 扫描把 `kKnownGlyphMinConfidence` 视为常量规则，建议登记
  `cal.ce.skeleton.api.finalize.kKnownGlyphMinConfidence`（0.5，unit=confidence，
  owner=`skeleton.api`，derivation=T21 契约两档 1.0/0.4 的判别中点，selection_method=
  `semantic_confidence_discriminator`，非 measured 检测阈值）；若 registry 仅覆盖检测阈值则
  在报告中注明不适用。T24 重建 registry/freeze 时同步 `skeleton_parameters.md`/registry 文档。
- `tools/check_layers.py` 预算 490→510（504 非空行；T24 记录）；`tools/file_size_tiers.py`
  对应更新。

## 5. 未验证 / 已知边界（显式）

1. **T21 仍在修复**：本任务按约定消费 `RowHeader.key_explicit/key_fifths` + `SignatureGlyph`
   （confidence≥0.5；已知 `fifths=0` 通过 ♮ 抵消）。多行路径逐行 key 变化/known 0 依赖 T21
   的调号检测落地；legacy 轨迹（多数 P 单元）直接复制 T21 的全局 `meta.key_changes` 到
   `meta.tracks`。T21 完成后需重跑 skeleton 全量 + T03/T30 对账（go_go_maniac m178 `fifths=0`、
   night_dancer/tenshi extra changes）。
2. **T03 实际 dump 对齐**：本会话未跑 CLI/T03；`meta.tracks` 形状按 T30 expected/
   `signature_meta` 实现（单轨当前 16 单元 track=`meta.target_track`，plan_b 需实际运行带
   `--rows staff:guitar,...` 才会得到 target_track=`guitar`；lead 将用 e2e 核对）。
3. **canonical leading-unknown 口径**：见 §2.1；正常首小节已知时与 `meta.tracks` 一致；
   在“首小节未知、后续才已知”的边角，canonical `Staff` 初始为 unknown + 后续 change，而
   `meta.tracks` 初始为首个已知值。T30 的 expected 对 `meta.tracks` 首调口径；score_doc
   不做该对账；T31 文档需注明。
4. **混合页**（同页既有 legacy pair 又有 multi-row 系统）：`MeasureRow` 只存在于 multi-row
   系统；legacy pair 系统的 target 生效值由 `resolve_target_meta` 的 `SystemRow` 兜底读取
   （model-track 已实现），但 legacy pair 的 `crop.rows` 仍空、T17 仍不读其行；未以真实混合页
   验证（当前样本无此形态）。
5. **courtesy/终止提醒**：`SignatureGlyph` 无 courtesy 标记；T21 仍负责不把 courtesy 记为
   change（本任务只消费其输出，且低置信/同值不入变化）。
6. **真实整页/多轨 truth 缺口**：P 16 单元当前均 1 scope；其它轨 truth 未补齐（T30）；本任务
   只验证合成传播/JSON/canonical roundtrip，不宣称其它轨识别准确率。
7. **V/hanabi、Hello、P/V/S、GP5 golden** 未在本会话重跑（lead/T31 全量门禁）。
8. **`meta.clef/key` 旧全局字段**在多轨系统仍是首 staff 行视图，不保证等于目标轨；下游新代码
   必须用 `meta.tracks`/行生效字段（T17/T18B 已切）；T31 文档需明确废弃方向。
9. **plan_b 目标轨冲突（CP3/CP4 已知缺口，T31 记录；本任务不改策略）**：`P/plan_b` 是
   吉他（treble 谱 + TAB，manifest `instrument=guitar`），T30 expected 已冻结为
   `meta.tracks=[{track:"guitar", clef:"treble"}]`；但当前 T15 目标策略（有 TAB 时目标 =
   TAB 上方最近 kept staff，必须 `instrument∈{bass,省略}` 且 `clef==bass`）会拒绝
   `--rows staff:guitar,tab`（`target_unknown: target staff clef is not bass`），而 P 协议
   默认不传 rows 时推断行 instrument=unknown→按 bass 选目标，同样失败。本任务的
   `meta.tracks` 按 `meta.target_track` 输出（若实际运行能产出 guitar 则 track 对齐）。
   可选方案（未实现，需 lead/计划评审）：(a) 为单 staff+TAB 的显式 guitar/treble 目标开
   一条受控 legacy 兼容（T15 目标约束 + T18B/T19D target header 乐器/name/program +
   validate target=必须 bass 规则需同步，涉及 T15/T18B/T19 非本任务范围）；(b) 将 plan_b
   标为 dev-only/guitar-not-gated，不纳入 P 硬门，T30 expected 保持；不建议静默把 target
   改成 bass（会使 T30 track 对账失败）。lead 已确认先作为 CP3/CP4 缺口记录。
10. **assemble T23 测试**：model-track 的 `track_rows_test.cpp` T23 用例曾因测试期望写错
    （Bb2 写成 `{kB,-1,2,47}`，实际 Bb2 MIDI=46）失败一次；已由 model-track 修正测试
    （`{kB,-1,2,46}`），非传播/consumer 代码问题；其目标/非目标 clef/key changes 与
    pitch 拼写断言其余均通过（lead 构建）。

## 6. 交接

- **T21/clef-key**：继续只在 `src/skeleton/meta/**` + `tests/**` + `tools/file_size_tiers.py`；
  api.hpp 已含其 2 个 Header 字段（当前 504 非空行/预算 510）；`key_match.cpp` 需登记档位；
  全局 `meta.key_changes` 保持纯变化 + known 0；`meta.tracks` 的无变化/继承值来自
  `RowHeader.key_explicit`/glyph confidence——无需额外字段。
- **T24**：registry/freeze（含 §4 常量判定）；预算 510 记录；无 px 新增。
- **T30/T31**：`meta.tracks` 形状已按 expected 落地；实际 dump 对齐/plan_b track/leading-unknown
  口径/`skeleton_spec.md` §3.2/§5 的 rows 字段语义更新（rows[].clef/key 现为生效值，旧“header
  检测视图”表述需改）、`calibration_registry.md` 如登记常量。
- **T19B/lead**：target-only GP5 golden、T03/T30、P/V/S、assemble/skeleton 全套件重建回归。

## 7. 生产净行数（本任务，估算）

- `include/aiaomr/skeleton/api.hpp`：+约 27 行（StaffMeta/TrackMeta/ScoreMeta.tracks + 注释）。
- `src/skeleton/api/finalize.cpp`：78→479（+约 400；原 `effective_meta.cpp` 合并入此）；
  `internal.hpp` +5、`build.cpp` +1、`json.cpp` +约 36。
- `schemas/assemble/score_doc.schema.json`：+约 7 行（描述/类型）。
- 合计生产净增约 **+476 行**（含注释；`src+include`，不含测试/schema）。
- 测试新增：`effective_meta_test.cpp` 462 行 + `effective_meta_dump_test.cpp` 211 行 = **673 行**；
  tools（tiers/layers）另计。
- 未改 `dump.cpp`/`validate.cpp`/measure/writers/CLI/Python；未新增检测阈值/px。
