# 代码精简与收尾验证（2026-12-29，`13d9d72f` 之后）

用户要求：接手 oh-my-pi（omp）昨晚未提交的精简改动，补齐验证并提交，重建 HEAD 后回答“相比先前当前 HEAD 性能怎样”。
前置：`13d9d72f`（2026-12-28 22:17 死代码精简）、`64369699`（round 5 性能收尾）、`9794b1cf`（T4 system-direct 收尾）。

## 0. 结论

- **接手时状态**：HEAD 仍是 `13d9d72f`；工作树有 25 个未提交文件（最后修改 00:47），exe 为 00:28 构建的
  `44699760…`，**落后于源码**；没有报告或提交。omp 会话
  `~/.omp/agent/sessions/--E--Workspace-AIAOMR--/2026-12-28T16-04-53-671Z_01a2bd65-c727-7655-a0e9-7584a371167b.jsonl`
  （三轮：精简 `AGENTS.md` → 审计重复/繁重代码 → 继续审计）已做完编辑并跑了部分测试，但未做全量 8 套件、
  pytest、health 全项与输出对拍；它认为不存在的 `tools/check_units.py` 实际在 `tools/assessment/check_units.py`。
- **本轮**：核对 diff → 重建 WIP exe → 全量测试/health/对拍 → 修正 registry 行号漂移 → 写报告 → 提交为
  新 HEAD → 重建 HEAD → 同窗三 exe 性能 A/B。提交信息：
  `refactor: simplify duplicated validation, parsing and drawing code`（parent `13d9d72f`）。
- **规模**：精简本身 **25 文件 +387/−691 行（净 −304）**；其中生产 `src+include`（非测试）**22 文件
  +338/−599（净 −261 行）**、Python 2 文件 +40/−76（净 −36 行）、`AGENTS.md` +9/−16 行
  （64 行 / 16,033 B → 57 行 / 8,011 B，−50%）。另同步 2 个 calibration registry 生成文件（+3/−3，仅两处
  样本注释行号）；本报告与 `remaining_items` 记录不计入。
- **行为不变**：5 单元 out 1474 + review 100 文件 sha256 全部相同，仅 `dump/purify/report.json` 的
  `duration_ms` 不同（去掉后 JSON 相等）。8 套 C++ **480 cases / 115,214 assertions**、pytest
  **131 passed / 1 skipped**、health **7/7**、`git diff --check` 干净。无阈值/判定/truth/archive/outline 改动。
- **性能（同窗 2026-12-29 17:11–17:15）**：新 HEAD 相对旧 HEAD `13d9d72f` 基本持平（plan_b plain measure
  wall +0.6%、CPU +0.9%、peak −0.9%；kletka −1.4%；hanabi −0.8%；plan_b full −3.1% 但仅 1 对），
  **未发现精简带来的性能回退**。相对 T4 末 `9794b1cf`，round-5 收益同窗复现：plan_b plain measure
  wall −4.0%、中位 total −4.1%，kletka wall −2.7%，hanabi wall −3.1%。绝对秒数与昨日报告不同日不可直接比。
- **final exe**：`build/ninja/src/cli/aiaomr.exe`，`83AAAF0CFEED5AB1CF079CC4A0F9873847E5219B1B1361536F3D6EA205C5AF2C`
  （4,277,248 B；与提交前 WIP 构建同源）。旧 HEAD `13d9d72f` exe `FDAF7796437C…`、T4 末 `9794b1cf` exe
  `EA6278FE6177…`。

## 1. omp 三轮改动

| 轮次（本地时间） | 任务 | 主要产物 |
|---|---|---|
| 00:05–00:30 | 精简 `AGENTS.md`；审计“写得愚蠢繁重”的代码 | AGENTS 16,033→8,011 B；assemble 校验/解析去重、`options.hpp` 重复声明、`template_match` 死包装、Python `staff`/`signature_validation` |
| 00:30–00:34 | “剩下的也精简一下” | `row_ownership` 删 `Feat` + ledger 单遍扫描；CLI `finish_review_stage` |
| 00:35–00:47 | “继续审计，还有哪里写得愚蠢繁琐就精简一下” | glyph_match bank 共用、`json_type_name` 统一、flag bbox `point_bounds`、review 折线 helper |

