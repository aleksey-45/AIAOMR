# 2026-12-25 低价值测试删除审阅与执行

- 日期：2026-12-25（Asia/Shanghai）。
- 基线：`7ade3e72` + 当前未提交工作树（并行修复中的 C++/测试改动）。本报告记录审阅快照与 lead 随后执行的高置信删除；其他并行 WIP 未纳入、未改动。
- 范围：全部 C++ 测试 8 套件（`src/*/tests/**`，审阅时点约 386 cases，另有并行新增）与 Python `python/aiaomr_assess/tests` 的 19 文件 / 110 test items；tools 协议无测试。
- 方法：上网查阅测试设计/测试气味资料 → 提炼标准（见证据 `principles.md`）→ 6 个只读子审阅（writers/assemble/common、measure、skeleton、purify/recognition、cli、Python）+ lead 复核并执行高置信删除。逐文件证据在 `docs/reports/20261225_test_deletion_review_evidence/`。
- 工作树有并发改动：审阅中又有新测试/修复写入（如 `test_tight_chord_recovery.cpp`、`test_rest_decision.cpp`、新 fixture）。这些新回归按“不删”处理；执行后的套件计数也含这些 WIP 测试，不能当作已提交基线。
- 原则：**只删“测试本身不守真实行为”的部分；不按数量 KPI 删，不删真实 bug 回归/阈值边界/输出契约/strict-lossy/安全拒绝。**

## 0. 上网资料与本次采用的口径

外部资料只作原则参考；本仓库 `AGENTS.md` §2.1 的测试纪律与真实失败历史优先。

| 来源 | 对本次删除的用法 |
|---|---|
| Kent C. Dodds, *Testing Implementation Details*（2020-08-17）：实现细节是使用者不会用/看/知道的东西；测它会造成重构误报（false negative）而真坏时仍过（false positive）<br>https://kentcdodds.com/blog/testing-implementation-details | 不测纯 helper 中间步骤/常量表/默认值镜像；测试应接近真实调用路径 |
| Google Testing Blog, *Testing on the Toilet: Test Behavior, Not Implementation*（2013-08-05）<br>https://testing.googleblog.com/2013/08/testing-on-toilet-test-behavior-not.html | 断言应守护用户可观察行为/契约，而非内部写法 |
| Microsoft Learn, *Unit testing best practices for .NET*（更新 2026-11-06）：验证 public-facing 行为；通常不直接测 private 方法；高覆盖率不是质量目标，过度追覆盖率收益递减<br>https://learn.microsoft.com/en-us/dotnet/core/testing/unit-testing-best-practices | 删除“表值/默认值写对但接线坏也能绿”的测试；保留 public API/e2e/错误路径 |
| Martin Fowler / Ham Vocke, *The Practical Test Pyramid*（2018-02-26）：不绑死实现；在最低合适层测，避免跨层重复；别让测试比生产更难维护<br>https://martinfowler.com/articles/practical-test-pyramid.html | 跨套件重复时删弱的那份；低层算法单测仍保留（本仓库分层 OMR，低层几何/模板是产品行为） |
| Martin Fowler, *Is TDD Dead?* Episode 4 “Costs of Testing”（2014-05-27）：Kent Beck 的 **delta coverage（增量覆盖）**——零增量覆盖的测试应删，除非用于沟通；同一件事多种方式测是耦合；只测可能坏的东西<br>https://martinfowler.com/articles/is-tdd-dead/ | 核心判据：已有更强/等价覆盖的测试/断言才删；整 case 删除必须有“谁已覆盖、删后哪类错误会漏”证据 |
| 测试气味：Assertion Roulette / Eager Test / Lazy Test / Duplicate Assert / Test Code Duplication<br>https://dl.acm.org/doi/fullHtml/10.1145/3463274.3463335 | 只作精简/合并信号；有真实回归价值的测试保留 |

落到本次：**“断言常量/默认值/名称映射/注册表/库确定性、零增量纯函数 smoke、旧 schema 重复 miss 路径、被等价 e2e 覆盖的重复 smoke、never-executed 的旧 fixture smoke”优先删；真实几何/阈值/边界/错误/输出/安全一律保留。** 详细标准见 [principles.md](20261225_test_deletion_review_evidence/principles.md)。

## 1. 本轮已执行的高置信删除（27 个测试文件；净 −372 行）

`27 files changed, 11 insertions(+), 383 deletions(-)`，净 **−372 行物理行**；整删 **5 个 C++ TEST_CASE + 1 个 Python test**。不删文件，因此无需改 `file_size_tiers.py`/重配 CMake。

### 1.1 整删的 TEST_CASE / test item（6 项）

