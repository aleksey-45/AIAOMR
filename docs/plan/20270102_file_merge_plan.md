# 文件合并与行数收敛计划（2027-01-02）

状态：已实施并通过验收（独立复核 PASS）。依据：四层只读审计（task-8..11，merge-cli / merge-skeleton / merge-measure / merge-purify）与 2027-01-02 的方案讨论；前置规则见 [AGENTS.md §3.7](../../AGENTS.md)（A/B/C 变更分级）。上一轮同类工作见 [20261221_file_merge_plan](../../archive/plan/20261221_file_merge_plan.md)（撤销行数驱动拆分）。

## 1. 目标与口径

- 目标：完成 18 组文件合并 + 3 项不靠合并的清理；全部属 **B 类纯结构重构**：不改行为、输出、事件、阈值/px、public API，不新增结构测试。
- 行数口径：`check_layers` 总行数（`splitlines()`，含空行/注释）；生产 = `src` + `include` 非 tests。当前基线：**382 文件 / 71,166 行**（`src` 366 + 公共头 16；`.cpp` 231 / 57,922，`.hpp` 151 / 13,244）；CLI 37 文件 / 6,802 行。
- 预估收益：18 组合并约 **−610～−670 行**、生产文件约 **−34**；3 项清理约 −70 行。实际见 §6：生产 −673 行 / −37 文件（382→345）；CLI 只合并/删除本层 5 个文件（37→32），writers 与 assemble 的减少另计。
- 文件目标：合并后优先 ≤ L（1000 行）；不新增 X 档。档位/删除登记由 lead 统一更新 `tools/file_size_tiers.py`；队友只报告。
- 不新增源文件：本轮只合并/删除；生产 `CMakeLists` 使用 GLOB，CLI 测试目标显式源列表需同步。

## 2. 本轮范围（全部实施）

### 2.1 主合并 18 组

| ID | 层 | 合并 → 目标 | 估算净减 | 关键依据 / 约束 |
|---|---|---|---:|---|
| M1 | CLI | `review/review_relayout.cpp` + `review_relayout_writer.cpp` → `review_relayout.cpp` | −80～−95 | 整批与增量共用翻页/items 放置；需抽共享 helper 才得此收益；`review_relayout_writer_test` 保 K=1/2/4 字节一致；约 620 行 L |
| M2 | CLI/writers | `gp7/zip.{hpp,cpp}` → `gp7/write.cpp` | −29 | `build_zip` 唯一消费者 write.cpp，无测试直接 include；write 约 264 S |
| M3 | CLI | `pipeline/pipeline.cpp` + `core/options.cpp` → `core/options.cpp`（删 `pipeline.hpp`） | −25 | `run_command` 仅 options.cpp 调用；CLI 前端定义/入口校验同段；options 约 406 M |
| M4 | assemble | `layout/validate.{hpp,cpp}` → `layout/assemble.cpp` | −18 | validate 是公共 API 薄转发，validate.hpp 无声明；assemble 约 589 L |
| M5 | assemble | `layout/tracks/rows.{hpp,cpp}` → `layout/tracks/model.cpp` | −35 | `apply_staff_rows` 仅 assemble 调用；同属 canonical track 装配；model 约 589 L |
| M6 | common | `review_draw.{hpp,cpp}` → `review_annotations.cpp` | −27～−29 | render helper 只被 annotations 用，共变 6；`review_item_kind_known` 声明移 `review/internal.hpp`；annotations 约 271 S |
| M7 | purify | `stitch/system/pages.cpp` → `stitch/system/band.cpp` | −33～−35 | 两文件互调（flush/place/band gap），4 个声明仅两 TU 用；band 约 495 M（距上限 5 行，后续可改 L） |
| M8 | purify | `normalize/orientation.{hpp,cpp}` → `p_flow.cpp` | −23～−25 | `orient` 唯一调用 p_flow；单调用 helper |
| M9 | purify | `crop/scroll_region.{hpp,cpp}` → `scroll_flow.cpp` | −18～−19 | `scroll_content_rect` 唯一调用 scroll_flow |
| M10 | purify | `evidence/serialize.{hpp,cpp}` → `evidence/dump.cpp` | −20～−22 | 同一批证据 JSON/PNG 写出，共变 5；3 个测试 include 改 `dump.hpp`；dump 升 M |
| M11 | measure | `staff/symbols/flag_bays.cpp` + `flag_internal.hpp` → `flag_scan.cpp` | −42 | `count_flag_bays` 唯一调用 flag_scan；内部头仅两 TU 用；flag_scan 约 495 M；registry `sr-083..085` 刷新 |
| M12 | measure | `api/tab_columns.cpp` + `tab_slide_binding.cpp` + `api/internal.hpp` → `api/read_measure.cpp`；`extended_slide_image` 从 `crop_input.cpp` 移入 | −67 | TAB 单格编排三件套，内部头仅本读取子模块用；read_measure 约 409 M；需更新 `module_contracts.md` |
| M13 | measure | `staff/symbols/staff_symbols_extra.{hpp,cpp}` → 拆回 `heads.cpp` 与 `stems_marks.cpp` | −49 | `refine_head`→heads、`detect_measure_signatures`→stems_marks，各无第二调用方；heads 约 465 M / stems_marks 约 344 M；registry/spec 引用刷新 |
| M14 | measure | `staff/head/verify.cpp` + `hollow.cpp` → `head/candidate.cpp` | −24～−30 | 两者都是 candidate 复核观察原语；`weighted_zncc_best` 保留声明（heads 也用）；candidate 约 630 L |
| M15 | measure | `staff/rest/rest_dots.cpp` → `rests.cpp` | −14 | `detect_rest_dots` 唯一调用 rests，无直接单测；rests 约 394 M |
| M16 | skeleton | `system/printed/{chain,chain_check,count,number}.cpp` → `printed/chain.cpp` | −50～−65 | 读号→计数→链校验是 `analyze_system` 连续三步、各唯一调用；`validate_printed_chain`/`number_scale` 保持外部符号；chain 约 445 M |
| M17 | skeleton | `system/marks/{ending,navigation}.cpp` → `marks.cpp` | −30～−35 | 两者仅 `detect_structure_marks` 调用，共用 text_band/tokens；marks 约 260 S；`detect_barlines` 留外部给单测 |
| M18 | skeleton | `meta/stacked_digits.hpp` → `meta_internal.hpp` | −25～−30 | 4 个消费者总一起 include 两头且互相 include；纯头整理；meta_internal 约 230 S |

