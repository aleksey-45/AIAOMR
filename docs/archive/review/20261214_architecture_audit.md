# AIAOMR 架构审计报告（2026-12-14）

> 范围：根仓库 C++ 五层流水线 + common + CLI + Python 评估/工具链；面向维护者。
> 快照：`HEAD = e8d9a1b` + 工作区 11 个未提交修改（`src/measure/staff/beam/{beam_scan.hpp,scan.cpp}`、`src/measure/staff/rest/rest_candidates.cpp`、`src/measure/staff/symbols/stems_marks.cpp`、`src/skeleton/{crop,measure_split}.cpp`、`src/skeleton/system/lines.cpp`、`src/writers/score_doc/assemble.cpp` 及 3 个测试，明细见 [evidence_ledger.md](20261214_audit_evidence/evidence_ledger.md)）。所有行号均为当前工作区。
> 配套：算法、阈值/特判与过拟合分析见 [20261214_algorithm_audit.md](20261214_algorithm_audit.md)；任务拆分、依赖与验收见 [20261214_architecture_algorithm_plan.md](../plan/20261214_architecture_algorithm_plan.md)（由 task-10 产出）。本报告不重复算法细节。
> 原始证据：[20261214_audit_evidence/](20261214_audit_evidence/README.md)（evidence_ledger、cross_cutting、layer_purify/skeleton/measure/writers/cli_recognition_python 六份审计、metrics.md、check_results.md、独立复核 verification.md）；探针与一次性脚本在 `build/tmp/audit/{probes,scripts}/`。
> 标记：**确认**=源码回读或实跑复现；**条件**=路径确定、触发条件明确但频度未实测；**待验**=静态推断或归因待实跑；**过时**=旧结论/注释已被当前实现推翻。

## 1. 结论摘要（按优先级）

1. **分层骨架和值语义是真实资产，不要大爆炸重写。** 非测试 include 无反向边、OpenCV/curl 只在各层 PRIVATE、CMake 依赖方向正确（`cross_cutting.md` §1.1）；跨层只传值类型；非测试生产代码无 `unordered_*`、无随机/时钟入决策；JSON 浮点 4 位量化（`include/aiaomr/common/api.hpp:266-274`）；GP5 先 `.tmp` 再原子改名（`src/writers/api.cpp:345-356`）；Result/Abstain/Error、lossy/strict、dump/review 体系已成型。旧审计的拆分债基本兑现（`docs/archive/review/coupling_review.md:195-208`），但同文“层边界无违规”当前已不成立。
2. **最大架构风险是职责边界漂移，不是依赖方向。** purify 已产出 `ScoreSystem`（`include/aiaomr/purify/api.hpp:49-68`）却默认关闭（`:181-183`），skeleton 同时保留旧整页行检测（`src/skeleton/api/page.cpp:114-158`、`src/skeleton/api/build.cpp:38-50`）；writers 承担调号/拍号/反复/展开/时值/tie 的乐谱装配（`src/writers/score_doc/assemble.cpp:86-400`）；CLI 决定 cell 读法与类策略（`src/cli/pipeline/measure_cells.cpp:16-85`、`src/cli/pipeline/pipeline_stages.cpp:59-124`）；`MeasureCrop` 同时是输入契约与 dump/review 视图（`include/aiaomr/skeleton/api.hpp:183-219`）。outline 仍按旧职责描述（`docs/architecture/outline.md:87,94-95,108-110`）。
3. **第二风险是工程契约多源**：配置被 CLI 类策略覆盖（`src/cli/pipeline/pipeline_stages.cpp:68-74,112-118`；cfgA/cfgB 实跑产出相同）、退出码实测为 1/2/3/106/109（`src/cli/core/events.cpp:17-29`、`src/cli/core/options.cpp:183,187-209`、`src/cli/pipeline/pipeline.cpp:32-43`）、`write.done` 的 `lossy_reasons` 是数组而 `run.finished` 是计数（`src/cli/pipeline/pipeline_measure_stages.cpp:399-405,421-427`）、`--no-review --dump` 仍发 `review.render` 并计入 `run.finished.review_render_ms`（night_dancer 实测 17.748 ms；`src/cli/pipeline/pipeline_stages.cpp:37-44`）。脚本/GUI/评估无法稳定依赖。
4. **先修一个 P0 安全/数据风险：review 清理可越界删除（group 与 root 双层都未约束）。** `--review-group` 只写帮助 `single|P|V|S`（`src/cli/core/options.cpp:135`），无校验；`src/cli/pipeline/pipeline.cpp:73-77` 直接 `fs::remove_all(review_root / review_group / song)`。`--review-root` 同样可指向任意目录（`options.cpp:131`），因此仅加 group 白名单仍会删 `review_root/P/<song>` 之外的内容；`--review-root assessment/P` 可清空语料。Python 侧 `review_root_for` 接受任意绝对路径（`python/aiaomr_assess/cli/cli.py:312-315`）且 `main` 开头无保护地 `_clean(review_root)`→`shutil.rmtree`（`cli.py:345-349`、`cli_run.py:108-110`），**无需 group 即可误删**。cli 审计 P0-2；**P0 必须先做 group+root 双层校验**。
5. **默认离线回放不可达，评估因此绕开 recognition。** `--provider stub` 缺 stub 路径时失败（`src/recognition/classify/transport_stub.cpp:49-55`），CLI/config 均无 `stub_path` 入口（`src/cli/core/options.cpp:104-162`、`src/recognition/config.cpp:16-33`）；实测 `auto+stub` 得到 `provider=fallback,class=P` 且 exit 0；assessment 恒传 `--class`（`python/aiaomr_assess/cli/cli_run.py:59-61`），`class_match` 与 `--class` 构成恒真断言（`python/aiaomr_assess/cli/cli_pages.py:223-224`）→ recognition AI/stub/缓存/auto 路径在评估中零覆盖；`--provider bogus --class P` 也 exit 0（校验在 class_hint 早退之后，`src/recognition/api.cpp:161-183,223-227`）。
6. **已确认的正确性 bug 主要在算法与装配层，不是架构**：跨小节 tie 断链**已实跑确认**（night_dancer truth 6 条 → 输出 0 条，6×`tie_dropped` @ crop 9/35/72/74/78/80 = bars 13/53/92/94/98/100；`src/writers/score_doc/rhythm.cpp:205,296-303,318-334`）；休止后 tie / dead 入链由 `write` 探针复现（仅写层校验放行；空拍在 assembler `rhythm.cpp:355` 会被清空，“空拍不清”仅对 validate 的 kEmpty 成立；现有 truth 无此类样本）；TAB 单线 UB（静态确认，当前语料未触发）、多行 `keep=false` 与 audit 双偏移（条件，当前 P 语料未触发）等。证据与修复方向归算法报告；架构侧先冻结行为基线，避免重构掩盖/引入错误。
7. **门禁与检查器有系统性盲区。** `check_layers.py` 只遍历 `src/**`（`:183-195`），不扫 `include/**`，743 行的 `include/aiaomr/measure/api.hpp` 因此通过；MeasureCrop 白名单靠 `\b(crop|measure_crop|surface)\.field` 正则（`:64-66`），`src/measure/staff/cross_measure.cpp:123-137` 用 `left_crop.page/system/box` 绕过仍绿；文档称接 `ctest label=health`（`:2`），CMake 中并不存在；`check_format` 4 个改动文件不净、`check_tidy` 7 个 TU 分析失败仍 PASS、`check_config_defaults` 的 spec 覆盖仅 21/53。
8. **测试/评估底座覆盖不了“大重构后行为不变”。** C++ 81 文件/324 `TEST_CASE` 层内覆盖不差，但无 C++ 跨层 integration/golden；真实页 fixture 全 env-gated；5 个有 GP5 truth 的单元全 `split=dev`；3 个 HOLDOUT 无 GP5 准确率 truth，但有 `truth/audit_truth.json`（da_shi 26、stay/yuai 各 16 cells）且 da_shi 有 `stitch_truth.json`，harness 正用于评分（**最小 audit/stitch 样本外指标**）；DEV/HOLDOUT 清单重叠属实（`yuai`/`stay_with_me`），但 `split_of` 优先 holdout（`python/aiaomr_assess/harness/harness_common.py:39-40`），当前不污染；`harness_stitch.py` 还把 warning 文本正则当跨语言契约（`harness_common.py:24-36`）。`staff_gallery` 实测 truth 88 小节、输出 87 格：**归因已确认**——truth bar 26（6/8、宽 722）被 `src/skeleton/measure_split.cpp:370-383` 的尾格宽过滤（722×2 < 中位 1495）丢弃；印刷 27–29/输出第 26–28 格读成 4/4；truth bar 30 的 3/4 提前到输出第 29 格；后续拍号整体前移一格（下一个 6/8 在 truth bar 49/输出第 48 格，12/8 在 truth bar 83/输出第 82 格）；不是 `clip_header` erase（erase 仍是独立条件缺陷）。
9. **执行顺序：P0 安全/契约/基线止血 → P1 边界与契约单源化 → P2 清理/可读性/性能。** 系统行归属、writers 是否拆层、公共头是否拆、无 TAB 行是否改 `Abstain`、静默兜底口径属于需 Lead/用户拍板的决策点；本报告给选项与代价，不代替决策；任务级拆分见计划文档。