| # | 文件 / 测试 | 行数 | 类别 | 为什么可删（谁已覆盖；删后风险） |
|---|---|---|---|---|
| 1 | [review_write_test.cpp](../../../src/common/tests/unit/review_write_test.cpp) `A9: annotations=false 只写 PNG，不写 annotations.json`（3 assertions） | −1 case / −9 行 | 跨套件重复 | `cli/tests/api/review_publish_test.cpp` 的 `write_single_measure_review` 走同一个 `common::write_review(..., {true,false})`，同样断言 PNG 存在、无 annotations；只删 common 这份（CLI 当前 WIP 不删）。 |
| 2 | [serialize_test.cpp](../../../src/recognition/tests/api/serialize_test.cpp) `instrument names roundtrip and transposition table matches plan §3.2` | −1 case / −44 行（含迁移 4 行） | 名称映射/默认值表镜像 | 表驱动枚举 15 个 instrument 名称往返 + 移调默认值。行为边界由同文件 `resolve_track_layout`（bass 隐式 -12、other 显式 5、alto 默认 -9、sax/drums 拒绝）与 skeleton 目标测试覆盖；`resolve_transpose_semitones` 的显式覆盖 4 条（sax 无值、sax -9、other 5、trumpet 3）已迁入 `default track layout` 用例，不丢。风险：不再逐项冻结移调默认数值；若把 §3.2 视为领域契约需另设数据测试。 |
| 3 | [cache_test.cpp](../../../src/recognition/tests/unit/cache_test.cpp) `cached profile with stale schema is a miss and is never upgraded` | −1 case / −20 行 | 同 miss 路径重复 | 与保留的 `cached profile from schema 2 (rows only) is a miss and has no row_plan` 都先缺 `row_plan` 走同一 miss；schema 拒绝本身由 `serialize_test` 的 `validate_profile` 直测。删掉 v1 数据与 helper `stale_cache_text`。 |
| 4 | [audit_test.cpp](../../../src/measure/tests/api/audit_test.cpp) `audit: 已知漏检裁片只统计像素` | −1 case / −37 行 | env 不可达旧 dev fixture smoke / 近似恒真 | `AIAOMR_MEASURE_AUDIT_FIXTURE_DIR` 全仓仅本测试使用且未文档化，标准运行恒 `SUCCEED` 跳过；断言只是空检测输入 `>0`。保留 `P/kletka`、`P/night_dancer` 两例真实 audit 行为。风险：删掉唯一显式“residual>0”正向断言；CASE2 仍约束 `<0.25`、CASE3 守“前后指标不变”。 |
| 5 | [staff_dump_test.cpp](../../../src/measure/tests/api/staff_dump_test.cpp) `staff dump: 同输入连写两次逐字节一致` | −1 case / −23 行 | 库确定性（同前轮已删 recognition dump 确定性先例） | 同 `make_symbols()` 连写两次比 `read_bytes`，测的是 JSON 序列化库稳定输出而非产品行为；保留同文件 staff.json schema/计数/字段契约。同时删独用 `read_bytes` 与 `<fstream>/<iterator>`。 |
| 6 | [test_signature_metrics.py](../../../python/aiaomr_assess/tests/test_signature_metrics.py) `test_compare_signature_meta_pure_interface` | −1 test / −10 行 | 零增量纯函数 smoke | 生产唯一路径是 `_signature_metrics→compare_signature_meta`；同文件 `test_legacy_global_meta_splits_clef_key_time_and_keeps_merged_gate` 经该路径已断言 `mode=="legacy"`、clef/key/time pass 与 scope；major 不评由另一测试覆盖。删直接 import。 |

### 1.2 断言/SECTION 级精简（不删整 case；合计其余约 −300 行）