### 2.2 非合并清理 3 项

- **C1** CLI 删除转发 shim `core/io.{hpp,cpp}`（−24）：两处调用改 `common::write_text_file`，清无用 include。
- **C2** CLI `review_page.cpp` 单小节符号循环改用 `append_staff_symbols`（−28）：与 `review_page_build` 同一套构造，`review_all_rows_test` 覆盖。
- **C3** skeleton 删除无人 include 的 `src/skeleton/internal.hpp`（−18）。

### 2.3 本轮明确不做

- `p_flow.cpp → api.cpp`（−32～−38；api 约 865 L 且 P 与 V/S 不对称，条件不成立）。
- `rest_config.cpp → config.cpp`（纯并只 −7；校验去重会改变坏配置错误文案，属 A 类，另案）。
- skeleton meta 大件合并（任两两 > L、多消费者/测试缝）与 meta 逻辑去重（另案，不靠合并）；marks 的 barlines 扩展、api/page、api/row_detect（可选/测试缝）。
- 已否候选：`rest_template + rests`、`candidate + scan`、`decision`、`seam_dedupe + sequence`、`system_seam + sequence`、`page_finalize`、`gpif + gpif_xml`、`musicxml + musicxml_plan`、`review_page + review_page_build`、`pipeline_measure_stages + pipeline_stages`、`canvas + items`、`glyph_split/glyph_window`、`staff_stage/measure_cells`。

## 3. 团队分工（团队模式）

| 任务 | owner | 写作用域 | 内容 |
|---|---|---|---|
| task-12 | merge-cli | `src/cli/**`、`src/writers/**`、`src/assemble/**`（含 `src/cli/CMakeLists.txt`） | M1–M5、C1–C2；只改本层代码/测试 include/本层 CMake |
| task-13 | merge-purify | `src/purify/**`、`src/common/**` | M6–M10 |
| task-14 | merge-measure | `src/measure/**` | M11–M15 |
| task-15 | merge-skeleton | `src/skeleton/**` | M16–M18、C3 |
| task-16 | lead | `tools/**`、`docs/**`、`AGENTS.md`、`build/tmp/**` | 基线、tier 登记、registry 重建、文档同步、构建/全量验收 |
| task-17 | verifier | 只读 | 合并完成后独立复核行为等价与残留引用 |

