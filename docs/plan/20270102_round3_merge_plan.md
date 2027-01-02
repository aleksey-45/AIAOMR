# 第三轮文件收敛与档位治理计划（2027-01-02）

状态：实施与验收中（构建通过；测试进行中）。基线 `96f35d4f`（第二轮合并）。依据：task-18..22 审计中的第二批/条件项与档位摩擦建议。

## 1. 本轮范围

### 1.1 合并（B 类，单独提交）

| 层 | 项 | 预计 | 关键约束 |
|---|---|---|---|
| recognition | C5 `evidence/dump.hpp`+`dump.cpp`→`api.cpp`（evidence 目录消失）；C6 `prompt/render.cpp` 并入 `prompt/store.cpp`（或反向，保留 `prompt.hpp`；**不新建 prompt.cpp**） | 19→16 src；约 −28 行 | C5 测试只走 public dump/to_json；C6 保持 prompt.hpp 测试缝；`api.cpp` ~350 M |
| measure | P1-4 `slide_lines.{hpp,cpp}`→`slide_scan.cpp`（匿名）；P1-3 `internal/template_match.hpp` 测试专用 shim 清理（适配移入测试或改测公共 `scan_line_binary`） | −3 文件；约 −100 行 | `slide_scan` 约 520 → L；registry rule_id/evidence 需重建；template 清理需改 `test_glyph_match.cpp`，不保留生产兼容头 |
| purify | P5 `page_ops.{hpp,cpp}`→`image_ops.hpp`（声明）+`color.cpp`（实现） | −2 文件；约 −27 行 | 13 个 include 迁移；保留测试缝与共享契约；不新建头 |
| skeleton | P5 `api/row_detect.cpp`→`api/build.cpp`；P6 `system/marks/barlines.cpp`→`marks.cpp` | −2 文件；约 −37 行 | `build.cpp` 约 920（仍 L）；`detect_barlines` 保持外部符号/`marks.hpp` 测试缝；marks 可能升 M/L |
| CLI/assemble | `assemble/layout/score_meta.{hpp,cpp}`→`rhythm_internal.hpp`+`rhythm.cpp`；`cli/pipeline/write_command.cpp`→`core/options.cpp` | −3 文件；约 −29 行 | `rhythm.cpp` S→M；`options.cpp` M 内（约 475）；`write_command` 公共声明保留；CMake 测试源同步 |

合计约 **−13 文件 / −220 行**（314→约 301）。

### 1.2 档位治理（单独提交，不混入合并）

- `file_size_tiers.py`：未登记文件默认 S；只显式登记 M/L/X；删除 S 档全部条目。
- `check_layers.py`：未登记的 considered 文件按 S 检查上限（>300 仍失败并要求登记 M/L/X 或拆分）；保留重复/失效登记检查；更新工具帮助/注释。
- 文档：`file_size_tiers.py` docstring、AGENTS §3 与 §4、`docs/architecture/module_contracts.md` 等提到“必须登记 S/M/L/X”的口径改为“M/L/X 显式登记，未登记默认 S”；同步相关说明。
- 不改行数上限（S=300/M=500/L=1000），不改任何现有文件的合规性；不改阈值/px。

### 1.3 明确暂缓

- recognition 激进 7–8 文件方案；measure `rest_kind`/`summary` 等低优先项；其他未列入本轮的第二/三批候选。

## 2. 团队分工

| 任务 | owner | 写作用域 | 内容 |
|---|---|---|---|
| task-30 | audit-recognition | `src/recognition/**` | C5/C6 |
| task-31 | merge-measure | `src/measure/**`（含测试） | slide_lines + template_match |
| task-32 | merge-purify | `src/purify/**` | P5 page_ops |
| task-33 | merge-cli | `src/cli/**`、`src/assemble/**`（含 `src/cli/CMakeLists.txt`） | score_meta + write_command |
| task-34 | merge-skeleton | `src/skeleton/**` | row_detect + barlines |
| task-35 | lead | `tools/**`、`docs/**`、`build/tmp/**` | tier 默认治理、registry/证据、文档、构建/测试/基线、计划结果 |
| task-36 | verifier | 只读 | 独立复核（静态 + 终稿） |

队友纪律同上轮：只改本层；不得改 tools/docs/AGENTS；不构建/不测试；不新增源文件（本轮的 prompt 合并也并入现有 cpp）；保留外部符号/测试缝；报告删文件、最终行数、tier/registry/docs 需求。

## 3. 验证

- 基线：第二轮终验 8 套全过（510 cases/116,476 assertions），产物基线 `build/tmp/round2_final_sha256.txt`。
- 本轮完成后 8 套全过且逐项一致；`kletka` 216 产物对比（只允许计时差异）；重点 `test_glyph_match`（template 清理）、measure 全量（slide）、skeleton `barline_evidence`/`measure_m21_repeat_boundary`/`window_*`、recognition `provider/cache/parse/prompt/dump/serialize`、CLI `window_*`/`review_*`、assemble `rhythm*`/`track_*`。
- 门禁：`check_layers`（默认+strict）、`check_format`、`check_config_defaults`、`check_spec_counts`、`check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`、`check_units --strict`、`git diff --check`。
- registry：源码行号/`slide_lines` 的 constexpr 规则可能改名；`calibration_registry.py --build` 后 `--strict-evidence`，必要时 `--freeze`（预算只降不升）；阈值/px 数值不变。
- 构建：与上轮相同，用旧命令 + 当前 include 闭包生成受影响对象；不并发构建；新增源文件为 0。