| 区域 / 文件 | 删了什么 | 依据 / 已有覆盖 |
|---|---|---|
| [serialize_test.cpp](../../../src/recognition/tests/api/serialize_test.cpp) | 新增 19 乐器 `added[]` 注册表循环（每件 6 断言，−29 行 / −114 运行时断言）；`default_staves` 8 条（−8 行）；原名称/默认值表整例见 1.1 | 新增乐器分支已由 `resolve_track_layout` 的 alto/other/sax/drums 与 `default_staff_kinds` 显式轨迹覆盖；`default_staves` 当前生产零调用，实际默认由 `default_staff_kinds` 覆盖。保留别名、fretted/TAB 调弦、GM program。 |
| [test_decision_trace.cpp](../../../src/measure/tests/unit/test_decision_trace.cpp) | 删两段“连写两次逐字节一致”+ 独用 `read_bytes`（−23 行 / −4 断言）；保留 schema/字段/预算/json=false 契约 | 同 staff_dump 确定性先例；trace 输出契约仍保留。 |
| [rest_config_test.cpp](../../../src/measure/tests/api/rest_config_test.cpp) | 删 `types` 已移除槽位 SECTION（−9 行 / −3 断言）；改标题/注释 | 与紧邻“未知 rests 键”走同一 `kGlobalKeys` 未知键分支；保留未知 rests 键与未知 `[measure]` 顶层键。 |
| [test_glyph_match.cpp](../../../src/measure/tests/unit/test_glyph_match.cpp) | 删 `mt::score_at` / `mt::resample_template` 与 common 等值镜像循环（−16 行） | 保留非连续 `cv::Mat` + 旧 nested rows 的兼容 `scan_line` 真实调用面；真实调用由 rest/accidental e2e 覆盖。 |
| [purify_systems_api_test.cpp](../../../src/purify/tests/api/purify_systems_api_test.cpp) | 删 3 条内部 `detail::has_systems(...)` 直测 | 保留 `page.systems/layout/rows` 与落盘 `systems.json` 等 public/文件契约；内部 helper 布尔不是行为。 |
| [system_merge_test.cpp](../../../src/purify/tests/unit/system_merge_test.cpp) | 删 `merge_confidence <= 1.0`（被同段的 `< 1.0` 蕴含） | 保留 `>0.0` 与 `<1.0` 真实边界。 |
| [systems_from_purify_test.cpp](../../../src/skeleton/tests/unit/systems_from_purify_test.cpp) | 删 `deg_estimated=false`、`merged_from.empty()`、`merge_confidence==1.0` 三条默认值复述 | 输入/输出默认同值；保留 from_purify/band/rows/warning 行为断言。 |
| [measure_split_thin_right_edge_test.cpp](<../../src/skeleton/tests/unit/measure_split_thin_right_edge_test.cpp>) | 删 3px 宽右末线对照 SECTION（−15 行 / −7 断言） | 普通 3px 补线由 `measure_split_system_edge_test` 覆盖，thin 边界由本文件 1px section 覆盖。 |
| [multi_staff_target_test.cpp](../../../src/skeleton/tests/unit/multi_staff_target_test.cpp) | 删 violin+TAB 的 `target_not_bass` 重复块（−7 行 / −2 断言） | 同一 `targets.cpp` 守卫已由同文件 vocal+TAB 块覆盖。 |
| [measure_split_system_edge_test.cpp](../../../src/skeleton/tests/unit/measure_split_system_edge_test.cpp) | 删 2494 同分支 SECTION（−7 行 / −3 断言） | 非旧 bug 红例；保留同文件宽页/无锚/4 框更宽覆盖。 |
| [review_write_test.cpp](../../../src/common/tests/unit/review_write_test.cpp) | 删 `total_ms==0.0` 默认统计断言 | `pages==0` + PNG 不存在已证明未渲染；保留 JSON 内容/失败路径。 |
| [track_model_test.cpp](../../../src/assemble/tests/unit/track_model_test.cpp) | 删 `pitch_midi`/`pitch_valid`/`parse_pitch_step` 6 条平凡 helper 断言（−6 行） | 保留 `pitch_from_midi` 调号感知拼写与 MIDI 边界；查表枚举行为不影响真实模型拼写。 |
| [track_assembly_test.cpp](../../../src/assemble/tests/unit/track_assembly_test.cpp) | 删“旧单轨 leg/canonical 校验一致”弱 parity SECTION（−21 行 / −7 断言） | 保留 `track_model_test` 非空 warnings/lossy 样例与目标缺席硬错 etc. |
| [effective_meta_dump_test.cpp](../../../src/assemble/tests/unit/effective_meta_dump_test.cpp) | 删 `to_json(roundtrip)==json` 之后的逐字段回查 + dump 后重复校验（−19 行 / −15 断言） | 保留完整 JSON 相等、`from_json` roundtrip、validate、`score_doc.json` 写读一致。 |
| [treble_clef_test.cpp](../../../src/assemble/tests/unit/treble_clef_test.cpp) | 删未知 clef `"soprano"` 重复拒绝（−5 行 / −1 断言） | 保留 treble/bass 映射与 roundtrip；`track_model_test.cpp:741-747` 已用 `alto` 覆盖 `from_json` 对 measure staff 与 track staff 的 clef 枚举拒绝（同走 `clef_from_name`）。 |
| [rhythm_slide_pair_test.cpp](../../../src/assemble/tests/unit/rhythm_slide_pair_test.cpp) | 删重复的 `has_slide(*origin_low,kLegatoSlideTo)` 第二条 | 紧邻前一行已断言同一事实。 |
| [write_score_test.cpp](../../../src/writers/tests/unit/write_score_test.cpp) / [musicxml_test.cpp](../../../src/writers/tests/unit/musicxml_test.cpp) | 各删 1 条重复断言（write.lossy 内再次查 `column_no_head`，已有 `same_lossy_reasons`；m2 缺少 `<staves>` 已由单 staff 写出语义覆盖） | 保留 strict 拒绝不落盘、四声部/双谱表等真实输出。 |
| Python: [test_thresholds.py](../../../python/aiaomr_assess/tests/test_thresholds.py)、[test_staff_slide_pairs.py](../../../python/aiaomr_assess/tests/test_staff_slide_pairs.py)、[test_expected_tracks.py](../../../python/aiaomr_assess/tests/test_expected_tracks.py)、[test_signature_metrics.py](../../../python/aiaomr_assess/tests/test_signature_metrics.py) | 阈值：删 rest loader 文件级错误重复 4 行（同 `load_threshold_toml` 委托；保留 rest 缺键 fail-loud）；slide：删 6 行被紧随 `staff.evaluate` 覆盖的 helper 中间断言；signature：删 2 行旧 `_clef_key_time_ok` 别名重复；expected：删 31 行 fixture 结构/迁移状态/逐单元 truth 对照自检（保留 validate、truth 单轨/manifest、manifest sha、track/instrument） | 均为零增量重复/数据自检；validate 错误文案测试与运行时校验全部保留。 |

