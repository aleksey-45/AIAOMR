# 2026-12-25 禁止 glyph 模板自由拉伸：按 deg 锁定尺寸 + 缓存

- 日期：2026-12-25。
- 触发问题：V 类效果整体较好，但（a）空心符头仍有漏/错；（b）符尾被误检出成 8th rest。本轮修的是（b）暴露出的通用模板匹配缺陷，不是只为 V 加特判。
- 工作树说明：当前工作树含并行产品 WIP（类先行评估迁移、head/rest/key 等修改、文档/脚本更新）。本改动直接叠加在其上；未改动 WIP 既有行的语义，未碰 `assessment/`、truth、原图、archive。

## 1. 根因：固定长宽比字形被自由拉伸到候选框

旧实现（多处一致）：

```text
sx = candidate.width  / prototype.width
sy = candidate.height / prototype.height
resample(prototype, candidate.width, candidate.height)   // 两轴独立
```

候选 bbox 的**形状缺陷被拟合进模板**：细竖条/被裁断的局部/噪声被独立拉宽/拉高后仍可与原型高 F1。V/hanabi 的 4 个 8th rest 假阳性正好是符尾右下角被清掉 stem 后剩下的 8×29 细条：把 18×30 的 8th 模板压成 8×29 再算 binary F1 仍达 `.90–.92`，过旧 alt gate `.85/.75/.85`。

实测（旧复核产物，P/V review dump，deg 归一化）：

- V/hanabi 真 8th（6 个）：框 17–18 × 27，宽 `.93–1.06 deg`、长宽比 `.63–.67`、confidence `.950–.955`；
- V/hanabi FP 8th（4 个）：框 8–9 × 29，宽 `.47 deg`、长宽比 `.28–.31`、confidence `.896–.919`；
- 4 个 FP 的 rest box 全部落在同格已接受 flag box 的右下尾端（cells 25/37/58/68；例如 cell25 flag `[160,68,17,56]` vs rest `[169,95,177,124]`）；
- 旧 `rest_glyph_f1 actual=15 expected=11`、`rest_fabrication actual=4`；
- 全 P/V 8th 实际 dump（975 个，含 FP）按 deg：宽 p5/p50/p95 = `.93/.97/1.03`，高 = `1.55/1.63/1.68`，长宽比 = `.57/.59/.63`；窄 `<.65` 的集中在 hanabi 4 FP 及若干 V 单元疑似同类符尾误检。

**结论：模板匹配应只允许等比缩放；候选框不得参与决定模板的两轴尺寸。** 单纯排除 flag/清 flag 墨迹只是治标（依赖 flag 已检出；也不能修 accidental/key/clef）；不采用。

## 2. 改动

### 2.1 common：等比 API + 按 deg 缓存原型

- [glyph_match.hpp](</E:/Workspace/AIAOMR/include/aiaomr/common/glyph_match/glyph_match.hpp>)：新增 `resample_binary_template_uniform(tmpl, scale)`、`resample_soft_template_uniform(tmpl, scale)`；原自由 `(width,height)` 函数保留为通用几何工具（生产 glyph 分类不再调用）。
- [clef_acc_match.hpp](</E:/Workspace/AIAOMR/include/aiaomr/common/glyph_match/clef_acc_match.hpp>)、[binary_f1.cpp](</E:/Workspace/AIAOMR/src/common/glyph_match/binary_f1.cpp>)、[soft_zncc.cpp](</E:/Workspace/AIAOMR/src/common/glyph_match/soft_zncc.cpp>)：新增
  - `clef_acc_binary_prototypes_for_deg(deg)`
  - `clef_acc_soft_prototypes_for_deg(deg)`
  - 依据 `ClefAccPrototypeRecord.width_deg/height_deg`（原型 tight 源尺寸 @128/deg）与当前 `deg`，对每个原型用**同一 scale** 等比缩放；按 `lround(deg*1000)` 缓存（mutex 保护）；9 原型返回 flat `BinaryTemplate`/`SoftTemplate`，不再每候选重采样。
- 原 `match_binary_bank_at` / `match_soft_bank_at` / `soft_zncc_at` 等任意 `(w,h)` helper 标为 legacy/测试用；生产无调用。

### 2.2 rest（重点，直接修 V/hanabi 4 FP）