共享文件纪律：队友**不得**改 `tools/file_size_tiers.py`、`tools/calibration_registry.json`、`docs/**`、`AGENTS.md`、其他层文件；需要改的登记/文档/行号在完成消息里列给 lead。队友不运行 cmake/ninja（本机易卡；构建由 lead 统一调度，不并发构建）；可运行 `check_format`（仅改到自己文件）与静态 grep 自查。

## 4. 执行顺序

1. **基线（开工前，lead）**：记录 8 套 C++ 测试现有结果；跑代表性端到端并保存产物 sha256；记录 health 当前状态与既有失败（如 `test_training_export.cpp` 超档），作为行为等价对照。
2. **并行改码**：4 个队友按写作用域实施；每项保持行为不变，删文件/改 include，CLI 同步 `src/cli/CMakeLists.txt`；完成后报告删文件、行数、需 lead 处理的 tier/registry/doc 项。
3. **共享收口（lead）**：更新 `file_size_tiers.py`；重建 calibration registry 与行号引用；同步 `docs/architecture/module_contracts.md`、`docs/spec/*`；检查其它引用；必要时处理 GLOB/重配。
4. **构建与修复（lead）**：全量编译 8 套 + CLI（构建命令/重配办法见 §5）；编译/测试失败按 owner 回派或 lead 修。
5. **验收（lead）**：全套测试、health、layers/format/diff、基线产物对比；更新本计划 §6。
6. **独立复核（verifier）**：只读检查 diff、残留 include、档位/注册表/文档、行为等价证据；问题修复后再收口。

## 5. 验证与构建说明

- **完成后必跑**：8 套 C++ 测试（common/recognition/purify/skeleton/measure/assemble/writers/cli）全过；`check_layers.py`（默认 + `--strict-submodules`）、`check_format.py`、`check_config_defaults.py`、`check_spec_counts.py`、`check_px_thresholds.py --strict`、`check_calibration_registry.py --strict-evidence`、`git diff --check`。
- **行为等价**：B 类证据 = 受影响测试前后全过；写出/编排路径给最小基线（代表性产物 sha 前后一致）。M1/M7/M11/M12/M14/M16 风险较高，重点跑 `review_relayout_writer_test`、purify stitch、measure 全量、skeleton printed/multirest、CLI 全量；必要时对比 `kletka` 的 score_doc / `.gp` / `.musicxml` / review 产物 sha。
- **阈值/px**：本轮未改算法/阈值/px；C4 不适用。registry 因源码行号/3 个 constexpr rule_id 改名而 `--build` 重建；证据基线按 `--freeze` 刷新（补登旧基线漏项、预算只降不升），`--strict-evidence` 通过、`new_or_changed=0`；详见 §6。
- **构建环境**：`build/ninja` 的 `CMAKE_SUPPRESS_REGENERATION=ON` + 源文件 GLOB；删文件后需重配或重新生成编译/链接命令。直接 `cmake --build`/ninja 在本机可能卡住；现成 `build/tmp/build_commands_all.txt` 仅覆盖部分目标，lead 需按既有成功方式（`vcvars64` + `cl.exe`/`lib.exe`/`cmake -E vs_link_exe`）补全 8 套测试，或生成新命令。禁止并发构建；每个 target 只在独立步骤构建。

## 6. 结果