> “−300 行”为上述各项估算；与 1.1 的合计精确总 diff 为 **11 insertions / 383 deletions（27 文件，净 −372 行）**。

## 2. 删后验证（当前并行 WIP 工作树，实跑）

已执行：
- `cmake --build build/ninja --parallel 8`：**exit 0**（31 steps）。
- 8 C++ 套件带 `AIAOMR_STAFF_FIXTURE_DIR=build/tmp/staff_fixtures`、`TMP/TEMP=build/tmp/temp`、PATH 含 CLI 运行，全部 **exit 0**：

| 套件 | 本轮实跑（cases / assertions） | 与已记录基线对照 |
|---|---:|---|
| common | 3 cases / 20 assertions | 4→3 cases；25→20 assertions |
| recognition | 28 cases / 356 assertions | 30→28 cases；533→356 assertions |
| purify | 50 cases / 1112 assertions | 含并行新增测试；本组仅删 4 断言，不能与旧 48 直接比 |
| skeleton | 63 cases / 922 assertions | 含并行新增/修改测试；本组删 15 断言，不能与旧 51 直接比 |
| measure | 108 cases / 12259 assertions | 含并行新增测试/6+ cases；本组删 2 cases 与若干断言，不能与旧 97 直接比 |
| assemble | 71 cases / 1235 assertions | 71 cases；1265→1235 assertions |
| writers | 25 cases / 399 assertions | 25 cases；401→399 assertions |
| cli | 41 cases / 852 assertions | **未改 CLI 测试**；较旧 39 多 2 case 为并行新增 `review_all_rows_test` |

- `$env:PYTHONPATH="python"; .venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests -q`：**109 passed**（110→109，删 1 个 test）。
- 健康门 retest：`check_format`、`check_layers --strict-submodules`、`check_units --strict`、`check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`、`check_spec_counts`、`check_config_defaults --quiet` 全 **exit 0**；`git diff --check` clean（仅对本次测试改动；并行 WIP 另有自己的改动）。
- 未改 `archive/`、truth、原图、阈值、校准、`file_size_tiers`、源码；未重配 CMake（无文件增删）。

> 注：本轮 `AGENTS.md` 测试总数行**没有改**——当前套件计数包含并行 WIP 新测试（未提交）；等并行修改落地后应按上表重新对拍并统一更新，避免在拆分/修复提交里写混合数字。

## 3. 未执行但仍有价值的“可删/可精简”候选（保留供下一批）

> 更新：第二批（继续）已执行下方候选中的 CLI H1–H5、skeleton H1/M2、measure M1/M2/M4、assemble M4/M5 与 Python M7–M10，见 §5；下面文字保留为审阅时点的原始候选清单与仍未执行项。

不是所有中置信都应删；以下是审阅意见里“可以继续做、但本轮为控制风险没动”的部分。完整逐文件、行号、删除风险见证据目录。