## 2. 快照、方法、已跑工具与探针

- 方法与来源：四层只读审计（purify/skeleton/measure/writers）+ 横切审计 + CLI/recognition/common/Python 审计；lead 事实台账与实跑探针；本报告对关键结论回读源码。
- **未运行**：全量构建、`ctest`、`run_assessment.py` 全链路、真实 VLM/网络、任何 git 写操作。`check_format`/`check_tidy` 结果采自 lead 运行（本会话 git 管道被沙箱拒绝，未重跑）；`check_layers`/`check_config_defaults`/`check_spec_counts` 本会话复跑，输出一致。
- 11 个 WIP 未提交文件会改变行号/行为，评审/合并时需以提交后快照复核。

```text
$ .\.venv\Scripts\python.exe tools\check_layers.py --verbose
ok: 409 个源文件，层契约、行数与目录结构均通过            EXIT=0
$ .\.venv\Scripts\python.exe tools\check_config_defaults.py --quiet
summary recognition.toml: checked=7  ok=6  drift=0 skip=1 spec_covered=6/7
summary purify.toml:      checked=13 ok=13 drift=0 skip=0 spec_covered=13/13
summary skeleton.toml:    checked=24 ok=24 drift=0 skip=0 spec_covered=2/24
summary measure.toml:     checked=9  ok=9  drift=0 skip=0 spec_covered=0/9
summary total: configs=4 checked=53 ok=52 drift=0 skip=1 spec_covered=21/53  EXIT=0
$ .\.venv\Scripts\python.exe tools\check_spec_counts.py
thresholds=114 groups=8 config_options=2 runtime_only=4 keys=24
ok 阈值组 = spec: 8 vs 8 / ok config 键 = spec: 24 vs 24      EXIT=0
$ .\.venv\Scripts\python.exe tools\check_format.py
src/measure/staff/beam/scan.cpp: changed lines are not clang-format clean
src/skeleton/measure_split.cpp: changed lines are not clang-format clean
src/skeleton/system/lines.cpp: changed lines are not clang-format clean
src/skeleton/tests/unit/test_tab_line_recovery.cpp: changed lines are not clang-format clean
                                                               EXIT=1
$ .\.venv\Scripts\python.exe tools\check_tidy.py
scope = 10 .cpp (changed vs HEAD); warnings=13 errors=0 skipped=0 failed=7
check_tidy: PASS (report only; use --strict to fail)           EXIT=0
```

- 已跑探针（lead；详见 ledger §1.1/§1.3/§1.5/§1.6 与 cli 审计 §0）：cfgA/cfgB 仅 `enable_denoise`/`min_deskew_deg` 不同，P/kletka page1 `purified.png` SHA256 完全相同；`tie_after_rest.json` 经 `aiaomr write` 写出成功、exit 0、`lossy=false`；`--class P --rows tab --detect-systems --until skeleton` 在 old_man（lead 早期探针，未归档）与 kletka（归档 `probes/verify/tabonly*.out`）上均 exit 1，仅报 `E_SKELETON_FAILED: no measure crop produced`，无原因 warning（整页 TAB-only 为泛化失败，非静默成功；混合页才静默）；kletka 全链路 total 2.12 s、staff 0.735 s、measure wall 0.305 s、`measure_rests_sum=1.895 s`（逐格和），audit 未跑；`staff_gallery --until skeleton` 得 23 systems / 87 cells；`--dump-level nonsense→2`、`--until nonsense→1`、缺必填项→106、未知选项→109、无子命令→3；`--dump --dump-level json` 仍写 `purify/page_001.purified.png`；`review_inspect.py` 对 `.gp5` truth 抛 `UnicodeDecodeError`（cli 审计 P1-2）。
- 独立复核新增实跑（`verification.md`）：night_dancer `--until write` 得 6×`tie_dropped` @ crop 9/35/72/74/78/80 = bars 13/53/92/94/98/100（truth 6 条 → 输出 0 条）；`--no-review --dump` 仍发 `review.render`（`review_render_ms=17.748`）；staff_gallery 系统 9 柱扫描得盒宽 1495/1521/722，bar 26（6/8）被 `722×2<1495` 尾格过滤丢弃；`write` 探针 `dead_tie`/`empty_tie` 仅校验放行；当前 3 份 P dump 全为 legacy `staff+tab`、`measure.rows` 空、137/137 staff/crop 同宽；holdout 三首有 `truth/audit_truth.json`（26/16/16 cells）且 da_shi 有 `stitch_truth.json`。
- 证据说明：独立复核 [verification.md](20261214_audit_evidence/verification.md) 已落盘并纳入本文；其纠正/限定（跨小节 tie 实跑、bar 26 归因、HOLDOUT truth、多行/audit 仅条件、TAB-only 措辞、`--no-review` 反例）已并入正文；若仍与源码冲突，以源码为准。

## 3. 当前架构（实际职责）与六层边界

