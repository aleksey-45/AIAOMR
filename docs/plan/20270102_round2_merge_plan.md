# 第二轮文件收敛计划（2027-01-02）

状态：已完成验收（独立复核 PASS）。依据：只读审计 task-18..22（recognition / purify / measure / CLI+writers+assemble / skeleton）与上一轮 [20270102_file_merge_plan](20270102_file_merge_plan.md)。前置规则见 [AGENTS.md §3.7](../../AGENTS.md)（B 类纯结构重构）。当前基线为 `f72e4f91`（`f0ed5fec` 合并 + V/S 并行解码）。

## 1. 本轮范围（低风险第一批）

只做上一轮审计的“第一批”候选；全部 B 类，不改行为/输出/阈值/px/public API，不新增源文件。预计生产文件 **345→约 314（−31）**、约 **−450 物理行**；以完成后 `check_layers` 实测为准。

| 层 | 本轮项 | 预计 | 关键约束 |
|---|---|---|---|
| recognition | C1 `rows.{hpp,cpp}`→`parse.cpp`；C2 `fallback.{hpp,cpp}`→`api.cpp`；C3 `client_parts.hpp`+`provider_config.cpp`+`request_builder.cpp`→`client.{hpp,cpp}`；C4 `evidence/serialize.cpp`→`evidence/dump.cpp` | 27→19 src（−8 文件）；约 −93 行 | 0 测试 include 改动；`api.cpp` 300→约 310，S→M；2 条 constexpr 规则路径/rule_id 变化，lead 重建 registry/证据基线 |
| purify | P1 `p_flow.hpp`+`scroll_flow.hpp`+`video_flow.hpp`→`page_finalize.hpp`；P2 `system_rows.hpp`→`system.hpp`；P3 `row_pack.hpp`→`row_assembler.hpp`；P4 `normalize/denoise.{hpp,cpp}`→`image_ops.hpp`+`color.cpp` | −7 文件；约 −98 行 | 全部折入已有头/cpp，不新建头；P1 复用 `page_finalize.hpp`；不删测试缝头 |
| measure | P0-1 `staff_grid.{hpp,cpp}`+`symbols/ink.cpp`→`staff_symbols.cpp`（`NoteGrid` 声明进 `symbols/internal.hpp`）；P0-2 `flag_scan.hpp`+`stem_scan.hpp`→`symbols/internal.hpp`；P2-5 `audit/audit_frame.cpp`→`audit.cpp`；P2-6 `tab/digits/band.cpp`→`tab_digits.cpp` | −7 文件；约 −90～95 行 | `staff_symbols` S→M；保留 `tab_spacing`、`build_note_grid` 外部/测试缝符号；registry 行号刷新 |
| CLI/writers/assemble | 1 `window_review.{hpp,cpp}`→`pipeline_stages.{hpp,cpp}`；2 `writers/api.cpp`→`gp7/write.cpp`；3 `layout/rhythm_align.hpp`→`rhythm_internal.hpp`；4 `review_items.cpp`→`review_page_build.cpp`（`review_internal.hpp` 收窄） | −5 文件；约 −100 行 | `pipeline_stages.cpp` 421→约 556（M→L）；`write.cpp` S→M；`review_page_build.cpp` 495→约 780（M→L）；CLI 测试源列表同步；保住 `flag_review_item` 等测试缝 |
| skeleton | 1 `system/marks/templates.cpp`→`system/common.cpp`；2 `api/page.cpp`→`api/build.cpp`；3 `system/printed/internal.hpp`→`printed/chain.hpp`；4 `internal/row_order.hpp`→`api/internal.hpp` | −4 文件；约 −70 行 | `build.cpp` 595→约 735（仍 L）；`api/internal.hpp` 278→约 310（S→M）；`printed/internal.hpp` 测试 include 改 `chain.hpp`；registry 行号刷新 |

## 2. 明确暂缓（另案/需单独决策）