- **CLI（0 整 case；约 −46 行 / −25 断言行，全为块内精简）**：`config_schema_test.cpp:22-36` 删与 `config_merge_test` 重复的 purify/skeleton loader parity；`write_stage_test.cpp:111-116,142-148` 删产品不可达的 target 默认/空 ids helper 分支；`config_merge_test.cpp:67,71-74,80-82,87-88` 删默认值表镜像（保留 raw/loaded 覆盖值）；`paths_test.cpp:349-355` 删 `legacy_rows`/未消费的 `parse_rows` 返回值；`config_merge_test.cpp:105-106` 删与 CLI 重复的提示文案。`review_publish_test.cpp:89-104` 的 dump-level evals 优先改写为实际落盘产物断言而非裸删。
- **Skeleton（H1 + M1–M5）**：`treble_clef_test.cpp:273-291` “skeleton.json 输出 treble 名称”整例为枚举→JSON 字符串映射（1 case / 19 行）；建议先把 `meta.clef_changes` 与 `rows[].clef_explicit` 两条 legacy JSON 契约迁到 `effective_meta_test`，否则保留该例。其余 M1–M5 小断言重复（−27 行 / −13 断言）见 skeleton 报告。
- **Measure（M1–M9）**：M1–M4 约 −25–30 行（`test_tab_mute_gate` 数值表与 e2e 重复、`test_multi_row_keep` 构造保证的 JSON 等价、`test_multi_staff_target` 7 条字段镜像、`test_measure_cells` 8 条字段镜像）；M5–M9 涉及 debug/诊断字段与公共 API 重复防御，建议按 owner 口径复核后另做。真实几何/模板/阈值/新增 6+ cases 全部保留。
- **Writers/assemble（M1–M4）**：约 −3–4 cases / −54–75 行，包括可合并的 rhythm dot/slide legato-shift 成对 case、`staff_pitch_test` 迁一条保序断言后合并、`track_model` equality 后的 canonical 回查、`track_rows` 8 条重复断言。默认不删真实算法/输出/strict/lossy；`validate_tie`/`validate_score`/`write_score` 直测与 CLI A5 非同一失败面。
- **Python（M 级小项）**：`test_staff_truth.py` vs `test_staff_slide_pairs.py` 的 legato truth 过滤二选一（前者有 night_dancer bar51 真实回归血统，建议保留）；rest nominal full-bar 未消费精确字典块 9 行、manifest hash 6–7 行、rest wiring 重复数值 4 行等；`rest_ablation` 建议引用常量而非裸删（它仍守接线）。
- **不做/保留**：`measure_trace.py` 零测试要先补回归，不属删除；真实 bug 回归、CLI/A5/事件契约、strict/lossy/不落盘、review 清理安全、纯 staff/双谱表/音高边界、GP7/MusicXML 输出契约、模板/几何边界、新增 WIP 测试全部保留。

## 4. 边界与后续

- 本轮只动了 27 个**未被并行 WIP 修改**的测试文件与新增审阅文档；并行 WIP（源码、fixtures、新测试、docs）保持未暂存、未改。
- 未运行真实图像评估/C3/C4；未联网抓取数据；未改产品逻辑。验证是 test build + 8 C++ suites + pytest + health 7/7。
- 证据副本：
  - [principles.md](20261225_test_deletion_review_evidence/principles.md)
  - [writers_assemble.md](20261225_test_deletion_review_evidence/writers_assemble.md)
  - [measure.md](20261225_test_deletion_review_evidence/measure.md)
  - [skeleton.md](20261225_test_deletion_review_evidence/skeleton.md)
  - [purify_recognition.md](20261225_test_deletion_review_evidence/purify_recognition.md)
  - [cli.md](20261225_test_deletion_review_evidence/cli.md)
  - [python.md](20261225_test_deletion_review_evidence/python.md)

## 5. 第二批（“继续”）已执行

第二轮只做审阅中已明确标为高置信及低风险重复的部分；并行 WIP 修改/新增的测试文件（`test_multi_staff_target.cpp`、`header_cut_first_note_test.cpp`、`review_publish_test.cpp`、`review_all_rows_test.cpp`）一律不碰。**16 个 tracked 测试文件：8 insertions / 128 deletions（净 −120 行）；整删 1 个 C++ TEST_CASE，新增迁移 2 条 legacy JSON 契约断言。**

| 区域 | 第二轮动作 | 依据 |
|---|---|---|
| CLI（4 文件） | H1 `config_schema_test` 删 purify/skeleton 两组与 `config_merge` 同路径的 loader parity；H2 `write_stage_test` 删 `resolve_write_tracks` 的产品不可达 target 默认/空 ids 分支；H3 `config_merge_test` 删 10 条默认值表/loaded 重复断言（保留 overlay 覆盖值与 `contains` 式深合并证据）；H4 `paths_test` 删未消费的 `legacy_rows`/`parse_rows` flat 返回值断言；H5 `config_merge_test` 删与 `config_cli_test` 重复的两句提示文案。 | 全部来自 CLI 报告 §2 高置信；0 整 case；保留 error code、overlay 读取、review 安全、事件/写路径、parser 语法。 |
| Skeleton（3 tracked 文件） | H1 删 `treble_clef_test` 的 “skeleton.json 输出 treble 名称”整例（枚举→JSON 字符串映射），先把 `meta.clef_changes[0].clef=="treble"` 与 `systems[2].rows[0].clef_explicit==true` 两条 legacy JSON 断言迁入 `effective_meta_test`；M2 删 `measure_split_system_edge_test` 旧整页宽基准反事实 helper 调用块（保留新基准 5 框断言）。 | H1 来自 skeleton 报告高置信（迁移后零漏检）；M2 为内部 helper 反事实，生产已改用系统右缘。`header_cut_first_note_test`（WIP 新测试）的 fixture 自检撤销动手、保持原样。 |
| Measure（3 文件） | M1 `test_tab_mute_gate` 删 4 条与真实 mask 同分支重复的数值表断言（保留 `-1` 边界）；M2 `test_multi_row_keep` 删由构造保证的 off/on JSON 相等；M4 `test_measure_cells` 删与 `test_measure_rows` 重复的 `instrument/transpose/clef/key_fifths` 字段镜像（保留 `staff`/`key_explicit`）。 | 来自 measure 报告 M1/M2/M4；真实几何/阈值/隔离/新 6 例保留。M3（WIP 修改的 `test_multi_staff_target` 字段镜像）因并行改动不碰。 |
| Assemble（2 文件） | M4 `track_rows_test` 删 `vocal_only` 重复校验块及循环内 `has_value`/`midi` 字段重复；M5 `track_model_test` 删 `to_json(roundtrip)==json` 后的 10 行逐字段 canonical 回查（保留 398–404 的 legacy 投影重建断言）。 | 来自 writers/assemble 报告 M4/M5；真实回归/输出/投影保留。 |
| Python（4 文件） | M7 `test_measure_truth_scope` 删 fixture 自检 `truth_scope.kind=="full"`；M8 `test_review_fixes` 删被 `status==pass` 蕴含的 2 条门槛重复；M9 `test_assess_trust_report` 删由 `test_review_fixes` 已覆盖的 `summary.pass`/`exit_code` 透传 2 行；M10 `test_signature_metrics` 删由状态循环已覆盖的 `submetrics` 冗余映射。 | 来自 Python 报告 M7–M10；均为纯 fixture/重复断言，无 test item 减少。M1 保留（night_dancer 真实回归血缘）；M2/M3/M4/M5/M6/M11/M12 未做，交团队口径。 |