```
CLI（src/cli，35 文件/3.8k 行）
 ├─ 参数/配置/事件/退出码（core/、pipeline/）
 ├─ 业务编排：类策略 prepare_purify_options；cell 编排 read_measure_cell/read_staff_stage；
 │           writers lossy/strict 合并（write_stage.cpp）；review 生成（review/）
 └─ 只通过五层 public API 调用
recognition → purify → skeleton → measure → writers
 (VLM 分类/rows) (P/V/S 净化+stitch；  (系统行→切格/header/   (TAB+staff/rest/audit) (ScoreDocument 装配
                  detect_systems 时才产  marks/printed→裁片)                        + native GP5 编码)
                  ScoreSystem)
                     ↖── skeleton 默认消费 purify systems；缺失时回退旧 find_systems ──┘
Python（python/aiaomr_assess + tools/）：评估/truth/harness/检查脚本；运行链不依赖 Python。
```

| 层 / public 头 | 行数 | 实际职责 | 边界判定（当前工作区） |
|---|---:|---|---|
| `common` | 276 | 值类型、Result/Error、Image/Rect、JSON/配置、sha256、DumpOptions、**Review\*** 与 `write_review` | 基础值类型干净；Review 协议含领域几何字段与 kind 字符串分派；`kLineRowPadPx` 算法常量在公共头（`include/aiaomr/common/api.hpp:203,230-264`） |
| `recognition` | 76 | 图像分类/rows/string_count、缓存、provider | 最聚焦；但 CLI 无 stub_path，默认 stub 实为 fallback（§5-H）；Unknown→P 回落在 purify（`src/purify/api.cpp:71-72`）；`--class` 时跳过 provider 校验 |
| `purify` | 228 | P/V/S 净化与拼接；**系统行 `ScoreSystem`**；证据 | 实际已越过 outline“不做乐谱语义”，由 `docs/spec/purify_system_contract_spec.md` 承接；`detect_systems` 默认 false；Options 混输出路径/输入文件名/`declared_*`（`include/aiaomr/purify/api.hpp:153,173-175,187-188`） |
| `skeleton` | 438 | 系统行→切格/header/marks/printed→`MeasureCrop`；阈值 8 组 114 字段 | **双路径并存**（purify 优先 + legacy 回退）；`MeasureCrop` 输入/视图混装；`SystemLayout.merged_from` 内嵌 `purify::MergePart`（`include/aiaomr/skeleton/api.hpp:151`） |
| `measure` | 743 | TAB/staff/rest/audit；白名单输入 | 白名单被 `cross_measure` 绕过；坐标帧与多行 `row.image` 门是隐式契约；`src/measure/config.cpp:8-12` 返回默认（TOML 只接 rests 子段）；4 组阈值在公共头 |
| `writers` | 214 | ScoreDocument 装配（乐谱语义）+ GP5 编码 | 职责超出“编码器”；CMake 只链接 common，但公共头 include measure/skeleton（`src/writers/CMakeLists.txt:6`、`include/aiaomr/writers/api.hpp:20-21`）；tick/坐标/汇总重复；装配 lossy 合并靠 CLI |
| `cli` | 3.8k | 编排 + 类策略 + cell 编排 + 配置 schema + review | 业务判断泄漏；前向声明 `common::detail` 内部符号（`src/cli/pipeline/pipeline_stages.cpp:21-25,37-43`）；配置第二份键表（`src/cli/core/config.cpp:38-117`） |

与 outline 的**确认**冲突（需一次文档决策，不能长期双口径）：
- `outline.md:87`“purify 只净化、不做乐谱语义” vs `ScoreSystem`（`purify/api.hpp:49-68`）与 `skeleton/api/page.cpp:120-139` 消费。
- `outline.md:94-95` 把“定位谱行”归 skeleton vs purify 已产出系统行并带 band/deg/rows/merge 证据。
- `outline.md:105` 仍写 `ReadOptions.enable_ai_review=false` vs 该字段已删、`ReadOptions` 只有 thresholds（`include/aiaomr/measure/api.hpp:653-656`；**过时**）。
- `outline.md:9` 仍写“writers 用 PyGuitarPro 写出” vs §1.6/实现为 native C++（**过时**，ledger §1.5）。
- `outline.md:109-110` 承诺“没有 tab 行时整格 `Abstain{no_tab_row}`” vs `read_measure` 返回 `E_MEASURE_FAILED`（`src/measure/api/read_measure.cpp:58-60`），CLI 直接跳过并合成 `tab_row_missing` warning（`src/cli/pipeline/measure_cells.cpp:27-30`）。
- `outline.md:254-255` 写事件 `stage.done` 与字段表 vs 实际事件名/字段（`src/cli/pipeline/pipeline_measure_stages.cpp:169-182`，**过时**；cli 审计 P1-3）。

## 4. 做得好的部分与重构红线

**做得好（重构时保护）**
- 依赖与值语义：`recognition→purify→skeleton→measure→writers` 无反向 include；OpenCV/curl 只在各层 PRIVATE；公共 API 只收/返回值类型，无句柄/全局可变业务状态（`cross_cutting.md` §1.1/§1.3）。
- 确定性纪律：非测试生产代码无 `unordered_map/set`、无随机数；时钟只进 timings/事件；`json_number` 4 位量化；排序用 `std::map`/显式排序；两跑一致性测试已有（如 staff dump 双跑）。
- 写盘与缓存语义：GP5 先 `.tmp` 再原子改名（`src/writers/api.cpp:345-356`）；缓存损坏/旧 schema 当 miss（`src/recognition/classify/cache.cpp:166-173`）；失败不缓存；`E_WRITE` 不落半成品。
- 失败语义分层：`Result<T>`/`Error`/`Abstain` 分离；lossy 结构化 code + `strict` 写前拒绝；`--dump` 每层可导；review 只输出最后环节；多数异常路径有 warning（`no_barlines`、`score_split_no_blank`、`header_cut_unsafe` 等）。
- 保守与安全裁切：`safe_header_cut` 只在空白列下刀；`snap_*` 不把墨切在行外；ending 需三证；repeat 不强行闭合；`finalize_page`/`translate_system` 统一收口；`cut_plan` 纯函数自检不变量。
- 评估与证据资产：`audit_truth`/`stitch_truth` + fixed dump + anchor 迁移 + exe/truth/dump hash；层内测试质量好（purify 86 / measure 65 / skeleton 56 个 `TEST_CASE`）；真实页 fixture 与 fixed-dump 纪律；`docs/architecture/assessment.md` §6 的 holdout 流程已文档化。
- 性能已有工作（lead 实测基准）：kletka 全链路 2.12 s；已做 rest 响应图/1-2 粗筛/PCH/测试缓存；剩余热点是 rests（worker·s）与嵌套 OpenCV 线程未禁（`cv::setNumThreads` 全仓无调用，**待验**）。