- measure：`slide_lines.{hpp,cpp}`→`slide_scan.cpp`（需接受 L 档与 registry rule_id 改名）、`internal/template_match.hpp` 测试专用兼容层清理（−69 行，需改测试）、`rest_kind.hpp`/`summary.cpp`。
- purify：`page_ops.{hpp,cpp}`→`image_ops.hpp`+`color.cpp`（13 个 include 迁移，条件项）。
- skeleton：`api/row_detect.cpp`→`build.cpp`（build 约 920）、`barlines.cpp`→`marks.cpp`（上一轮暂缓项）。
- CLI：`score_meta.{hpp,cpp}`（2 消费者共享头）、`write_command.cpp`；`main.cpp` 保留。
- recognition：激进 7–8 文件方案（需新建合并内部头、混合 curl/stub/thumbnail/prompt，高风险）。
- 治理改动：S 档默认值/改档摩擦（未登记默认 S、改档简化）另案，不与合并混做。

## 3. 团队分工

| 任务 | owner | 写作用域 | 内容 |
|---|---|---|---|
| task-23 | audit-recognition | `src/recognition/**` | recognition C1–C4 |
| task-24 | merge-purify | `src/purify/**` | P1–P4 |
| task-25 | merge-measure | `src/measure/**` | P0-1、P0-2、P2-5、P2-6 |
| task-26 | merge-cli | `src/cli/**`、`src/writers/**`、`src/assemble/**`（含 `src/cli/CMakeLists.txt`） | CLI/writers/assemble 4 项 |
| task-27 | merge-skeleton | `src/skeleton/**` | skeleton 4 项 |
| task-28 | lead | `tools/**`、`docs/**`、`build/tmp/**` | tier、registry/证据、文档、构建/测试/基线、计划结果 |
| task-29 | verifier | 只读 | 独立复核 |

队友不得改 `tools/file_size_tiers.py`、`tools/calibration_registry.json`、`tools/calibration_evidence_manifest.json`、`docs/**`、`AGENTS.md` 或其他层；需要改的 tier/registry/doc 在完成消息列出。队友不运行 cmake/ninja/构建/测试（lead 统一编译；本机 GLOB + 直接 cl 方式）；只读分析与静态自查；改过的 C++ 仅对自己文件 clang-format。

## 4. 验证

- **测试基线**：上一轮合并后 8 套全过（510 cases / 116,476 assertions），作为行为基线；本轮完成后 8 套全过且逐项一致。
- **必跑门禁**：`check_layers.py`（默认+strict）、`check_format.py`、`check_config_defaults.py`、`check_spec_counts.py`、`check_px_thresholds.py --strict`、`check_calibration_registry.py --strict-evidence`、`tools/assessment/check_units.py --strict`、`git diff --check`。
- **行为等价**：`kletka` 端到端 216 产物与上一轮 `build/tmp/file_merge_after_sha256.txt` 对照（只允许计时字段差异；并行解码已提交 HEAD，对比时注明）；重点 `review_relayout_writer_test`、`review_all_rows_test`、recognition `provider_test`/`cache_test`/`parse_test`/`prompt_test`、purify 全量、measure 全量、skeleton 全量。
- **registry/证据**：源码行号/少量 rule_id 变化后 `calibration_registry.py --build`，必要时 `calibration_evidence.py --freeze`（预算只降不升），`--strict-evidence` 通过；阈值/px 数值不变、C4 不适用。
- **构建**：当前 `build/ninja` 为旧生成物；沿上轮方式生成 scoped 重编命令（`all_commands_before.txt` 过滤已删源 + 当前 include 依赖闭包），直接 `vcvars64` + `cl.exe`/`lib.exe`/`cmake -E vs_link_exe`；不并发构建；CLI 测试源列表由队友更新，其余 GLOB 由重建命令覆盖。

## 5. 结果