### 5.1 第二轮删后验证

- `cmake --build build/ninja --parallel 8`：exit 0。
- 8 套件带 fixture env 实跑全部 exit 0：common 20/3、recognition 356/28、purify 1112/50、**skeleton 918/62**、**measure 12246/108**、**assemble 1212/71**、writers 399/25、**cli 827/41**（cases/assertions）。相对第一轮：skeleton −1 case/4 断言，measure −13 断言，assemble −23 断言，cli −25 断言；common/recognition/purify/writers 不变。
- pytest：**109 passed**（4 文件只删断言，无 test 变化）。
- `check_format`、`check_layers --strict-submodules` 通过；`git diff --check` clean。其余 health 门本轮未改代码/阈值，第一轮后已验证全绿；本轮最终只改测试，不触发配置/校准/px 门。
- 仍未改 `AGENTS.md` 测试计数行（并行 WIP 还未落地）；未暂存/提交并行 WIP 文件；`header_cut_first_note_test.cpp` 等新增 WIP 测试保持原样。

### 5.2 第二轮未执行（留给下一轮/团队口径）

- CLI M1 `review_publish_test` dump-level eval：需改写为实际落盘产物断言或保留（当前 WIP 文件，且是 assessment 常用路径唯一保护）；M2/M3/M4/M5/M6/M7/M8 字段/legacy/默认映射次级精简未做。
- Skeleton M1（`multi_staff_target` with-TAB 子迭代）、M4 warning 整句（新测试保守）、M5 键存在性、M6（建议保留）未做；M3 因 WIP 已撤回。
- Measure M3（WIP 文件）、M5–M9（诊断字段/公共 API 重复防御，需 owner 口径）未做。
- Assemble M1 `staff_pitch_test` 合并前需迁移 1 条同-cx 保序断言（中置信）；M2/M3 只是 case 合并（不删行为）未做。
- Python M1（night_dancer bar51 真实回归）、M2/M3 fixture 内部形状/hash 审计、M4 常量引用、M5/M6/M11/M12 未做（报告列为中置信或建议保留）。

## 6. 第三批（再次“继续”）已执行

第三批只做中置信清单里仍能清楚证明“等价覆盖/纯 schema 键/纯措辞/fixture 自检”的项；**8 个 tracked 测试文件，8 insertions / 78 deletions（净 −59 行）；0 整 case 删除（仅字段/断言/subiteration 精简 + 1 个测试改名）。** WIP 文件仍不碰。