- [rest_template.cpp](</E:/Workspace/AIAOMR/src/measure/staff/rest/rest_template.cpp>)：
  - 新增 `rest_templates_for_deg(deg)`：11 个 rest 原型按 `deg/17`（源尺寸基准）**两轴同一 scale** 等比缩放，缓存为 flat `BinaryTemplate`；按 deg 缓存、mutex 保护。
  - `match_rest_class` 锚线路径：proposal 直接用 deg 锁定模板做 `scan_line_binary`；verifier 用各自锁定尺寸、**按中心对齐**评分，不再重采样到 hit w/h。
  - component 路径：每个候选框只提供中心；各 kind 原型按 deg 锁定尺寸中心对齐评分，**不再 `resample_template(..., box.width, box.height)`**；`kRestVerifyGate`/`kRestAltVerifyGate`/`kRestShortVerifyGate` 原阈值不变。
  - 新增 `eighth_rest_template_for_deg(deg)` 供 accidental 的 ♭-vs-rest 比较使用同一把尺。
- [rest_internal.hpp](</E:/Workspace/AIAOMR/src/measure/staff/rest_internal.hpp>)：暴露上述两个内部函数。
- `rest_template.cpp` 不再用 rows wrapper，直接用 `common::glyph_match::ShapeGate/passes`；移除每候选 rows↔flat 转换/重采样。

### 2.3 accidental

- [accidental_scan.cpp](</E:/Workspace/AIAOMR/src/measure/staff/marks/accidental_scan.cpp>)：
  - accidental 5 原型 (`sharp/flat/natural`) 改用 `clef_acc_binary_prototypes_for_deg(deg)`；`score_prototype` 按模板锁定尺寸 + 候选框中心对齐，不再拉伸到 `component.box`。
  - ♭ 与 8th rest 的 outscore 比较：用 `eight_rest_template_for_deg(deg)`，同一 deg 锁定 + 中心对齐。
  - 删除 `rest_glyph` rows/templ 旧依赖；不引入新阈值。

### 2.4 key

- [key_match.cpp](</E:/Workspace/AIAOMR/src/skeleton/meta/key_match.cpp>)：
  - `classify_key_glyph` 使用 `clef_acc_binary_prototypes_for_deg(deg)`；候选 run 只提供字形中心；每个 prototype 按自己的锁定尺寸在 band 内取 ROI（中心对齐、边界内 clamp），按 `lines` 清零模板落在谱线行的墨迹后做 binary F1。
  - 不再 `resample_binary_template(bank[i], w, h)`；保留 `key_match_min_width_deg` 门与所有 accept/margin 阈值不变。

### 2.5 clef（skeleton meta）

- [meta_shared.cpp](</E:/Workspace/AIAOMR/src/skeleton/meta/meta_shared.cpp>)：
  - `score_clef_candidate` 使用 `clef_acc_soft_prototypes_for_deg(deg)`；候选 box 只提供中心；每个 soft prototype 按自己的锁定尺寸在 gray 内取 ROI（中心对齐、clamp），对谱线行 `±clef_line_erase_pad_px(deg)` mask 后做加权 ZNCC。
  - 不再 `resample_soft_template(..., candidate.box.width, height)`；clef 接受阈值不变。

### 2.6 未改

- 符头模板：已是按 deg 缓存原生尺寸 + ±2px 平移搜索，**没有自由拉伸**，本轮未动。
- 未新增数值阈值/C4 条目/px 例外；形状门沿用旧 `.85/.775/.873`、`.85/.75/.85` 等。
  registry 仅因 `rest_template.cpp` 行号移动用 `tools/calibration_registry.py --build` 重建（C4 仍
  493 条：constexpr 221；无新 rule），并已通过 `--strict-evidence`。
- 未清 flag、不排除符尾、不按 V 特判。

## 3. 验证

（以下结果在本工作树当前并行 WIP 基线之下测得；WIP 本身仍有 5 个旧评估路径测试失败，
见 3.2/3.4；health 在本轮收尾后实测 7/7。）

### 3.1 直接效果：V/hanabi

本轮改前（旧 review）：`formal pass / gate fail`，rest_glyph_f1 actual=15 expected=11（tp=11 fp=4 fn=0），rest_fabrication=4，FP cells 25/37/58/68。

rest 锁定后单跑 V/hanabi review（之后又把同模型推广到 accidental/key/clef；全量 P/V 见 3.3）：