三份助手总结的累计口径为 +387/−690（实际 `git diff --stat` 为 +387/−691）；其余细节以本报告代码与实际 diff 为准。

## 2. 精简清单

| 位置 | 问题 | 处理 | 净行数 |
|---|---|---|---|
| `AGENTS.md` | 按日期逐条堆叠历史条目 | 删历史条目，评估基线/发布说明指向 `assessment.md`、`CHANGELOG.md`、`docs/archive/reports/`；纪律、门禁、完成标准保持原样 | −7 行（16,033→8,011 B） |
| `src/assemble/layout/{validate.cpp,ticks.hpp,tracks/validate.cpp,tracks/validate.hpp}` | `valid_duration`、5 字段 lossy 计数、`append_lossy_reasons` 在 canonical 与 tracks 两条校验路径逐行复制 | `valid_duration` 归 `ticks.hpp`；`ValidationLossyCounts` 与 `append_lossy_reasons` 共用单份（`tracks/validate.hpp` 声明、`tracks/validate.cpp` 实现）；`note_range_check` 恒被忽略的 bool 返回值改 `void` | −41 |
| `src/assemble/evidence/dump.cpp` | v2 与 legacy 解析的 header、navigations、measure 公共字段完全重复 | 抽 `parse_header_text`、`parse_navigations`、`parse_shared_measure`；保留 v2/legacy 在 key/slurs/beats、是否校验对象上的差异 | −13 |
| `src/cli/core/options.hpp` | review 路径策略 4 个函数先声明一遍、下文又 inline 定义 | 删正向声明区，只留注释与定义 | −22 |
| `src/cli/pipeline/pipeline_measure_stages.cpp` | skeleton/staff/measure/purify 四处重复的 review 收尾块 | 抽 `finish_review_stage(stage, name, row_relayout)`；purify 不调用 `finish_row_relayout` 的原语义保留 | −18 |
| `src/measure/internal/template_match.hpp` | `to_rows`/`resample_template`/`score_at`/`passes` 四个兼容包装无人调用（测试只用 `scan_line`） | 删除 4 个包装并同步注释；`scan_line` 保留 | −43 |
| `src/common/glyph_match/{binary_f1,soft_zncc}.cpp`、`include/aiaomr/common/glyph_match/clef_acc_match.hpp` | 两个 bank 匹配各复制一套 `seen` 去重、候选遍历、top/second/margin 汇总 | 抽 `detail::for_each_candidate_kind` 与 `detail::accumulate_bank_match`，两 cpp 各减约二十行 | +1（含头文件 +50） |
| `src/{purify,skeleton,recognition}/config.cpp`、`src/measure/staff/rest/rest_config.cpp`、`include/aiaomr/common/api.hpp`、`src/common/json.cpp` | 4 个 config 各有一份 20 行 `actual_name(const Json&)`；子段 table 类型检查又各写一遍 | `json_type_name` 收入 `common/api.hpp` + `common/json.cpp`；子段类型检查移入 `validate_section` 内部 | −63 |
| `src/measure/staff/symbols/{flag_bays,flag_scan,flag_internal}` | 4 处逐点计算 bbox 的相同循环 | 抽 `flag_internal.hpp::point_bounds`，`flag_bays`/`flag_scan` 调用 | −16 |
| `src/common/review/items.cpp` | `flag`/`beam`/`slide`/`staff_tie`/`staff_slur`/`staff_slide` 各自重复 `PointF→cv::Point` 转换与 `cv::polylines` | 抽 `to_cv_points`、`draw_polyline`；合并 `slide` 与 `staff_*` 的相同绘制分支 | −15 |
| `src/purify/crop/row_ownership.cpp` | `compute_row_cut` 用 `Feat` 中间结构重复存 `Comp` 字段；ledger 行扫描后又整行重扫最大 run | 删除 `Feat`，`thick` 并入 `Comp`；ledger 行扫描一次写 `row_width[]` 并直接生成 `c.led`；`thick`/`core`/`thick_core`/ledger 宽度语义不变 | −31 |
| `python/aiaomr_assess/staff/staff.py` | `validate_staff_truth` 第二轮循环把符头贪心匹配整个重算一遍，只为得到 `hollow_matched` | `_match_heads` 直接返回 hollow 匹配数，删除重复循环 | −25 |
| `python/aiaomr_assess/core/signature_validation.py` | `_validate_tracks_shape` / `_validate_staves_shape` 的 staff 循环逐行重复 | 抽 `_validate_staves_list`；per-track 继承 `track_id`、legacy 读自身 `track` 字段的原语义保留 | −11 |