**重构红线（不要动/不要顺手做）**
1. 不拆 `include/aiaomr/*/api.hpp` 成多公共头（AGENTS §3.1 一公共头/层；全仓 include 与契约风险远大于收益）。公共头以“收窄/下沉”为默认；**例外**：计划 A4 的 `MeasureInput`、A8 的 review 统计、B1 的 trace/evidence 字段、P0-5 的 accepted/rejected 字段须经评审并写清公共契约/预算，不得顺手扩张。
2. 不合并领域枚举（`measure::SlideKind`、`skeleton::BarlineKind/RestKind` vs writers GP5 编码枚举）；只补映射穷举/契约测试；`InputClass::kUnknown→P` 单独修。
3. 不合并三套 16×24 字形归一化/模板实现，不合并 skeleton 印刷号二值模板与 measure TAB 软模板：均按各自样本标定，合并会改分数（要做先冻结 golden）。
4. 不改 `MeasureCrop` 字段名/顺序、既有 dump JSON 键序/浮点口径、GP5 字节或 `ScoreDocument` schema；要改先改 outline/spec、重冻基线、保留旧样本。
5. 不全局替换 127 处 `lround(deg*...)`；不顺手重构算法/TU 内部（`assemble_layout`、`detect_band_header`、`rests.cpp` 等）与算法阈值；不批量格式化存量。
6. 不把 `Result<T>::value()/take()` 改成抛异常；不为去重放宽“不猜”约束；不改 `archive/`、`assessment/` 语料、`third_party/`。
7. 不在修好 clang-tidy 环境/编译库前把 `check_tidy` 设硬门；不把 `--detect-systems` 默认打开而不跑基线。

## 5. 架构问题与建议

> 每条：**证据 → 影响 → 建议（动作/验证/风险）**；算法正确性细节见算法报告。

| 主题 | 状态 | 建议优先级 | 一句话 |
|---|---|---|---|
| A 层边界漂移 | 确认 + 决策点 1 | P1 | purify 系统行默认关、skeleton 双路径、outline 未同步 |
| B writers 语义归属 | 确认 + 决策点 2 | P1/P2 | 装配+编码同层，CMake 依赖低估，lossy 合并靠 CLI |
| C CLI 业务泄漏 | 确认 + 决策点 3 | P1 | cell/类策略/无 TAB 语义在 CLI |
| D MeasureCrop/坐标 | 确认 + 条件 | P0/P1 | 肥 DTO、白名单绕过、多行 `keep=false`、audit 帧（当前 P 未触发） |
| E 配置多源/覆盖 | 确认 | P1 | CLI 覆盖 config、双键表、死配置 |
| F 公共头/检查器 | 确认 | P0/P1 | 743 行公共头通过、`check_layers` 盲区 |
| G common/review | 确认 + 决策点 4 | P1/P2 | 领域几何进 common、前向声明、review 口径分裂 |
| H 事件/退出码/stub/静默 | 确认 | P0/P1 | 1/2/3/106/109、review-group 越界、stub 不可达 |
| I 测试/门禁/文档 | 确认 | P0/P1 | 无跨层 golden、bar 26 丢格、holdout 仅小集 truth、文档漂移 |
| J 重复/大函数 | 确认 | P2 | 灰度 11 处（5 文件）、tick/汇总、大函数/TU 临近上限 |

**A. 层边界漂移：purify 系统行默认关闭，skeleton legacy 双路径，outline 冲突**
- 证据（**确认**）：`PurifyOptions.detect_systems=false`（`include/aiaomr/purify/api.hpp:181-183`），只有 `--detect-systems/--restack` 才置 true（`src/cli/pipeline/pipeline_stages.cpp:80-84`），config 无此键；`skeleton::systems_from_purify=true`（`include/aiaomr/skeleton/api.hpp:417`），页 systems 为空时回退 `find_systems`（`src/skeleton/api/page.cpp:114-158`）；旧路径 `row_detect.cpp`、`system/lines.cpp`、`system/preprocess.cpp` 仍完整保留；outline:87,94-95 未同步。复核对 `staff_gallery` 87/88 的归因：丢格来自 `src/skeleton/measure_split.cpp:370-383` 的尾格宽过滤（bar 26/6/8、宽 722），**不是** `clip_header` erase；erase 仍是窄首格条件缺陷，staff_gallery/kletka 未见触发迹象（见 §5-I）。
- 影响：行结构有两套生产真相，任何行/切分/坐标系修复都要改两处或只修一处；默认产品路径不跑 `ScoreSystem`（TAB-only 系统不被支持且无根因 warning：`src/skeleton/measure_split.cpp:196` 对 `staff_lines.empty()` 返回空、`src/skeleton/api/system_plan.cpp:96-98` 直接 return；整页 TAB-only 时以泛化 `E_SKELETON_FAILED: no measure crop produced` 失败（实测 kletka 探针 exit 1（归档 `probes/verify/tabonly*.out`），非静默成功），混合页才是真静默跳过）；窄首格 `clip_header` 索引失配（`src/skeleton/crop.cpp:305-323`，**条件**；现有语料未见触发）与系统行归属叠加；另有已确认的切分启发式丢真小节（bar 26，见 §5-I）；新维护者按 outline 找错层；`--detect-systems` 的 P/V 成本/质量未成为默认基线。
- 建议：**决策点 1**：以 `purify_system_contract_spec.md` 为准，正式把“系统行”归 purify，改写 outline §1.3/1.4；skeleton 先修 TAB-only 与“无 systems 时显式 warning + 记录回退”，再决定默认打开 `detect_systems`（需 P/V fixed-dump 逐字节对比 + 耗时记录）；legacy 标 deprecated，默认路径稳定一个发布窗后删除。尾格宽过滤（bar 26）交算法报告修，不在本次迁移中顺手改规则。验证：P/V 固定 dump 的 `skeleton.json` 字节 diff、TAB-only 单测（整页泛化失败→根因 warning、混合页静默→显式 warning）、`layout_conflict` 事件/警告；风险：默认切换会改裁片框→影响 audit/golden/measure F1，必须 P0 之后单独做。

**B. writers 语义归属：装配+编码同层，CMake 依赖低估，lossy 合并靠 CLI 约定**
- 证据（**确认**）：`include/aiaomr/writers/api.hpp:20-21` include measure/skeleton，`src/writers/CMakeLists.txt:6` 只链接 common；`assemble_layout`（`src/writers/score_doc/assemble.cpp:86-400`）承担调号/拍号/反复/结尾/展开，`rhythm.cpp:140-450`/`rhythm_events.cpp:148-296` 承担时值/对齐/tie/音高；GP5 字节只在 `src/writers/gp5/encode.cpp`；tick 数学两份（`src/writers/api.cpp:22,60-65` vs `rhythm_events.cpp:18-30`）；页面 x 重建在 writers 与 CLI review 各一份（`rhythm_events.cpp:42-58`、`src/cli/review/review_page_build.cpp:31-36`）；装配 lossy 的 strict 拒绝与合并发生在 CLI（`src/cli/pipeline/write_stage.cpp:40-58`），`src/writers/api.cpp:327-331` 只查写层。
- 影响：所谓“writers=编码器”实际是“装配层+编码器”；直接调用 `assemble_layout`+`write_gp5` 拿不到 CLI 的 strict/合并语义；CMake 图低估会在未来链接符号时出问题；坐标/时值规则多份易漂移；`staff_symbols={}` 默认允许漏传（`include/aiaomr/writers/api.hpp:203-206`）。
- 建议：**决策点 2**：是否把装配拆为独立层。推荐先不新增层，保持 writers 一个 public 头，内部以 `score_doc`（语义装配）与 `gp5`（纯编码）为硬边界，新增 `write_score()`/返回合并 lossy 的公共入口或让 `write_gp5` 接收 `LayoutResult`；CLI 只传选项/记事件。同步把 CMake 改为 `PUBLIC aiaomr_common aiaomr_measure aiaomr_skeleton`（先 clean configure+链接测试）；tick 与页面 x 各收一份 helper 并补对比测试。验证：`assemble_test`/`gp5_encode_test`/`gp5_fidelity_test` 与 GP5 sha；直接 API 合并 lossy 新测；风险：中（GP5 字节与 JSON 稳定），不改 schema。