- **formal pass / gate pass**，`rest_glyph_f1 actual=11 expected=11 =1.0`、`rest_fabrication actual=0`、`rest_cell_exact=10/10`、`rest_coverage=10/10`；
- 实际 rest dump 仅 11 个真 rest（6 个 8th + 4 quarter + 1 whole），cells 25/37/58/68 全空；
- 真 8th confidence `.932–.934`（聚合模板尺寸略小于逐框拟合，但均远高于 `.85` gate），无 FN。
- **未清 flag、未按 flag 关系丢弃候选**。

### 3.2 自动化测试

- 构建：`cmake --build build/ninja --parallel 8` exit 0。
- 8 套件（fixture env，实际输出；397 cases / 17,198 assertions）：
  - common 20/3 全过；recognition 356/28 全过；assemble 1212/68 全过；writers 399/25 全过；cli 799/41 全过；
  - purify 1054/50：48 pass / 2 fail（`purify_rotation_recovery_test.cpp` 仍读取旧 `assessment/P/parade`）；
  - skeleton 881/62：60 pass / 2 fail（`tab_only_warning_test`、`tail_box_evidence_test` 读旧 `assessment/P/staff_gallery`）；
  - measure **12477/120**：119 pass / 1 fail（`test_staff_gallery_hollow.cpp` 读旧 `assessment/P/staff_gallery`）；
  - 以上 5 个失败与改前基线完全相同（WIP 评估目录类先行迁移未同步旧测试路径），本轮未新增失败。
- 新回归：`src/measure/tests/unit/test_staff_fixture.cpp` 新增
  `V/hanabi 8th rest 按锁定模板形态接受，符尾尾端不再误检`（147 assertions，pass）。
  为对齐当前 skeleton 布局，按 `tools/assessment/build_staff_fixtures.py` 的 `build_unit`
  刷新了 `build/tmp/staff_fixtures/V/hanabi`（69 cells，从当前 `expected/measure.json` 生成 truth）。
  用例守护真实行为：所有 truth 有 rest 的格 actual kind 计数必须等于 expected；旧 4 个符尾尾端格
  (25/37/58/68) 必须无 rest。fixture 的 `load_crops` 只重建单行线位（不重建 `MeasureInput.rows`），
  刷新后 cells 47/55 在单行 fixture 路径仍会各出 1 个 extra 8th rest，但当前真实 review 这两个格
  rests 为空（V/hanabi rest 11/11）；所以用例只守上述真实回归目标，不将 fixture 单行限制当产品行为，
  全格零 extra 由 3.3 的真实 review 覆盖。
- 已有 synthetic accidental/key/clef/rest 测试全部保持通过（`test_accidental_blsme`、`test_glyph_match`、
  `key_signature_test`、`treble_clef_test`、rest 相关 tests）；新 public common 等比 API 已由
  key/clef/accidental 的现有真值/合成测试实际执行。

### 3.3 全量 P/V review（`--until measure --formal --jobs 1`）

做了两次全量（本轮匹配代码相同；最终 exe 另含并行 WIP 小更新后重编，首次 exe `f30ff29e…`
mtime 2026-12-25T19:36:01，最终 exe `b182a093…` mtime 2026-12-25T20:16:15，两次结果逐 id 完全一致）：

- **formal：24 pass / 3 fail / 0 error**，与改前基线 24/3 完全一致：
  `P/seiza_ni_naretara`（slide `P/R/F1=0.800/0.271/0.405`、matched 16/20 vs expected 59；fabrication 2；
  rest_tab_clear 10）、`P/slur_tie_slide_stress`（purify smoke）、`P/parade`（measure.json 缺失，CLI exit 1）。
  这三项是改前既有失败，指标摘要未超出旧失败类别。
- **gate：14 pass / 13 fail**，较改前基线 13 pass / 14 fail **改善 1 项；zero gate regressions**。
  唯一改善：`V/hanabi` gate fail → **pass**（formal 仍 pass；rest_glyph_f1 11/11=1.0、
  rest_fabrication 0、rest_cell_exact 10/10、rest_coverage 10/10）。
  其余 gate fail 为既有 10 个 degraded（P/aitsura_zenin_dousoukai、P/black_shout、P/doukoukai、
  P/eternal_flame、P/go_go_maniac、P/parade_yorushika、P/plan_b、P/tenkyuu、P/yuushinron、
  V/tenshi_ni_fureta_yo）+ 3 个 formal fail（P/parade、P/seiza、P/slur）。
  V 6 单元 formal 6/6 pass；gate 5/6 pass（仅 V/tenshi 既有结构门 fail）。