合计：25 文件 +387/−691（净 −304）；生产 `src+include` +338/−599（净 −261）。

## 3. 登记与文档同步

- **AGENTS.md**：只删历史条目、保留纪律/门禁/完成标准；`git diff --check` 通过。不涉及其他 spec 口径变化，
  `check_spec_counts` 通过。
- **calibration registry**：占位文件 `flag_bays.cpp`、`flag_scan.cpp` 因抽 helper 注释行号移动，
  `check_calibration_registry --strict-evidence` 报 `sample_references[79].line: 208 != 196`；
  执行 `python tools/calibration_registry.py --build` 后：
  - 仅 `tools/calibration_registry.json` 与 `docs/spec/calibration_registry.md` 变化；
  - 语义 diff 仅 `sr-080`（`flag_bays.cpp:208→196`）与 `sr-082`（`flag_scan.cpp:242→229`）两处行号；
  - **未改**任何阈值、规则值、证据、owner、C4 状态；`tools/calibration_registry_data.py` 无变化。
- **px**：`tools/px_threshold_manifest.json` 未改；`check_px_thresholds --strict` 为 69 entries / legacy
  **55/55** 通过；calibration evidence 的 `px_manifest_legacy=55/58` 基线未变。
- 本轮未改 `docs/spec/*_spec.md` 或参数表（没有阈值/字段/行为变化）。

## 4. 验证

### 4.1 测试（WIP 构建，17:16–17:20）

| 套件 | cases | assertions |
|---|---|---|
| common | 7 | 73 |
| purify | 65 | 1,389 |
| recognition | 29 | 360 |
| skeleton | 82 | 91,996 |
| measure | 130 | 15,255 |
| assemble | 73 | 1,251 |
| writers | 32 | 458 |
| cli | 62 | 4,432 |
| **合计** | **480** | **115,214** |

全部 exit 0；本轮未增删测试。pytest：`131 passed, 1 skipped in 4.91s`。

### 4.2 health 7/7 与 diff 检查

`check_format`、`check_layers --strict-submodules`、`check_config_defaults`、`check_spec_counts`、
`check_px_thresholds --strict`、`tools/assessment/check_units.py --strict`（dev-only=15 / ready=19）、
`check_calibration_registry --strict-evidence` 全部通过（registry 重建后重跑）；`git diff --check` 通过。

### 4.3 输出等价（旧 HEAD `13d9d72f` vs WIP）

- 旧 exe：`13d9d72f` 构建 `FDAF7796437C5803185CC7317E916C855BC0CCEEEAF5D2CBE6D469C3BB1829A0`；
  新 exe：WIP 构建 `83AAAF0CFEED5AB1CF079CC4A0F9873847E5219B1B1361536F3D6EA205C5AF2C`。
- 同一命令：
  `run --input <manifest images> --out <dir> --song <id> --until write --musicxml --class <P|V> --provider deepseek --dump --json --review --review-root <dir> --review-group <class>`
  （按 manifest 补 `--stitch-domain`/`--instruments`；review level 默认 full，dump level 默认 full）。
- 结果：

| 单元 | out 文件 | review 文件 | 实差异 | 仅 `duration_ms` |
|---|---|---|---|---|
| P/guitar/plan_b | 737 | 41 | 0 | 1（`purify/report.json`） |
| P/bass/kletka | 216 | 15 | 0 | 1（同上） |
| V/bass/hanabi | 232 | 16 | 0 | 1（同上） |
| P/piano/parade | 23 | 11 | 0 | 1（同上） |
| P/bass/night_dancer | 266 | 17 | 0 | 1（同上） |
| **合计** | **1,474** | **100** | **0** | **5** |