| 区域 | 第三批动作 | 依据 / 保留面 |
|---|---|---|
| CLI（3 文件） | M2 `detect_systems_default_test` 删 systems.json 中已被 `purify restack_test`/`purify_systems_api_test` 强覆盖的 `schema_version`/`restacked/index/deg/rows lines/missing_rows` 细节（保留 pages/systems 数、rows kind、文件存在、显式 flag 字节一致、`--restack` 原页）；M3 轻量删 legacy T11 的 `patterns.size==1`/`rows.size==3`（保留 `rows` 投影、parser 单测与 `--write-tracks` 接受性）；M4 `a5_write_score_contract_test` 删 assemble 已覆盖的 `navigations.size`/`layout.lossy_reasons.empty` 与重复文档 JSON 比较（保留 `navigation_dropped` 首因/顺序、`empty_measure`、strict、字节/退出）；M6 `paths_test` 删 `--instruments` 的逐行 kind 默认镜像及“bass:staff 不补 tab”重复块（保留隐式 id/target、行数、显式 stave 表、文本语法与错误表）。 | 高置信来自 CLI 报告 H1–H5/中置信 M2–M4/M6 的保守子集；`review_publish` M1/M5/M7/M8 未动，WIP 文件不动。 |
| Skeleton（1 文件） | M1 `multi_staff_target_test` 的 legacy staff+unknown clef 用例删 `with_tab=true` 子迭代，只保留无 TAB 独有分支；有 TAB 分支由 `systems_from_purify_test` 经公开 `build_skeleton` 覆盖（用例标题/注释同步）。 | 来自 skeleton 报告 M1；无新测试改动；`systems_from_purify` 的 legacy 分支断言保留。 |
| Measure（1 文件） | M7 `rest_config_test` 只删 `"expected number"` 纯措辞断言；保留 `E_CONFIG_ERROR` + 完整字段路径 + 未知 rests/顶层键公共 API 行为。 | 来自 measure 报告 M7；不删未知顶层键公共 API 测试（涉及公共 API 重复防御口径，保守保留）。M5/M6/M8/M9 未动。 |
| Python（3 文件） | M2 `test_rest_nominal_duration` 删 full-bar 精确字典块（`full_bar` 无评分/报告消费者；`whole` 判定由 rest metrics/evaluate 测覆盖），用例改名 `test_dotted_half_nominal_uses_duration_ticks`；M3 `test_expected_tracks` 删 skeleton/measure manifest sha256 自检与 `hashlib` import（fixture 数据自检，manifest 非运行时消费者；保留 validate/manifest-instrument 的 per-track 对比）；M5 `test_rest_wiring` 删 4 条被 `evaluate_rests` 层覆盖的具体计数/重复门槛（保留 `status/gate/rests.dump_present/gated/variant` 接线）。 | 来自 Python 报告 M2/M3/M5；M1（night_dancer 真实回归）保留，M4/M6/M11/M12 未动。 |

### 6.1 第三批删后验证

- `cmake --build build/ninja --parallel 8`：exit 0。
- 8 套件带 fixture env 全部 exit 0：common 20/3、recognition 356/28、purify 1112/50、**skeleton 905/62**、**measure 12245/108**、assemble 1212/71、writers 399/25、**cli 808/41**（cases/assertions）。相对第二批：skeleton −13 断言、measure −1 断言、cli −19 断言；其它不变。
- pytest：**109 passed**。
- health 7/7 全绿：format、layers、config_defaults、spec_counts、units、px_thresholds、calibration_registry；`git diff --check` clean。
- 未改 `AGENTS.md` 测试总数行（并行 WIP 未落地）；`header_cut_first_note_test.cpp` 等新增 WIP 测试未纳入；`test_multi_staff_target.cpp`/`review_publish_test.cpp` 等 WIP 文件未改。

### 6.2 剩余（本轮未做，建议留给对应 owner / WIP 落地后）

- **CLI**：`review_publish_test` dump-level eval 应改写为产物断言或保留（WIP 文件、assessment 常用路径唯一保护）；`paths_test` 的 `--rows` 负例重复条目、`--instruments` 其它默认映射、T11 字段细节、`--rows` 16/17 文案边界等未再删；`config_schema`/`write_stage`/`config_merge` 已做高置信项。
- **Skeleton**：M4 `barline_evidence` warning 整句字面（WIP 修改文件，新测试保守）；M5 effective_meta 键存在性（低收益）；M6（报告建议保留）；`header_cut_first_note` fixture 自检（WIP 新测试，撤销）。
- **Measure**：M3（WIP `test_multi_staff_target` 字段镜像）；M5 `head_decision` 非 trace 诊断 rule_id/reason（仅 debug stderr，需 owner 口径）；M6 staff_dump 字段值镜像、M8 staff_fixture 默认 sweep、M9 glyph 模板自匹配循环（需保留原型防线判断）。
- **Assemble**：M1 `staff_pitch_test` 合并需先迁同-cx 保序断言（中置信）；M2/M3 为成对 case 合并（仅减重复 setup，不删行为）；未做。
- **Python**：M1（保留真实回归）、M4 常量引用（不减行）、M6（唯一 beat 归一化断言）、M11 报告固定列（版式契约）、M12 单元素 parametrize 清理（无行为变化）；未做。
- 以上剩余项多为“合并/改写/需口径确认”，不再有值得无条件裸删的独立测试。

## 7. 第四批（“继续”）已执行

第四批清掉最后一批不需要 WIP 文件、且有明确等价覆盖/回归替代证据的项；**7 个 tracked 测试文件，109 insertions / 131 deletions（净 −22 行）；TEST_CASE 净 −3（经 SECTION 迁移全保留断言），Python test 净 −1。**