## 4. 结果

- 状态：已完成验收（独立复核 PASS）。
- 实际生产文件/行数：基线 `96f35d4f` **314 文件 / 70,141 行 → 301 文件 / 69,903 行（−13 文件 / −238 行）**。两轮+本轮累计：382→301 文件，71,166→69,903 行（−81 文件 / −1,263 行）。
- 各层本轮：recognition 19→16 / −43 行；measure 76→73 / −108 行；purify 81→79 / −27 行；skeleton 48→46 / −30 行；cli 29→28 / −14 行、assemble 16→14 / −16 行（writers 9 不变）；共删除 13 个文件（8 `.cpp` + 5 `.hpp`），无新增源文件。
- 各项实测：recognition C5（evidence/dump.*→api.cpp）+ C6（prompt/render.cpp→store.cpp）合计 −43 / −3；measure P1-4 slide_lines.*→slide_scan.cpp + P1-3 template_match.hpp 清理（test_glyph_match 改直测 `scan_line_binary`）合计 −108 / −3；purify P5 page_ops.*→image_ops.hpp+color.cpp −27 / −2；skeleton row_detect.cpp→build.cpp + barlines.cpp→marks.cpp −30 / −2；assemble score_meta.*→rhythm_internal.hpp+rhythm.cpp −16 / −2；CLI write_command.cpp→options.cpp −14 / −1。
- 档位治理（独立提交 `9378b1d3`）：S 档 246 条显式登记全部删除；未登记文件默认 S；`check_layers` 仅保留 M/L/X 显式登记，未登记 >300 仍失败、重复/失效登记仍失败；AGENTS 与工具帮助同步；行数上限未变。
- 本轮 tier 变更：新增 M `src/assemble/layout/rhythm.cpp`(325)、`src/recognition/classify/prompt/store.cpp`(365)；删除 M `src/skeleton/api/row_detect.cpp`；新增 L `src/measure/staff/marks/slide_scan.cpp`(517，原 M)、`src/skeleton/system/marks/marks.cpp`(505)；删除文件均为默认 S 或已无 M/L/X 项；`check_layers` 默认+strict 通过。
- registry/证据：`calibration_registry.py --build` 重建；`slide_lines.kSlideResidualPercentileRatio` 随文件改名为 `slide_scan.kSlideResidualPercentileRatio`，已将 `calibration_registry_data.py` 的证据 override（derivation/owner/selection）迁到新 rule_id，避免丢失既有 C4 推导；`new_or_changed=1`（derived）、规则 498、threshold 136+measure 138 全字段不变、exempt 103、sample refs 186、`--strict-evidence` 通过、无需 `--freeze`；未改阈值/px（C4 不适用）。
- 文档：`recognition.md`（去 evidence、prompt 树、profile 序列化归 api）、`outline.md`（去 evidence 目录）、`module_contracts.md`（recognition evidence 行删除、shared 去 template_match、staff.marks 去 slide_lines、assemble layout 去 score_meta、skeleton api 去 row_detect）、`measure_spec.md`（template_match 说明、slide_scan）、`measure_parameters.md`（slide_scan 行号）、`skeleton_spec.md`（row_detect/barlines 归属、recover 已删）、`skeleton_parameters.md`（删除已不存在的 kMinStaffSpacingPx 行）、`docs/plan/20261217_remaining_items.md`（新文件登记口径改默认 S）、`glyph_match.hpp` 注释等。`outline.md` 文件清单同步按例外口径记录。
- 构建：当前 include 闭包 + 旧 deps 生成 115 个受影响对象、17 个链接；一次 `catch2.lib` 瞬时 LNK1181 后逐目标重链（`r3_link_9..17`）全部成功；`aiaomr.exe` 与 8 个测试 exe 时间戳 16:01:38–16:02:30。
- 测试：8 套 C++ 测试全过且与基线逐项一致，合计 **510 cases / 116,476 assertions**（common 21/256、recognition 29/361、purify 65/1,391、skeleton 88/92,362、measure 132/15,830、assemble 71/1,234、writers 34/493、cli 70/4,549；全部 exit 0）；新二进制上重跑。
- 产物：`kletka` 端到端 exit 0；216 个产物与 `build/tmp/round2_final_sha256.txt` 对比 **215 个 sha256 一致**；唯一差异 `dump/purify/report.json` 的 `duration_ms`（214.74→212.08）；13 条事件除耗时字段与输出路径外一致；stderr 一致。产物清单见 `build/tmp/round3_final_sha256.txt`。
- 门禁（全部 exit 0）：`check_layers --strict-submodules`、`check_format`、`check_config_defaults --quiet`、`check_spec_counts`、`check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`、`tools/assessment/check_units.py --strict`、`git diff --check`。
- 独立复核：task-36 只读复核静态实现/符号/tier/治理/registry/文档，结论 PASS；3 处低级别文档残留（measure_parameters 4 个行号、skeleton_spec 的 recover 旧描述、remaining_items 旧登记口径）已修，终稿确认 PASS。
- 未验证项/例外：本轮未跑 pytest 与 `make_expected.py --check`（未触及评估/测试数据）；`kletka` 为单样本 B 类行为等价基线，不含 review 图；`skeleton_parameters.md` 其余既有文档漂移未处理。