- 状态：实施与验收中（代码/tier/registry/docs 完成；构建通过；测试进行中）。
- 实际生产文件/行数：基线 `f72e4f91` **345 文件 / 70,570 行 → 314 文件 / 70,141 行（−31 文件 / −429 行）**。相对上一轮合并提交 `f0ed5fec`（含其后 V/S 并行解码 +71 行）两轮累计：382→314 文件，71,166→70,141 行（−68 文件 / −1,025 行）。
- 各层本轮：recognition 27→19 / −85 行；purify 88→81 / −94 行；measure 83→76 / −80 行；skeleton 52→48 / −60 行；cli 32→29 / −68 行、writers 10→9 / −25 行、assemble 17→16 / −17 行（三组合计 −110）；其余层不变。删除 31 个文件（15 `.cpp` + 16 `.hpp`）。
- 各项实测：recognition C1–C4 −85 / −8 文件；purify P1–P4 −94 / −7（P1 −34、P2 −23、P3 −18、P4 −19；计划约 −98）；measure P0-1/P0-2 −60、P2-5 −12、P2-6 −8，合计 −80 / −7（计划约 −90～−95）；CLI/writers/assemble 1–4 −31/−25/−17/−37 = −110 / −5（计划约 −100）；skeleton 1–4 合计 −60 / −4（计划约 −70）。
- 文件档位：`file_size_tiers.py` 删除 18 条登记（15 已删 cpp + 3 已删独立头）、改档 6 条（recognition `api.cpp` S→M、measure `staff_symbols.cpp` S→M、skeleton `api/internal.hpp` S→M、cli `pipeline_stages.cpp` M→L、writers `gp7/write.cpp` S→M、cli `review_page_build.cpp` M→L）；`check_layers` 默认 + strict 通过。
- registry/证据：`calibration_registry.py --build` 重建并重生成 `docs/spec/calibration_registry.md`；阈值 136+138 条、规则 498 条不变，`new_or_changed=0`，`--strict-evidence` 直接通过，无需 `--freeze`。因 `system/marks/templates.cpp` 原被扫描器按文件名排除、并入 `system/common.cpp` 后其 3 个常量进入扫描：`kGlyphCanvasWidth`/`kGlyphCanvasHeight` 在 `calibration_registry_data.py` 新增为 format_invariant 豁免，`kTemplateBlurSigma` 原已在豁免名单、现于 common.cpp 生效；另 2 条既有豁免随文件移动改名（`kMaxRows`：`layout.rows`→`classify.parse`；`kMaxTokens`：`request_builder`→`client`）。constexpr 324→327 occurrences、exempt 100→103、sample refs 187→186；threshold 136 + measure 138 全字段不变、规则 498、`new_or_changed=0`、证据基线不变、无需 `--freeze`。属机械同步，非阈值/px 变更。
- 文档：`module_contracts.md`（recognition 去 layout、writers api、CLI review、measure shared/audit、skeleton api 等）、`outline.md`（recognition 目录、writers api）、`purify.md`、`measure_spec.md`、`skeleton_spec.md`、`skeleton_parameters.md`、`measure_parameters.md`、`chord_rules.md` 已同步；`outline.md` 的几行文件清单同步按上一轮同一口径记为 AGENTS §3.7 的文档同步例外。既有漂移（如 `skeleton_parameters.md` 的 `kMinStaffSpacingPx` 行、`skeleton_spec.md` 旧文件名）未处理，留待后续。
- 构建：用当前 include 闭包 + 旧 deps 生成受影响对象，直接 `cl.exe`/`lib.exe`/`cmake -E vs_link_exe` 重建 136 个对象、17 个库/可执行链接；一次 `catch2.lib` 瞬时 LNK1181 后逐目标重链全部成功。
- 测试：**8 套全部通过，且与基线逐项一致**：common 21/256、recognition 29/361、purify 65/1,391、skeleton 88/92,362、measure 132/15,830、assemble 71/1,234、writers 34/493、cli 70/4,549；合计 **510 cases / 116,476 assertions**；`kletka` 端到端 exit 0。
- 行为等价基线：`kletka` 216 个产物与上一轮 `build/tmp/file_merge_after_sha256.txt` 对比，**215 个一致**；唯一差异 `dump/purify/report.json` 的 `duration_ms`（216.19→214.74），属计时字段；其余 score_doc/`.gp`/`.musicxml`/JSON/PNG 全部一致。
- 静态门禁：`check_layers.py --strict-submodules`、`check_format.py`、`check_config_defaults.py`、`check_spec_counts.py`、`check_px_thresholds.py --strict`、`check_calibration_registry.py --strict-evidence`、`tools/assessment/check_units.py --strict`、`git diff --check` 全过。
- 未验证项/例外：未跑 pytest 与 `make_expected.py --check`（未触及 Python/expected）；`kletka` 基线不含 review 图（由 CLI review/window 测试覆盖）；`docs/architecture/outline.md` 的文件清单同步（recognition 去 layout、writers 去 api.cpp）按前轮同一口径记为 AGENTS §3.7 文档同步例外；`skeleton_parameters.md` 的 `kMinStaffSpacingPx` 行等既有文档漂移未处理；第三轮候选（slide_lines、template_match、page_ops、row_detect、barlines、score_meta、write_command、recognition 激进方案）明确暂缓；独立复核 task-29 终稿 PASS（无阻断问题）。