| 区域 | 第四批动作 | 依据 / 保留面 |
|---|---|---|
| CLI（1 文件） | M7 `paths_test` 删 `--rows` 负表中 3 条与公共语法校验重复的条目（`~staff*`、`staff*,staff*`、同列 `@1.2` 重复），保留其余非法语法/绑定/乐器表；H1 时 `--instruments` 默认 kinds/`staff_only` 已在上批删，本轮不动 M5 16/17 错误消息与 M8 T11 字段细节。 | 负表主体/错误码仍在；删除项与 `common::parse_row_system` 语法分支覆盖等价。 |
| Skeleton（1 文件） | M5 `effective_meta_test` 删 `meta` 四个键的 `contains(...)` 存在性自检（`clef/key/key_changes` 在后续 legacy 值断言已访问，`clef_changes` 由前批迁移的 treble 值断言覆盖）。 | 仅键存在性；值/状态/空数组契约仍断言。M4 在 WIP `barline_evidence` 文件，未碰；M6 保留。 |
| Assemble（3 文件） | M1 `staff_pitch_test` 把“同位置/同 cx 临时记号延续”用例整体迁为“按时间序延续”用例内的 `SECTION`（6 断言原样保留，含 stable 同 cx 退化分支），删重复 TEST_CASE；M2 `rhythm_test` 合并“dot_count 直接消费/过期 DotMark 不覆盖”为两个 SECTION（全部原断言保留）；M3 `rhythm_slide_pair_test` 合并 legato/shift pair slide 为两个 SECTION（全部原断言保留，pair 语义分别保留）。 | 行为/断言零删除；仅去重 TEST_CASE/setup 噪音；assemble cases 71→68、assertions 1212 不变。 |
| Python（2 文件） | M1 删除 `test_staff_truth.py::test_legato_slide_truth_does_not_count_as_independent_slur`：同一 `expected_slur_arcs` kind 过滤分支已被 `test_staff_slide_pairs.py::test_slur_expected_only_counts_independent_slurs` 更全覆盖（含 legato_slide，若误计独立 slur 则 expected 由 2 变 3 立红）；night_dancer bar51 形状锚点不再单独保留（行为覆盖零损失，仅少一个回归名）；M12 `test_cli.py` 去掉单值 `@pytest.mark.parametrize("kind", ["root"])` 残留，改为普通函数，保留根目录清理拒绝与 keep 文件断言。 | M1 按 delta coverage 删；M12 无行为变化。 |

### 7.1 第四批删后验证

- `cmake --build build/ninja --parallel 8`：exit 0。
- 8 套件带 fixture env 全部 exit 0：common 20/3、recognition 356/28、purify 1112/50、**skeleton 901/62**、measure 12245/108、**assemble 1212/68**、writers 399/25、**cli 799/41**（cases/assertions）。相对第三批：skeleton −4 断言、cli −9 断言、assemble −3 cases（断言不变）；其它不变。
- pytest：**108 passed**（−1 删除 test；单值 parametrize 收敛不减 item 数）。
- health 7/7 全绿；`git diff --check` clean。
- 未改 `AGENTS.md` 计数（并行 WIP 未落地）；未碰 WIP 文件/新测试。

### 7.2 四批后状态与剩余

四批累计改动：首批 27 文件（−383/+11，净 −372）、第二批 16 文件（−128/+8，净 −120）、第三批 8 文件（−78/+19，净 −59）、第四批 7 文件（−131/+109，净 −22）；去重文件数后 **48 个不同测试文件**，四批净 **−573 行**，TEST_CASE 数净 −9（首批整删 5 + 第二批整删 1 + 第四批 3 个迁移到 SECTION 后合并；第四批行为断言全部保留）与 Python test 净 −2（首批 1 + 第四批 1），另精简约百处重复/默认值/镜像/自检断言。精确提交范围以各 commit 为准。

**剩余未做只剩两类：**
1. **并行 WIP 文件**（不可碰）：`review_publish_test` 的 eval dump-level case（待 WIP 落地后改写为落盘产物断言或保留）；skeleton `barline_evidence_test` warning 整句（WIP 修改）；measure `test_multi_staff_target` 字段镜像（WIP 修改）；WIP 新测试 `header_cut_first_note` 的 fixture 自检（已恢复原样）。
2. **需要 owner 口径/刻意保留**：measure `test_head_decision` 非 trace gate 的 debug rule_id/reason（`M5`，仅 stderr 诊断字符串，改造成本/口径未定）；`staff_dump` 字段值镜像（M6）、`staff_fixture` 默认 sweep（M8）、`glyph_match` 模板自匹配原型防线（M9）；CLI `--rows` 16/17 错误消息与 T11 字段细节（沟通/接线价值）；Python M4 常量引用（不减行）、M6 唯一 beat 归一化（保留）、M11 报告固定列（版式契约，保留）。

除上述项外，审阅报告中的高/中置信候选均已被审阅并处理；没有剩余可无条件删除的独立测试。