所有文件 sha256 相同；仅 `dump/purify/report.json` 的 `duration_ms` 不同，去掉该字段后 JSON 相等。对拍临时目录
`build/tmp/perf29/eq`（收尾时已删）。

## 5. 同窗性能 A/B（2026-12-29 17:11:43–17:15:40）

### 5.1 方法

- 均衡电源方案 `85d583c5`，无游戏进程，load 4–17；移除 `AIAOMR_THREADS`；`psutil` 20 ms 采样整个进程树 RSS
  作为 peak；CPU 为进程树 user+sys 累计；`total`/`skeleton`/`purify` 为 CLI `run.finished` 的 `timings_ms`
  中位数；wall 为外部计时均值。
- 三个 exe 同窗交替运行（每对按 `[prev, head, new]` / `[new, head, prev]` 交替）：
  `prev = 9794b1cf`（`EA6278FE6177…`）、`head = 13d9d72f`（`FDAF7796437C…`）、
  `new = 新 HEAD`（`83AAAF0CFEED…`）。
- plain：`--no-review --json`；full：`--until write --dump --dump-level eval --review --review-root <dir>
  --review-group <class> --review-level full`。
- 配置与对数：plan_b plain measure 2 对、plan_b plain `--until skeleton` 2 对、kletka plain measure 3 对、
  hanabi plain measure 2 对、plan_b full write 1 对。

### 5.2 结果（均值；total/skel/purify 为中位数 ms）

| 配置 | exe | wall s | CPU s | peak MB | total ms | skel ms | purify ms |
|---|---|---|---|---|---|---|---|
| P/guitar/plan_b plain measure | prev 9794 | 13.93 | 41.32 | 480.0 | 13,845 | 6,326 | 3,110 |
|  | head 13d9 | 13.36 | 40.63 | 465.4 | 13,278 | 5,992 | 3,004 |
|  | **new** | **13.45** | **40.98** | **461.2** | **13,362** | **6,092** | **3,103** |
| P/guitar/plan_b plain skeleton | prev 9794 | 9.73 | 22.35 | 357.2 | 9,657 | 5,719 | 2,814 |
|  | head 13d9 | 9.61 | 22.00 | 351.4 | 9,546 | 5,760 | 2,768 |
|  | **new** | **9.55** | **21.14** | **337.1** | **9,452** | **5,662** | **2,766** |
| P/bass/kletka plain measure | prev 9794 | 0.95 | 2.07 | 244.5 | 879 | 389 | 210 |
|  | head 13d9 | 0.93 | 2.17 | 241.9 | 856 | 366 | 207 |
|  | **new** | **0.92** | **2.12** | **242.5** | **859** | **364** | **206** |
| V/bass/hanabi plain measure | prev 9794 | 0.95 | 1.59 | 121.5 | 873 | 219 | 413 |
|  | head 13d9 | 0.92 | 1.81 | 113.5 | 857 | 209 | 406 |
|  | **new** | **0.91** | **1.60** | **107.7** | **853** | **211** | **402** |
| P/guitar/plan_b full write | prev 9794 | 24.16 | 71.75 | 630.3 | 24,076 | 6,678 | 3,297 |
|  | head 13d9 | 24.48 | 74.30 | 648.3 | 24,402 | 7,086 | 3,326 |
|  | **new** | **23.74** | **71.31** | **647.9** | **23,683** | **6,651** | **3,307** |

相对差值（均值为基准；负为更快/更省）：

| 配置 | new vs head wall / CPU / peak / total | new vs prev wall / CPU / peak / total | head vs prev wall / total |
|---|---|---|---|
| plan_b plain measure | +0.6% / +0.9% / −0.9% / +0.6% | −3.4% / −0.8% / −3.9% / −3.5% | −4.0% / −4.1% |
| plan_b plain skeleton | −0.6% / −3.9% / −4.1% / −1.0% | −1.8% / −5.4% / −5.6% / −2.1% | −1.2% / −1.1% |
| kletka plain measure | −1.4% / −2.2% / +0.3% / +0.3% | −4.1% / +2.8% / −0.8% / −2.3% | −2.7% / −2.6% |
| hanabi plain measure | −0.8% / −11.6% / −5.2% / −0.5% | −3.8% / +1.0% / −11.4% / −2.3% | −3.1% / −1.8% |
| plan_b full write | −3.1% / −4.0% / −0.1% / −2.9% | −1.8% / −0.6% / +2.8% / −1.6% | +1.3% / +1.4% |