**C. CLI 业务泄漏与 cell 编排**
- 证据（**确认**）：`read_measure_cell` 在 CLI 决定多小节休止/无 TAB/audit 是否跑并合成 warning（`src/cli/pipeline/measure_cells.cpp:16-85`）；`read_staff_stage` 在 CLI 决定哪些格读 staff（`src/cli/pipeline/staff_stage.cpp:20-54`）；`MeasureCell` 类型在 measure 公共 API（`include/aiaomr/measure/api.hpp:681-704`）；CLI 另有一份 measure 汇总（`src/cli/pipeline/pipeline_measure_stages.cpp:34-63` vs `src/measure/tab/geometry.cpp:59-77`）；`recognition::RowKind→skeleton::RowKind` 逐项 switch 冗余（两者都是 `common::RowKind` 别名，`pipeline_stages.cpp:319-332`）。
- 影响：从库/GUI/测试复用流水线必须复制 CLI 逻辑；cell 契约（多小节、无 TAB、audit skipped）无 measure API 测试；outline 的无 TAB Abstain 承诺与 CLI 合成路径分叉。
- 建议：在 measure 公共 API 增加 `read_measure_cell(s)`（返回 cell 结果、error/Abstain/warning），CLI 只映射事件；`complete_cross_measure_connectors` 的相邻配对输入归 skeleton 或 CLI 显式传入；**决策点 3**：无 TAB 行按 outline 返回 `Abstain{no_tab_row}`（推荐，语义自洽）还是保留现状并更新 outline/API；若改，先冻结 `measure.json` 基线。验证：无 CLI 的 API 测试覆盖多小节/无 TAB/audit；CLI 事件快照；风险：中-高（JSON 字节/事件），放 P1。

**D. `MeasureCrop` 肥 DTO、坐标帧、白名单绕过、多套子图**
- 证据（**确认/条件**）：`include/aiaomr/skeleton/api.hpp:183-219` 明分输入/视图，但 `box` 注释称“页面坐标的网格框”（`:194`），实际写入裁片框（`src/skeleton/api/measure_cell.cpp:312,351-365`，`measure.image` 按此框裁出）；writers 读 `crop.box`、`time_beats/time_beat_type`、`multi_rest_count`（`rhythm_events.cpp:140-145,243`），均被 skeleton 标为视图；`x_ratio` 文档称“列中心/裁片宽”（`include/aiaomr/measure/api.hpp:19-21`），实现用 `tab_input` 图宽（`src/measure/api/read_measure.cpp:46-47,118`→`src/measure/api/tab_columns.cpp:120-121`），writers 另用 `tab_image.width + tab_local_box.x` 还原（`rhythm_events.cpp:51-58`）；`cross_measure.cpp:123-137` 读 `left_crop.page/system/box`；多行合并要求 `row.image` 非空（`src/measure/staff/symbols/staff_symbols.cpp:57-61`、`src/measure/staff/rest/rests.cpp:125-132`），而 CLI 默认 `keep_crop_sub_images=false`（`pipeline_stages.cpp:316-317`、`src/skeleton/api/measure_cell_rows.cpp:319-323`）→ **条件**（非 legacy 多行系统）：无 dump/review 时 staff 只走首行、rests 退回“整格图+首行线位”（`src/skeleton/api/measure_cell_rows.cpp:401-407` 才判定多行）；复核实测当前 3 份 P dump 全为 legacy `staff+tab`、`measure.rows` 为空，**未触发**。audit 对 staff/rest 二次加 `staff_local_box`（`src/measure/audit/audit_frame.cpp:42-55`、`audit_masks.cpp:167-259`）→ **条件**（`staff_local_box.x≠0`：非 legacy 多行，或整格切线失败退化为逐行切线）；复核实测 137/137 staff/crop 同宽 ⇒ `local_box.x=0`，当前 P **未触发**。staff/rest 单行与多行原点不同（`src/measure/api/crop_input.cpp:9-18`、`rests.cpp:110,231-232`、`symbols/merge.cpp:40-98`）。
- 影响：下游无法从类型判断哪些字段是契约；白名单是语法正则（改名/别名即绕过）；条件成立时默认生产路径（无 dump）与 dump 路径行为不一致，非 legacy 多行系统可能丢下层；writers/review 各自反推坐标，skeleton 改局部框语义会静默错位；audit 与 evidence 语义 bug 见算法报告。
- 建议：保持字段名/JSON 不变；**先补条件回归测试（当前 P 未触发，但修多行/坐标前必须先有红测）**：`keep_crop_sub_images=false` 多行 staff/rest、非零 `staff_local_box` audit、TAB-only、白名单别名扫描；再把输入契约收窄成显式投影（如 skeleton 提供 `MeasureInput` 或 public helper `measure_crop_input()`），measure/writers 只消费投影；`cross_measure` 相邻对改由 skeleton 导出/CLI 传入（或把 `page/system/box` 显式登记为“相邻组键”，二选一，推荐前者）；页面 x 用 skeleton 公共纯函数供 writers 与 review 共用；`box` 注释改为“裁片框=image 原点”。验证：新增契约测试 + 固定 dump 字节 diff；风险：中-高（触及多行与 audit），按“不改变默认输出”分步。

