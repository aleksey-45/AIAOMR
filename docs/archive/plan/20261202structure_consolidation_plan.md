# 目录收敛计划（子目录结构）

## 背景

文件拆分已经做过，但**子目录没有跟着长出来**：同一层里同时存在“35–49 个文件全平铺”和
“子目录里只放 1 个文件”两种极端。多数目录靠文件名前缀（`rest_*`、`mark_*`、`row_*`、
`cli_*`）表达子域，而不是靠目录，找东西只能 grep。

本计划只做**行为中性的目录/文件收敛**，不改接口、不改算法；验收是“ctest + P/V assessment
与收敛前逐项一致（status/计数/metrics）”。

## 现状审计（2026-12-02）

| 目录 | 子目录 | 平铺 |
|---|---|---|
| `src/measure/staff` | beam/ 5、head/ 5、symbols/ 5 | 35 |
| `src/purify/stitch` | system/ 7 | 24 |
| `src/skeleton/system` | lines/ 4、printed/ 6 | 16 |
| `src/measure/tab` | digits/ 5 | 10 |
| `src/cli` | tests/ 6 | 35 |
| `python/aiaomr_assess` | tests/ 18 | 49 |

反例：`src/skeleton/crop/`、`src/skeleton/measure_split/` 各只有 1 个文件。

## 规则

1. **子目录 = 子域**：≥3 个同族文件且需要独立内部头/测试缝才建目录；≤2 个文件合并回父目录。
2. 父目录平铺上限 ~15 个文件；超过按前缀族建目录。
3. 每层顶层固定 `api/ internal/ tests/`；子域目录内部头只许本子域 include。
4. 新增代码优先放进已有子域目录，禁止再造 `xxx_a.cpp / xxx_b.cpp` 兄弟。
5. 目录检查进 `tools/check_layers.py`：平铺文件数、单文件目录、`cli/` 业务依赖超限即 fail。

## 目标布局

- `src/measure/staff/`：`rest/`（rests/rest_candidates/rest_dots/rest_template*/rest_config）、
  `marks/`（accidental_*/connector_scan/dot_scan/staff_symbols*）、已有 `beam/ head/ symbols/`；
  顶层只留 staff_common/staff_grid/lines 等层内公共件。
- `src/purify/stitch/`：`row/`（row_assembly/row_coverage/row_dedupe/row_fragments/row_geometry/
  row_model/row_pack/row_pairing/row_residual）、已有 `system/`；顶层留 order/match/overlap/
  cut_plan/stitch 编排件。
- `src/skeleton/system/`：`marks/`（marks_*/barlines/ending/navigation/templates），已有
  `lines/ printed/`；顶层留 system 入口/preprocess/detect。
- `src/cli/`：`review/`（review_index/items/page/page_build/relayout/internal），其余按
  main/options/pipeline/write/measure 编排保留；`review` 渲染逻辑可再考虑下移成独立模块。
- `python/aiaomr_assess/`：`units/`（manifest/expected/truth 装载）、`run/`（cli_run/io/exe/
  prepare）、`eval/`（measure_*/rests_*/beam/flag/skeleton 指标）、`report/`（report_*/
  markdown/sections）；碎片模块合并（如 measure_truth.py/measure_truth_load.py/
  measure_truth_build.py 收进 `units/measure_truth.py`）。
- 合并单文件目录：`skeleton/crop`、`skeleton/measure_split` 归回父目录。

## 执行顺序（独立 refactor 提交，push 之后）

1. `refactor(purify): stitch 子域按 row/system 分目录，合并单文件模块` → ctest + assessment。
2. `refactor(measure): staff 按 rest/marks/beam/head 分目录` → 同上。
3. `refactor(skeleton): system 按 marks/lines/printed 分目录`。
4. `refactor(cli+python): cli/review 子目录 + assessment 四子包`。
5. `tools(check_layers): 目录规模与归属检查` + AGENTS §3.1 补规则。

每步只动一层、一次提交；`git mv` 保历史；CMake 是 `GLOB_RECURSE ... CONFIGURE_DEPENDS`，无需
逐个改源列表，但要 clean rebuild 避免 stale obj。

## 非目标

- 不改任何算法/阈值/接口；不顺手修 bug；不批量格式化存量代码。
- 不引入新的层或子模块，只调整层内组织。