- 按 instrument：formal bass 23/2、guitar 1/0、piano 0/1；gate pass bass 14、guitar 0、piano 0。
- 本轮审查：V/hanabi 的 4 个 FP 消失而 11 个真 rest 全保留；全量没有新的失败签名/指标回退。
- 耗时：首次 1329.1 s（期间 `build/tmp/wt_line_erase` 工作树 8-job 编译在约 19:52–20:02 争抢 CPU，
  **不能当性能 A/B**）；最终 exe 在无并行编译时复跑 **309.9 s**（与改前 jobs1 全量 306 s 同量级），
  仅记录为“整体墙钟未出现数量级回退”，不承诺倍数；性能边界见 §4。
  review 产物在 `assessment/review/report.{json,md}`（最终 exe sha 见上）。

### 3.4 health / 门禁（收尾后）

- `tools/check_format.py` exit 0（只对改动文件执行 clang-format）。
- `tools/check_layers.py --strict-submodules` exit 0；本轮修复：
  - `marks/accidental_scan.cpp` 改用 `internal/rest_glyph.hpp` 的 deg 锁定 eighth proposal 声明，
    不再从 marks 跨模块 include `staff/rest_internal.hpp`；
  - `tools/file_size_tiers.py`：`src/measure/staff/rest/rest_template.cpp` S→M（361 行）；
    `src/measure/tests/unit/test_staff_fixture.cpp` M→L（520 行）；无新增文件。
- `tools/check_config_defaults.py` exit 0；`tools/check_spec_counts.py` exit 0；
  `tools/assessment/check_units.py --strict` exit 0（ready=19 / dev-only=8）；
  `tools/check_px_thresholds.py --strict` exit 0（entries 74, legacy 58/58, 0 failures）；
  `tools/check_calibration_registry.py --strict-evidence` exit 0（重建后 C4 493：
  constexpr 221, calibrated 2 / comment_only 35 / uncalibrated 456；无新增阈值/px）。
- **health 7/7**；`git diff --check` exit 0（含并行 WIP 当前状态；本改动未引入空白错误）。
- 生产改动文件（src+include，非测试）：11 个；相对 HEAD 的该文件合计 +433/−159（含叠加在本工作树上的
  并行 WIP 行，不是本轮独占净行数）；无新测试文件，新增回归在既有 fixture 测试内 +56 行；
  文档/规格 +报告 +tier/registry 生成物另计。

## 4. 边界与未验证

- 未跑 C3 网格/多尺度；无新阈值，故未重建 C4 规则集（仅行号引用重建，见 3.4）。
- 当前并行 WIP 导致 5 个旧评估路径 fixture 测试失败（详见 3.2）与 `assessment`/`docs` 其它并行改动；
  这些不是本轮改动引入，不通过改语料/路径硬凑绿。最终 review 已对当前 exe 复跑通过一致性检查（3.3）。
- 性能：结构上消除了 rest/accidental/key/clef 的每候选模板重采样（只保留按 deg 缓存构建一次）；
  但本环境 concurrent WIP 下未做干净旧/新二进制 A/B profile，不承诺墙钟倍数。
- 符头模板、head 决策表、threshold gates 未改；没有清 flag/排除符尾/按 V 特判。
- 未做人工逐格全量复核所有 P/V；仅全量自动 review + 单元/真值回归。

## 5. 后续同步（2026-12-26）

- 头文件契约已同步为等比配方：`include/aiaomr/common/glyph_templates/clef_acc_templates.hpp`
  的物理尺寸注释不再写逐轴 `(lround(width_deg*deg), lround(height_deg*deg))`，改为「宽高共用同一
  scale = deg * 0.5 * (width_deg/src.width + height_deg/src.height)」并指向本报告。
- 补了 deg 锁定 API 的直接测试（`src/measure/tests/unit/test_glyph_match.cpp`）：9 个原型在
  deg = 8/16/20/33.3 下尺寸符合配方、宽高比与源一致、重复调用命中同一缓存、非法 deg 返回空。