**E. 配置多源、类策略覆盖、未接通配置**
- 证据（**确认**）：CLI schema 第二份键表（`src/cli/core/config.cpp:38-117`）与各层 `load_options` 重复；未知键 CLI 报错（`:137-140`）而层内 `src/skeleton/config.cpp:6` 明确忽略、直接 API 拼错键无感；坏类型回退默认（`common::json_value`），`docs/spec/skeleton_spec.md:198` 与 `:244` 一“回退”一“报错”矛盾；`stitch_domain` 被 `options.stitch_domain_arg{"ordered_sequence"}`（`src/cli/core/options.hpp:49`）的 `else` 分支恒覆盖（`pipeline_stages.cpp:68-74`），`configs/purify.toml:22` 永不生效（**静态确定**，未单独跑 A/B）；P 强制 `enable_denoise=false`、`min_deskew_deg=max(cfg,2.0)`（`:112-118`），cfgA/cfgB 实跑产出相同；`input/page max side` 默认 8192/5120 在 CLI，help 写 4096（`options.cpp:148,150`），purify 内部 fallback 又 4096（`include/aiaomr/purify/api.hpp:193-198`）；`src/measure/config.cpp:8-12` 空实现；`StaffSymbolOptions` 无 TOML loader；`AuditOptions.min_candidate_area_deg2/max_candidates` 无读取（`include/aiaomr/measure/api.hpp:371-373`）。
- 影响：用户改配置静默无效或部分失效；新增一个键要改 TOML+层 loader+CLI schema 三处；直接 API 与 CLI 的错误语义不同；`check_config_defaults` 的 spec 覆盖仅 21/53 说明默认值/文档大面积未锁。
- 建议：每层 `load_options` 成为唯一键清单/校验器（未知键与坏类型返回 `E_CONFIG_ERROR`，与 AGENTS/CLI 对齐；若决定回退则同步 spec/测试）；CLI schema 改为由层注册表生成/校验，或删除第二份表；`--stitch-domain` 等改 `std::optional`“显式才覆盖”；P/V/S 类默认策略移入 `PurifyOptions` 默认/`configs/purify.toml`（如 `[purify.class.P]`）或 purify 的 `resolve_for_class()`；统一 4096/5120 并改 help；清理/接通死配置。验证：新增“每个合法键被读取/有默认”的检查；CLI 测试 `--config` 改变生效值（`stitch_domain` 可观察）；cfgA/cfgB 回归；风险：低-中（错误语义变化可能暴露坏配置，先校验 4 份 TOML）。

**F. 公共头膨胀与 `check_layers` 盲区**
- 证据（**确认**）：`include/aiaomr/measure/api.hpp` 743 行、`include/aiaomr/skeleton/api.hpp` 438 行（阈值约 160 行）、`include/aiaomr/common/api.hpp` 276 行；`tools/check_layers.py:183-195` 只遍历 `SRC`，`include/**` 不参与行数/include/字段检查；`:68` 只认引号 include；`:64-66` 只认 `crop/measure_crop/surface.field`；`:109` 跳过 tests；`:2` 声称接 `ctest label=health`，CMake 无该 label（`cmake/Helpers.cmake:4-14` 只有普通 label）。
- 影响：500 行规则对公共头失效；公共头是最广 API 面却无增长门；include 图检查看不到公共头 include（writers 的依赖低估即一例）；白名单越界与 `rows[]` 嵌套字段变化抓不到。
- 建议：**不拆公共头**；先修检查器（扫 `include/**`：include 方向/尖括号/斜杠 + MeasureCrop 读取点覆盖 `rows[]`、别名/指针/引用，或改为“列出读取点”白名单；行数门对公共头单列预算/显式豁免，不直接套 500 行规则；加“故意违规 fixture”自测），把 health 脚本接 ctest（先修 format，tidy 维持 report-only 并写明）。公共头只做“注释分区 + 预算评审”：阈值/校准结构标明内部标定面，长期用配置/注册表收紧，新字段须说明消费者。验证：checker 自测 + `check_layers` 能报出 `cross_measure` 越界与公共头现状；风险：低（工具改动），接门后可能需清存量格式。

**G. `common`/review 领域泄漏、CLI 前向声明内部符号、review 产出口径**
- 证据（**确认**）：`ReviewItem` 含 `angle_deg/quad/polyline/points/ellipse_axes` 领域字段（`include/aiaomr/common/api.hpp:231-247`），`src/common/review/items.cpp:19-146` 按 20+ kind 字符串分派；`src/common/review_draw.cpp:15-16` 文件级原子全局；CLI 前向声明 `common::detail::review_render_*`（`src/cli/pipeline/pipeline_stages.cpp:21-25,37-43`）；review 产物口径分裂：`layer` 把 purify/skeleton 映射为 `measure`（`src/cli/review/review_index.cpp:70-83`），purify dump 另写 `annotations.json`（`src/purify/evidence/dump.cpp:169-175`），CLI 与 Python 各写一份 index（cli 审计 P1-2，实测根 index 与 report units 不一致、残留旧 V 单元）；`--dump-level json` 仍写 `purified.png`（`src/common/review_annotations.cpp:25-35`、`purify/evidence/dump.cpp:169-175`）；`signature_*` 未进渲染分派（`src/common/review/items.cpp:142-146`、`src/cli/review/review_page_build.cpp:56`，cli 审计 P1-2）。
- 影响：common 认识 measure/skeleton 的符号形态，新符号类型要同步改 common；字符串协议无校验，已出现漏分派；内部符号跨层引用改名即断；review 产物两套 builder/命名/index 让人工审核与评估看到不同事实。
- 建议：在 common 公开只读 `ReviewRenderStats` 或让 `write_review` 返回统计，删前向声明与全局原子（动作小、低风险）；把 review 协议类型化（`kind` 枚举+shape variant/校验，未知 kind 报错/告警），或把 review 类型/绘制移到 CLI 专用模块（**决策点 4**，需改 include/构建，放 P2）；review 发布点收敛为一处（C++ 或 Python），`layer` 用真实 stage，index/units 一致性加断言；`--dump-level json` 真只写 JSON。验证：annotations schema/kind 契约测试、index/report 一致性测试、无前向声明 grep；风险：中（会改 review 产物字节，先冻结 golden）。

**H. 事件 schema、退出码、离线 stub 与静默降级**
- 证据（**确认/实跑**）：退出码实测 `--dump-level/--review-level` 非法→2、`--until/--class/--rows` 非法→1、缺必填项→106、未知选项→109、无子命令→3（`src/cli/core/options.cpp:183,187-209`、`src/cli/pipeline/pipeline.cpp:32-43`、`src/cli/core/events.cpp:17-29`），与 outline:256/README:174 的 0/1/2/3 不符；`--review-group` 未校验且用于 `remove_all`（见 §1-4）；`--provider stub` 缺 stub_path 回落 P（`src/recognition/classify/transport_stub.cpp:49-55`，`pipeline_stages.cpp:241-246` 只拦 Unknown），`--class` 时完全跳过 provider 校验（cli 审计 P1-4）；recognition 缓存键不含 `suffix.md` 内容 hash（只校验 prefix sha，`src/recognition/classify/cache.cpp:43-59`、`src/recognition/classify/prompt/store.cpp:116-130`），Unknown 结果也会被缓存（`src/recognition/api.cpp:263-281`），缓存 tmp 固定名非原子（`cache.cpp:194-210`）；事件无 `schema_version`，outline 的 `stage.done` 不存在；`review.render` 只看 `review_ms>0` 就发（`pipeline_stages.cpp:37-44`），复核实测 `--no-review --dump` 仍发该事件并写 `run.finished.review_render_ms=17.748`（dump 路径内部渲染 review）；`write.done` 数组 vs `run.finished` 计数（`pipeline_measure_stages.cpp:399-405,421-427`）；静默兜底：`purify` 把 `InputClass::kUnknown→kP`（`src/purify/api.cpp:71-72`）、writers 两处 `deg<=0→17.0`（`rhythm_events.cpp:154`、`rhythm.cpp:178`）、repeat 次数读不出写 x2 仅 warning 且 `lossy=false`（`assemble.cpp:339-346`，kletka 实跑）；measure 整格失败不写 cell/warning、review 写/复制失败只 stderr 且退出码仍 0（cli 审计 P1-5、cross_cutting P2-8）。
- 影响：脚本/GUI 无法可靠区分参数/工具/输入错误；离线测试与评估对 recognition 的覆盖是假象；事件消费者面对异构字段/多余事件；静默兜底让“不猜”出现例外且评估难发现。
- 建议：参数校验前置并统一 exit 3（含 CLI11 映射），review 清理做 group+root 双层校验：`--review-group` 白名单、`--review-root` 限定在受控生成目录且 `remove_all` 目标是其严格子路径；Python `review_root_for`/`_clean` 同约束（**P0**）；`--provider` 参数期校验，stub 缺失报参数错误，为 CLI 增加 stub 目录/配置并让 assessment 至少一个 unit 走 auto-class stub；事件 schema 写进 spec（含 `schema_version`、各事件必填字段、`lossy_reasons` 数组与计数并存），`review.render` 只在 review 路径发/或改名；静默兜底逐项决策（Unknown→错误、deg→lossy、repeat 未知→lossy 或文档化 warning），改行为前先加测试/基线。验证：CLI 退出码表驱动测试（含 106/109 映射）、review-group 越界测试、stub 回放 end-to-end、事件 snapshot；风险：中（退出码/JSON 变更需同步 assessment/脚本）。