- 状态：已实施并通过验收（独立复核 PASS）。
- 实际生产净行数 / 文件数：**382 文件 / 71,166 行 → 345 文件 / 70,499 行（−37 文件 / −667 行，约 −0.94%）**。各层实测：purify 95→88 / −94 行；measure 93→83 / −192 行；skeleton 59→52 / −135 行；cli 37→32 / −150 行；assemble 21→17 / −48 行；common 22→20 / −27 行；writers 12→10 / −21 行；recognition 27→27 / 0 行；include 16 / 4,594 行不变。共删除 37 个生产文件（23 个 `.cpp` + 14 个 `.hpp`）。
- 单项实施结果（队友报告；最终以层实测为准）：CLI M1 −71 / M2 −21 / M3 −20 / M4 −17 / M5 −31，C1 −24 / C2 −36 ≈ −220；purify/common M6 −27 / M7 −33 / M8 −23 / M9 −15 / M10 −23 = −121；measure M11 −39 / M12 −53 / M13 −49 / M14 −37 / M15 −15 = −193；skeleton M16 −63 / M17 −36 / M18 −23，C3 −18 ≈ −140。主合并约 −596，低于计划下沿约 14 行（主要 M1 −71、M2 −21、M12 −53 低于估算）；加 C1–C3 约 −78 后估算 −674，最终实测 −667（差值来自 lead 集成修复与格式/命名空间调整）。
- 文件档位：`file_size_tiers.py` 删除 26 条登记（23 个已删 cpp + 3 个已删独立头）、改档 9 条（`review_relayout.cpp` S→L、`options.cpp` S→M、`assemble/layout/tracks/model.cpp` M→L、`evidence/dump.cpp` S→M、`flag_scan.cpp` S→M、`read_measure.cpp` S→M、`heads.cpp` S→M、`candidate.cpp` M→L、`printed/chain.cpp` S→M）；`check_layers` 默认 + strict 通过。
- registry/证据：HEAD registry 已有 498 条（136 threshold + 138 measure + 224 constexpr），当前仍 498 条；`threshold_rules`/`measure_threshold_rules` 全字段不变，`constexpr_rules` 仅 3 条随 `staff_symbols_extra`→`heads` 改名（值 1.05/2.05/0.028、单位不变），其余只有行号变化。HEAD 证据基线 490 条落后于 HEAD registry：`--build` 后 `--freeze` 刷新到 498 条（补登 10 条 HEAD registry 已有但基线漏登的规则 + 3 条改名；移出 3 条改名 + 2 条旧基线里已不存在的规则）。预算只降不升：uncalibrated 361→360、comment_only 17→16、owner/selection 377→375、px_exemptions 17→14、px legacy 58→55；`rules_total_baseline` 490→498 为补登。`calibration_registry.py --strict-evidence` PASS，`new_or_changed=0`，未改阈值/px、未新增阈值。
- 构建：因 `CMAKE_SUPPRESS_REGENERATION=ON` + GLOB，用 `ninja -t commands`/deps 生成增量命令，直接 `cl.exe`/`lib.exe`/`cmake -E vs_link_exe` 重建（156 个受影响对象、17 个库/可执行链接）并逐项修掉集成问题（`ReviewRowPager` using、`crop_input` include、`rests` include/命名空间、`detect_printed_chain` 的 `detail` 命名空间放错）；8 套 exe 均已更新。
- 测试：**基线与合并后均 8 套全过，结果逐项一致**：common 21 cases/256 assertions、recognition 29/361、purify 65/1,391、skeleton 88/92,362、measure 132/15,830、assemble 71/1,234、writers 34/493、cli 70/4,549；合计 **510 cases / 116,476 assertions**。`kletka` 端到端 exit 0。
- 行为等价基线：`kletka` 216 个产物中 215 个 sha256 完全一致（含 score_doc、`.gp`、`.musicxml`、skeleton/measure/staff JSON、alignment、 purify PNG 等）；唯一差异是 `dump/purify/report.json` 的 `duration_ms`（231.7→216.2），属计时字段。前后哈希见 `build/tmp/file_merge_{before,after}_sha256.txt`。
- 静态门禁：`check_layers.py --strict-submodules`、`check_format.py`、`check_config_defaults.py`、`check_spec_counts.py`、`check_px_thresholds.py --strict`、`check_calibration_registry.py --strict-evidence`、`tools/assessment/check_units.py --strict`、`git diff --check` 全部通过。
- 未验证项 / 例外：未跑 pytest 与 `make_expected.py --check`（本次未触及 Python/expected 数据）；`kletka` 基线未含 review 图（review 行为由 `review_relayout_writer_test`/`review_all_rows_test`/`review_publish_test`/`review_overlay_test` 等 CLI 测试覆盖，未另做 V review 基线 sha 对比）；`docs/reports/` 等历史文档中的旧文件引用保持历史不改；`docs/architecture/outline.md` 1 行文件清单（`zip.cpp`→`write.cpp` 含 ZIP）为必要同步，属 AGENTS §3.7 “未改 archive/outline” 的文档同步例外（只改文件列表，不改方向/结论）；M7 `band.cpp` 497、M11 `flag_scan.cpp` 498 贴近 M 档上限（500），后续增长需改 L 或再评估；独立复核（task-17）最终 PASS（无阻断问题；已按首轮意见刷新 registry/修正计划数字、记录 outline 例外）。