### 5.3 结论

1. **新 HEAD vs 旧 HEAD `13d9d72f`**：纯去重精简，预期中性。实测 wall/total 差异在 ±1.5% 内（plan_b full
   的 −3.1% 只有 1 对，按噪声看）；skeleton 路径 CPU/peak 与 hanabi CPU 的下降在 2 对样本下也不足以断言收益。
   **没有可复现的回退，也没有可断言的性能收益。**
2. **旧 HEAD `13d9d72f` vs T4 末 `9794b1cf`**：同窗复现 round-5 的收益——plan_b plain measure wall
   −4.0%（13.93→13.36 s）、中位 total −4.1%、skeleton −5.3%；kletka wall −2.7%；hanabi wall −3.1%。
   plan_b full 的 +1.3% 在 1 对样本下属噪声，这也与 round-5 报告“full 噪声大”一致。
3. **新 HEAD vs T4 末**：plan_b plain measure wall −3.4%、中位 total −3.5%；plan_b skeleton peak −5.6%；
   kletka wall −4.1%；hanabi wall −3.8%；plan_b full wall −1.8%。
4. 绝对秒数不与 12-28 报告直接比较：昨日 round-5 报告（`8C334703`→`7A8C025B`）为 13.44→13.42 s，
   T4 报告为 10.61→12.10 s，命令/环境/窗口不同；本次结论以同窗三 exe 为准。短样本噪声约 ±1–4%，
   1–3 对不足以做统计显著性断言。

## 6. 保留未动与残余

- `src/purify/crop/row_ownership.cpp` 的 `compute_row_cut`（现约 1160 行单函数）：可读性最差的热点，但拆分要
  重设跨阶段状态与测试，本轮保持原状（只在函数内去 `Feat`、ledger 单遍扫描）。
- `src/assemble/evidence/dump.cpp` 的 enum name/parse 仍是 switch + if 链，表驱动收益低风险高，暂留。
- omp 未改、本轮也未改：`PurifyReport::degraded`、`PurifyReport::source_frames` 等上一轮保留项。
- 未验证/未做：未对全部 30 个 assessment 单元做输出对拍（本次覆盖 P/guitar、P/bass、P/piano 与 V/bass 共
  5 单元，含 16 页 plan_b 与多页 night_dancer）；未重跑 C3/C4 全量评估（无阈值/truth/判定变更，仅跑 health
  与 pytest/单元测试）；性能为 1–3 对、load 4–17 的短样本，未做多次重复或统计检验；未新增测试（无行为变化）。
- 本轮临时证据（三 exe 副本、对拍输出树、基准日志/脚本、gate 日志、omp 会话导出）在收尾时删除；`build/tmp`
  只保留 `staff_fixtures` 与空 `temp`。

## 7. 复现

```powershell
# 构建与测试（WIP / HEAD 同源）
cmake --build build/ninja --target aiaomr aiaomr_common_tests aiaomr_purify_tests `
  aiaomr_recognition_tests aiaomr_skeleton_tests aiaomr_measure_tests `
  aiaomr_assemble_tests aiaomr_writers_tests aiaomr_cli_tests -j 20
# 8 个 exe：build/ninja/src/<layer>/aiaomr_<layer>_tests.exe
$env:PYTHONPATH = "python"; .\.venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests -q
# health 7 项
.\.venv\Scripts\python.exe tools\check_format.py
.\.venv\Scripts\python.exe tools\check_layers.py --strict-submodules
.\.venv\Scripts\python.exe tools\check_config_defaults.py
.\.venv\Scripts\python.exe tools\check_spec_counts.py
.\.venv\Scripts\python.exe tools\check_px_thresholds.py --strict
.\.venv\Scripts\python.exe tools\assessment\check_units.py --strict
.\.venv\Scripts\python.exe tools\check_calibration_registry.py --strict-evidence
git diff --check
```

等价性命令见 §4.3；性能命令见 §5.1（临时脚本已删，结果保存在本节表格与历史会话记录）。