**I. 测试、门禁、文档与评估底座**
- 证据（**确认**）：层内测试多（81 C++ 测试文件/324 `TEST_CASE`；Python 24 文件约 3,993 行），但 `src/cli/tests` 无 `run_cli/run_command/options` 测试（cli 审计 P2-2），`tests/` 无 integration/golden；真实页 fixture 需 env（`src/measure/tests/unit/test_staff_fixture.cpp` 等）；`check_units` 仅查目录 ASCII（cli 审计 P2-1）；5 个有 GP5 truth 的单元全 dev；3 个 HOLDOUT 无 GP5 准确率 truth，但有 `truth/audit_truth.json`（da_shi 26、stay/yuai 各 16 cells）与 da_shi `stitch_truth.json`，harness 正用其评分（**最小 audit/stitch 样本外指标**）；DEV/HOLDOUT 清单重叠（`yuai`/`stay_with_me`）但 `split_of` 优先 holdout（`harness_common.py:14-18,39-40`），当前不污染；`harness_stitch.py:129-147` 用 warning 文本正则作跨语言契约；`staff_gallery` 实测 87/88 格、8 处 `printed_chain_broken`：**归因已确认**——truth bar 26（6/8、宽 722）被 `measure_split.cpp:370-383` 尾格宽过滤（722×2<1495）丢弃；印刷 27–29/输出第 26–28 格读成 4/4；truth bar 30 的 3/4 提前到输出第 29 格；后续拍号整体前移一格（下一个 6/8 在 truth bar 49/输出第 48 格，12/8 在 truth bar 83/输出第 82 格），`printed_chain_broken` 8 条在 pre-WIP 88-cell 快照中已存在（首条 27≠26；由印刷号弱锚定/printed=0 引起），与尾格丢失无关；`clip_header` erase 在 staff_gallery/kletka 未见触发迹象（条件缺陷）；Python 评估阈值缺文件/坏 TOML 静默回退默认、异常未捕获成 traceback（`measure_dump.py:33-51`、`rests_dump.py:272-290`、`cli.py:156-163`，cli 审计 P1-6）；工具链 `normalize_artifacts` 与当前 report schema 脱节、`run_cli_matrix` 仅 4 case 且无入库 baseline、`tools/assessment/parity_report_lib/spec_constants.py` 引用已失效的 config 行/键（cli 审计 P2-1）；文档漂移：`staff.json` schema 注释 4/实现 5（`include/aiaomr/measure/api.hpp:723` vs `src/measure/evidence/staff_dump.cpp:212`）、`skeleton/api.hpp:408`“158 键” vs 实际 24 键、`skeleton_spec.md:198/244` 矛盾、`AGENTS.md:38` 写“节奏暂停”但 writers rhythm 已实现（**过时**）、`options.cpp:101` 仍写 M1、review spec kind 枚举落后于实测（cli 审计 P1-2）。
- 影响：结构性重构（切格、多行、坐标）缺少门禁保护；评估会漏掉重复帧/缺帧、scope 外多检与 rests 确定性；`staff_gallery` bar 26 这类启发式丢真小节未被结构门捕获；“文档即契约”的文档多处失效。
- 建议：P0/P1 把契约测试补成“失败模式测试”（MeasureCrop 白名单/别名、`keep=false` 多行、坐标帧、无 TAB、退出码、配置覆盖、lossy 合并、stub 回放）；加一条 C++ 跨层 smoke/golden（小静态 fixture 跑通并比稳定 JSON/GP5 sha，独立于 env-gated 真实页）；把 `check_layers`/`check_config_defaults`/`check_spec_counts` 接 ctest `health`，`check_format` 覆盖未跟踪文件（`tools/check_format.py:42-64`），检查器自测；`staff_gallery` bar 26 丢格已确认来自 `measure_split.cpp:370-383` 尾格宽启发式：先加“窄尾小节（6/8）”金丝雀，再由算法报告决定规则/阈值修复——不要先改规则；文档漂移集中一次 docs-only 修正并加 schema 常量单一来源；holdout 的 audit/stitch 小集样本外指标与 GP5 truth 扩容按算法报告与计划执行。验证：`ctest` + health + 新契约测试；风险：低（测试/文档），但 `staff_gallery` 结构修复会改输出，需评估重冻。

**J. 跨层重复概念与大函数/可读性热点**
- 证据（**确认**）：灰度亮度整数公式在 common 之外 11 处重复（5 文件）（`src/purify/video/frame_cleanup.cpp:86-93,140,181`、`src/purify/video/music_roi.cpp:32`、`src/purify/api.cpp:297-300,344,368`、`src/purify/p_flow.cpp:50-54,76-78`、`src/skeleton/api/ui_barline.cpp:40,82`），直接违背 outline §1.1:61-63“全链路唯一灰度口径”；tick 数学、measure 汇总、反复圆点判据各两套（见 B/C）；大函数：`assemble_layout` 315 行、`detect_band_header` 315 行、`build_cell_rhythm` 282 行、`validate` 207 行；8 个 TU 在 420–486 行、逼近 500 硬上限（`src/purify/page_finalize.cpp` 486、`src/writers/gp5/encode.cpp` 483、`src/measure/staff/rest/rests.cpp` 459、`src/writers/score_doc/rhythm.cpp` 452、`src/cli/pipeline/pipeline_measure_stages.cpp` 431、`src/skeleton/meta/meta.cpp` 427、`src/measure/staff/rest/rest_template_match.cpp` 427、`src/skeleton/meta/measure_signatures.cpp` 424；cross_cutting P2-7）。
- 影响：灰度舍入/预处理口径可能分叉；tick/汇总/坐标多份实现让“改一处”变成“改多处”；大函数混合多职责，TU 临近上限使下一次功能改动就可能触发 `check_layers` 失败。
- 建议：P2 顺序执行，先做逐字节不变项：用与现公式一致的整数 luma helper 替换 11 处副本（不要顺手把现有循环改成 `gray_pixels` 的 cv 路径，除非有像素级 golden）；tick/汇总/坐标各收一份并加对比测试；大函数先打 snapshot/golden 再纯机械拆分（与功能改动分开提交）；字形归一化/模板不合并（§4 红线 3）。验证：单测 + 固定 dump 字节 diff + `check_layers`；风险：低（灰度/helper，可逐字节验证）到中（拆大函数，行为敏感）。

## 6. 降耦合与可读性优先级路线

> 执行阶段与任务 ID 以计划文档为准（计划 §1：P0-0..P0-17；§2–§4：A1–A11/B1–B7/C1–C6；§5：P2-1..P2-8）。本节只给架构依赖映射与“为什么这个顺序”，不重复计划验收；不再另立一套 P0/P1/P2 任务标签。

**阶段 P0（计划 §1：先冻结行为，再正确性/安全止血）**
- P0-0 基线/红测框架；P0-1 review 清理 group+root 安全；P0-2..P0-16 已确认/条件正确性（tie/尾格/单线/audit/mute/滑线/S/repeat/事件/退出码/stub/多行/audit 偏移/TAB-only/窄首格）；P0-17 附点真实面积门。证据与影响见 §5 B/C/D/H/I，验收见计划对应行。
- 契约测试/金丝雀（计划 P2-5）与 P0 修复同步增补，不后置：跨层 golden、CLI 参数/退出码、多行、窄尾 6/8、窄首格、TAB-only、单线、跨小节 tie、休止后/dead tie。

**阶段 P1（计划 §2–§4：边界/契约/算法/泛化）**
- 架构：A1 系统行归属与 legacy 删除；A2 measure cell 下沉与无 TAB 语义；A3 类策略回 purify；A4 MeasureCrop/坐标；A5 writers 装配边界；A6 配置单源；A7 公共头预算/`check_layers`；A8 `common`/review 与 CLI 前向声明；A9 review/dump/annotations/index 单一发布点；A10 事件 schema/退出码；A11 Python 评估/holdout 口径。
- 算法：B1 OCVDE/Decision/evidence 语义；B2 模板匹配核心；B3 灰度/二值/连通域/几何 helper；B4 去样本补丁/比例几何；B5 skeleton/header/beam/TAB 决策表；B6 rescue budget/trace；B7 等价重构纪律。
- 泛化：C1 真实 GP5 holdout 与 truth 扩容；C2 DEV/HOLDOUT 互斥；C3 LOO/扰动/OOD/消融/敏感性；C4 阈值 registry；C5 评估可信度；C6 指标与报告模板。

**阶段 P2（计划 §5：性能/门禁/清理）**
- P2-1 线程嵌套；P2-2 per-cell 预处理/线 mask 复用；P2-3 rest 热点与 S/V 回退；P2-4 门禁 fail-closed；P2-5 测试拓扑；P2-6 工具/脚本归档；P2-7 文档漂移；P2-8 死代码/大函数/TU 拆分。

**不要动**：见 §4 红线（公共头不拆；计划中 A4/A8/B1/P0-5 等经评审的新增类型/字段为例外，须先写清公共契约/预算）。系统行归属、writers 拆层、无 TAB 语义、猜测兜底口径、配置/registry 归属等开放决策以计划 §8（D1–D7）为准；拍板前用固定 dump + 契约测试锁现状。

## 7. 未验证与限制

- 本报告未运行构建、`ctest`、`run_assessment` 全链路、真实 VLM/网络；S 语料为空（无 S 评估单元）；未做像素级视觉确认。`check_format`/`check_tidy` 为会话外 lead 运行；`check_layers`/`check_config_defaults`/`check_spec_counts` 已复跑一致。
- 行号基于 `HEAD=e8d9a1b` + 11 个 WIP 文件；WIP 引入的行为变化（beam/rest 扫描、`measure_split` 等）可能改变部分结论；合并后需复核。
- 触发频度未测/当前未触发：`clip_header` 窄首格索引失配（`src/skeleton/crop.cpp:305-323` 条件明确、staff_gallery/kletka 未见触发迹象）；多 staff 系统的 `keep=false` 降级与 audit 非零 `staff_local_box` 偏移（当前 3 份 P dump 全为 legacy `staff+tab`、`measure.rows` 空、137/137 staff/crop 同宽 ⇒ `local_box.x=0`，**未触发**；仅非 legacy 多行/整格切线失败退化为逐行切线时成立）；`staff_gallery` bar 26 归因已确认（`measure_split.cpp:370-383` 尾格宽过滤），**不是** `clip_header`；S 页 `source_frames` 错映射已静态确认但无 S 语料/单测，影响范围未测；现有语料未见 TAB-only 系统（整页以泛化错误失败、混合页才静默）。文中“条件/待验”不应当作已发生的线上故障。
- 样本外评估口径（对齐修订后的 ledger §1.3）：3 个 HOLDOUT 无 GP5 准确率 truth，但有 `truth/audit_truth.json`（da_shi 26、stay/yuai 各 16 cells）且 da_shi 有 `stitch_truth.json`，harness 正用于评分（`docs/architecture/assessment.md:634-636`、`harness_report.py:129-157`）；因此存在最小 audit/stitch 样本外指标，但无 GP5/note 级样本外准确率；DEV/HOLDOUT 清单重叠当前被 `split_of` 的 holdout 优先规则隔离。
- 未独立核对：各算法阈值/准确率（算法报告负责）；`python/aiaomr_assess` 全量业务逻辑与 24 个测试文件逐行；`tools/assessment/parity_report_lib`、`webui`、`check_config_defaults_lib` 内部；recognition 真实 deepseek 路径（无 key/网络）；性能收益除 kletka 基线外均为静态估算，未做 A/B。独立复核（`verification.md`）覆盖 Top 12 风险（tie/audit/多行/S/TAB-only/holdout 等），未覆盖全部层审计结论。
- 旧审计区分（对照 `cross_cutting.md` §9）：`docs/archive/review/coupling_review.md:195-208` 的拆分/耦合债已基本兑现；但“层边界无违规”、`m2_skeleton_review.md` 的 `skeleton.toml` 未接线等旧结论**已过时/已修**（同文 navigation/`key_major` 等仍成立）；旧 review 未列出的新问题（`cross_measure` 越界、CLI 前向声明、`stitch_domain` 失效、退出码 3、`check_layers` 盲区、stub 不可达、review/index 分裂、`staff_gallery` bar 26 丢格、跨小节 tie 实跑断链、audit 拒绝框进 mask）以本报告与六份原始审计 + 复核为准。
- 写作边界：本报告只写 `docs/archive/review/20261214_architecture_audit.md`；未改业务代码、outline/survey、其它 docs；未 commit/push；临时产物在 `build/tmp/audit/{probes,scripts}/`，工作底稿归档在 `docs/archive/review/20261214_audit_evidence/`。
