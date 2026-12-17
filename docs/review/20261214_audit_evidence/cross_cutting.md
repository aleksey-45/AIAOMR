# AIAOMR 全仓横切审计（架构 / 耦合 / 可读性 / 工程健康）

- 审计员：cross-audit（task-6，只读）；对象：当前工作区；日期：2026-12-14。
- 方法：通读 6 个 public `api.hpp`、各层 CMake、全部 `src/` 非测试文件的 include 与关键消费点；实际运行 tools 静态检查；用只读临时脚本统计函数/TU 行数、重复构造与确定性风险。
- 限制：未构建、未跑 ctest/assessment、未访问网络、未执行 git 写操作（`check_format`/`check_tidy` 内部只读 git diff）；算法精度不在本文范围。

## 0. 结论摘要

- **未发现 P0**（崩溃/数据损坏/静默丢产物级别）；层间 include 方向、OpenCV/curl 隔离和产物确定性总体良好。
- **但“只读 public API + MeasureCrop 白名单 + cli 只编排”三条边界已有实际破口**：measure 跨小节代码读白名单外的 `page/system/box`；CLI 前向声明调用 `common::detail` 内部符号；CLI 承担了 P/V 类策略和 measure 输入契约补偿。
- **检查器本身存在系统性盲区**：`check_layers.py` 只扫 `src/**`（不含 `include/**`），只认引号 include 与 `crop.<field>` 字面量；`include/aiaomr/measure/api.hpp` 已 743 行（>500）却通过。它声明的 `ctest label=health` 当前并不存在。
- 配置/文档/退出码的“多源真相”是当前最集中的契约债：`stitch_domain` 配置被 CLI 无条件覆盖、坏类型回退 vs spec 称报错、退出码 3 基本未实现、`staff.json` schema 注释 4/实现 5。
- 重复概念里**最值得动**的是：灰度公式 11 处重复（违背 outline §1.1）、writers tick 计算两套、measure 汇总统计在 CLI 重写；**不建议动**的是模板数据/归一化与各层领域枚举的强行合并。

## 1. 实际依赖图与公共 API 暴露面

### 1.1 实际 include / CMake 依赖（非测试）

`src/` 内 `#include "aiaomr/<layer>/..."` 的层间边（直接计数）：

```
cli -> common 20, recognition 3, purify 5, skeleton 10, measure 10, writers 4
purify -> common 39, recognition 4
skeleton -> common 1, purify(经 public 头/间接) ; 直接 aiaomr 头仅 common 1 + 本层 12
measure -> common 19, skeleton 3
writers -> common 7, measure 6, skeleton 6
recognition -> common 11
common -> 仅 common
```

- 与 outline 允许图一致：`recognition→purify→skeleton→measure→writers`，无反向边；未发现 `<aiaomr/...>` 尖括号 include；OpenCV/curl 未进入 public 头（`common`/`purify`/`skeleton`/`measure`/`recognition` 的 OpenCV、curl 均 PRIVATE）。
- CMake 实际：`common` PUBLIC json/toml + PRIVATE opencv；`recognition` PUBLIC `recognition_api` + PRIVATE opencv/curl；`purify` PUBLIC `recognition_api` + PRIVATE opencv；`skeleton` PUBLIC `purify`；`measure` PUBLIC `skeleton`；`cli` 链接五层 + CLI11。方向干净。
- **CMake 图低估的边**：`writers/api.hpp:20-21` 直接 include `measure/api.hpp`、`skeleton/api.hpp`，但 `src/writers/CMakeLists.txt:6` 只 `PUBLIC aiaomr_common`；当前 writers 只消费这些头的类型/枚举、未调用其链接符号，所以能编过，但依赖声明与真实头依赖不一致（见 P2-2）。
- `skeleton/api.hpp:151` 在公共 DTO 内嵌 `purify::MergePart`，使 writers 消费者传递依赖 purify/recognition；当前只有两处消费，暂可接受，但属于类型归属的隐式契约（见 §5）。

### 1.2 六个 public 头职责（physical lines）

| 头 | 行数 | 主要内容与评估 |
|---|---:|---|
| `common/api.hpp` | 276 | Result/Error/ErrorCode、RowKind、Warning、Rect/PointF、Image+IO、JSON/配置、sha256、DumpOptions、Review*、`json_number`。职责混杂但都是跨层基础值；Review 段（`:224-264`）偏展示且仍在扩张，暂不拆头（见 §8）。 |
| `recognition/api.hpp` | 76 | ImageProfile/RecognizeOptions + 缓存相关参数；最聚焦。 |
| `purify/api.hpp` | 228 | Mask/RowLine/ScoreSystem/PurifiedPage/Report + 30+ 项 PurifyOptions + StitchDomain；选项面大，但字段均有契约注释。 |
| `skeleton/api.hpp` | 438 | 结构/记号 DTO + **8 组 114 个阈值字段** + SkeletonOptions + build/dump；阈值结构体把“配置面”放进了公共头。 |
| `measure/api.hpp` | 743 | TAB/staff/rest/audit DTO + 4 组阈值（`MeasureThresholds`/`RestThresholds`/`StaffSymbolOptions`/`AuditOptions`）+ 近 20 个公开函数声明；暴露面最大，混合输入契约、算法参数、序列化与审计。**超出 500 行限制但不受 check_layers 约束**。 |
| `writers/api.hpp` | 214 | ScoreDocument/Beat/Note/LayoutResult/WriteOptions + assemble/write/dump；include measure+skeleton（outline §1.1 允许）。重复定义 `SlideKind`/`BarlineStyle`（见 §5）。 |

### 1.3 层边界：干净项与泄漏点

**干净/值得保留**

- 值语义 API：跨层只传值/const 引用，无指针句柄、无全局可变业务状态；`Image`/`Rect`/`Warning`/`RowKind` 在 common 共享，避免了旧版枚举漂移。
- 确定性：非测试生产代码**没有** `unordered_map/set`；时间/时钟只用于 timings/事件（如 `purify/api.cpp:102,219`、`review_draw.cpp:29-36`）；输出容器用 `std::map`/显式排序，未发现随机数或时间入决策。
- 产物写入：writers 先 `.tmp` 再原子改名（`writers/api.cpp:345-356`）；缓存损坏/旧 schema 当 miss（`recognition/classify/cache.cpp:166-173`）。
- `cli/main.cpp` 仅 3 行；旧耦合 review 要求的大文件拆分（CLI 40 文件、purify、client、prompt、overlap、ui、review）已落地（见 §9）。

**泄漏/隐式契约**

1. `measure` 白名单外的字段读取：`cross_measure.cpp:123-137` 的 `adjacent()` 读 `left.page/system/box`（`Box.y/y1/x/x1/height`），而 `measure/api.hpp:8-14` 明确列这些为“一律不读”，outline §1.5:108 要求不接触全局结构。变量名 `left/right` 绕过了 `check_layers.py:64-66` 的 `crop.<field>` 正则。
2. `MeasureCrop` 嵌套字段也不在契约检查内：`measure` 读 `crop.rows[].kind/image/lines/local_box/box`（`staff_symbols.cpp:57-58`、`rests.cpp:126-148`），只登记了顶层 `rows`；新增 `MeasureRow` 字段不会触发检查。
3. CLI 对层内实现的依赖：`pipeline_stages.cpp:21-25,37-43` 前向声明并调用 `common::detail::review_render_total_ms()/review_render_calls()`，实现/声明在 `common/review_draw.cpp:15-25`、`common/review_draw.hpp:14-15`（内部头）。这是无 include 的跨层符号访问，check_layers 看不到。
4. CLI 承担层策略：`prepare_purify_options`（`pipeline_stages.cpp:59-124`）硬编码 P 类关 denoise、`min_deskew_deg≥2.0`、输入/输出默认 8192 vs 5120，V 类打开 `stitch_gaps/clean_video_ui/system_stitch`；流式净化仅显式 `--class P`（`:159-166`）。`measure_cells.cpp:24-35,50-67` 直接读 `multi_rest_count/time_beats/time_beat_type` 并合成 `MeasureData/RestData/CoverageAudit`。这些是层语义，不是编排。
5. writers 重建坐标：`rhythm_events.cpp:42-58` 的 `staff_page_x/tab_page_x` 与 `:144-145` 从 `crop.box + staff_local_box/tab_local_box + x_ratio*tab_image.width` 反推页面 x；`CLI review_page_build.cpp:31-36` 另有一份 `staff_frame_of`；`rhythm_events.cpp:32-40` 重新判定“多 staff 行”。坐标空间没有类型（对比 survey §5.1 建议的 PagePx/CropPx/Deg），是散落的隐式契约；`skeleton` 改裁片/局部框语义会静默错位。
6. writers 的默认空 staff：`writers/api.hpp:203-206` 的 `staff_symbols = {}` 默认允许调用方漏传；漏传时 TAB 列全部走 orphan 默认四分音符并记 lossy（`rhythm.cpp:156-247`），不静默但容易误用；outline §2 的签名本来没有该参数。
7. `assemble_layout` 的 lossy 与写层 lossy 的合并、`strict` 的装配侧拒绝发生在 CLI（`write_stage.cpp:34-58`），`writers/api.cpp:327-331` 只检查写层 lossy；outline §1.6 所称“统一进 WriteResult”目前靠 CLI 约定维持，直接调用 API 的调用方需自建同样合并。

## 2. 实际运行的工具输出（真实退出码）

```text
$ .\.venv\Scripts\python.exe tools\check_layers.py --verbose
ok: 409 个源文件，层契约、行数与目录结构均通过            EXIT=0

$ .\.venv\Scripts\python.exe tools\check_format.py
src/measure/staff/beam/scan.cpp: changed lines are not clang-format clean
src/skeleton/measure_split.cpp: changed lines are not clang-format clean
src/skeleton/system/lines.cpp: changed lines are not clang-format clean
src/skeleton/tests/unit/test_tab_line_recovery.cpp: changed lines are not clang-format clean
EXIT=1   （只检查 vs HEAD 的改动行；不排除并行工作区改动）

$ .\.venv\Scripts\python.exe tools\check_config_defaults.py
summary total: configs=4 checked=53 ok=52 drift=0 skip=1 spec_covered=21/53
stderr note: skeleton_spec.md 未找到匹配 SkeletonOptions 的“默认”表；measure_spec.md 未找到 ReadOptions 的
PASS: configs/api.hpp/spec 默认值三方一致                 EXIT=0

$ .\.venv\Scripts\python.exe tools\check_spec_counts.py
thresholds=114 groups=8 config_options=2 runtime_only=4 keys=24
ok 阈值组 = spec: 8 vs 8 / ok config 键 = spec: 24 vs 24
PASS: spec 阈值/键/配置项数字与代码、配置一致             EXIT=0

$ .\.venv\Scripts\python.exe tools\check_tidy.py
scope = 10 .cpp (changed vs HEAD)；total warnings=13 errors=0 skipped=0 failed=7
check_tidy: PASS (report only; use --strict to fail)       EXIT=0
stderr: clang-tidy 7 次 analysis failed；7 个文件显示 "[error]" 但计 0 warning/0 error
```

说明：`check_layers.py:2` 写“接 ctest label=health”，但 `cmake/Helpers.cmake` 与各 CMakeLists 只注册 7 个层测试（label=cli/common/measure/...），**health 未接入 ctest**；`README.md:258-265` 把它列为手工提交前检查。`check_format`/`check_tidy` 都只覆盖 changed-vs-HEAD 的文件，不是全量门。本轮未运行 `check_gallery_*`（依赖 fixture/语料，只读审计未跑）。

## 3. 分级问题（P0 / P1 / P2）

### P0（未发现）

未发现崩溃、产物损坏、静默丢文件或不可恢复错误。写盘路径采用 `.tmp` + 原子改名（`writers/api.cpp:345-356`），失败不落半成品；缓存失败不落盘（`recognition/api.cpp:275-280`）。

### P1（边界/契约/配置，收益高、多数低风险）

**P1-1 measure 违反自己的输入白名单（实际越界，而非仅检查器漏报）**
- 证据：`cross_measure.cpp:123-137` 用 `left.page/system/box` 判相邻；`measure/api.hpp:8-14` 将其列为禁止字段；CLI 在 `cli/pipeline/staff_stage.cpp:41-42` 调用 `complete_cross_measure_connectors` 并传入全部 crops。
- 影响：measure 对 skeleton 的裁片布局/页系统划分产生隐式依赖；换一个“不提供 page/system”的 MeasureCrop 实现会静默错判跨小节 tie/slur。
- 建议：二选一需拍板：① 把相邻格分组/配对从 measure 移出（CLI 或 skeleton 输出相邻对），measure 只接局部 pair；② 若 `page/system/box` 是跨小节弧合法输入，登记进 `MEASURE_ALLOWED_FIELDS`、更新 `measure/api.hpp:8-14` 与 outline §1.5，并让检查器识别 `left_crop`/指针/别名。

**P1-2 check_layers 的系统性盲区，导致 P1-1 和 743 行公共头漏检**
- 证据：`tools/check_layers.py:24,183-195` 只遍历 `SRC`（`src/**`），`include/**` 完全不参与行数/include/字段检查；`:68` 只匹配引号 include；`:64-66` 只匹配变量名 `crop/measure_crop/surface` 的 `.field`（漏 `left.page`、`temp.box`、`->`、别名、helper 参数）；`:109` 跳过所有 `tests`；`:2` 声称接 ctest health，但无对应 add_test。
- 实证：`include/aiaomr/measure/api.hpp` 743 行（>500）却通过 409 文件检查；`cross_measure.cpp:124-133` 的非白名单读取通过。
- 建议（低风险）：① 扫描范围加 `include/**`（至少行数与公共头 include 方向）；② include 正则兼容 `<...>`/反斜杠/宏；③ MeasureCrop 检查扩展到 `rows[]` 与已知别名、指针访问，或改为“列出 MeasureCrop 字段读取点”白名单；④ 把 check_layers/check_config_defaults/check_spec_counts 真正接进 ctest 的 health label（与 `README` 对齐）。

**P1-3 CLI 通过前向声明访问 common 内部符号**
- 证据：`pipeline_stages.cpp:22-25` 在 `namespace aiaomr::common::detail` 声明 `review_render_total_ms()/review_render_calls()`；`:37-43` 调用；定义在 `common/review_draw.cpp:15-25`，仅由内部头 `common/review_draw.hpp:14-15` 声明，`common/api.hpp` 的公开 API 中没有这两个函数。
- 影响：违反 AGENTS §2.3“层间只通过 API”；内部符号改名/隐藏即断，且 check_layers 看不见。`g_review_render_*` 还是文件级原子全局（`review_draw.cpp:15-16`），与“无全局可变状态”的精神有张力。
- 建议：在 `common/api.hpp` 增加只读的 review 计时查询（或在 common 内直接发事件/由 CLI 用已有 timings 计算），不要前向声明内部符号；改动面小。

**P1-4 CLI 承担层策略与 measure 输入契约补偿；`stitch_domain` 配置实际失效**
- 证据：`pipeline_stages.cpp:59-124`（P/V 硬编码策略）、`:159-166`（仅显式 P 走流式）、`measure_cells.cpp:24-35,50-67`（读 `multi_rest_count/time_*`、合成空结果）；`configs/purify.toml:22` 的 `stitch_domain` 在 `purify/config.cpp:52-59` 被读取，但 `pipeline_stages.cpp:68-74` 无条件用 `run.stitch_domain_arg` 覆盖，而其默认值固定为 `"ordered_sequence"`（`options.hpp:49`，`options.cpp:137-139` 无“是否显式传入”判断）。
- 影响：`--config` 改 `stitch_domain` 不生效且无 warning；“cli 只编排”名存实亡；measure 输入契约在 CLI 与 measure 两处解释。另 `options.cpp:148,150` help 写 “V/S 4096”，实际 `pipeline_stages.cpp:103-105` 是 5120，`purify/api.hpp:193-198` 的 effective fallback 又是 4096，默认值三源。
- 建议：`--stitch-domain` 改为 `std::optional<std::string>`（未显式传则尊重配置）；把 P/V 类默认策略下沉到 `PurifyOptions`/配置或 layer 的 `prepare_options`；CLI 只负责参数装配与调用。4096/5120 统一到一处并改 help。

**P1-5 “无 TAB 行”的 Abstain 契约与实现不一致**
- 证据：outline §1.5:109-110 规定“没有 tab 行时整格 `Abstain{no_tab_row}`，不报错”；实际 `read_measure.cpp:54-60` 对 `deg<=0`/`context.strings<=0` 返回 `E_MEASURE_FAILED`，`tab/geometry.cpp:33-34` 对空 `tab_lines` 返回 fatal `missing_tab_lines`；CLI 在 `measure_cells.cpp:27-30` 直接跳过调用，合成空 `columns` + `tab_row_missing` warning（不是 Abstain），其余下游把“空 columns”当正常可扫格。
- 影响：直接调用 `read_measure` 的 API 使用者拿不到 outline 承诺的 Abstain；CLI 与层契约分叉，`measure.json` 中该格看起来与“无数字的合法格”相同（只是 warning 不同）。
- 建议：需 lead/outline 拍板。若以 outline 为准：`read_measure` 在确认无 TAB 行时返回 `abstain={no_tab_row}`（CLI 不再预读/合成）；若保持现状：更新 outline 与 `measure/api.hpp:665-667` 的说明，并在 API 层给出可区分原因（Abstain 或 warning）。改动会改 JSON 字节，需冻结基线/更新测试。

**P1-6 配置/默认值/错误语义多源，坏类型与未知键行为不一致**
- 证据：CLI 在 `cli/core/config.cpp:38-152` 维护第二份合法键表（与四层 `load_options` 重复；例如 skeleton 24 键在 `config.cpp:62-97` 与 `skeleton/config.cpp` 各写一遍）；CLI 对未知键报 `E_CONFIG_ERROR`（`:137-140`），层 `load_options` 明确“未知键忽略”（`skeleton/config.cpp:6`、`skeleton/api.hpp:426`）；坏类型一律回退默认（`common/api.hpp:131-161`、`skeleton/tests/api/config_test.cpp:75-88`），而 `docs/spec/skeleton_spec.md:244` 写“坏类型报错”，同文件 `:198` 又写“坏类型回退默认、未知键忽略”；AGENTS.md:155 写“未知键报错”。`check_config_defaults` 只映射 `src/<layer>/config.cpp` 实际读取的键，不检查 CLI schema，也不覆盖 `skeleton_spec` 的 22/24、`measure_spec` 全部 9 键（spec_covered 21/53）。
- 影响：新增键要改 TOML + layer config.cpp + CLI schema 三处；漏改 CLI schema 会在运行时报 unknown key，漏改 layer 则静默不生效；坏类型在 CLI/直接 API 下都静默回退，只有 spec 声称报错。
- 建议：以 `check_config_defaults` 的注册表为唯一键清单，生成/校验 CLI schema；明确并统一“坏类型”策略（推荐报 `E_CONFIG_ERROR`，与 CLI 未知键一致，并更新 spec/测试；若保留回退则改 spec）；修复 `skeleton_spec` 两处互相矛盾的表述。

**P1-7 退出码契约与文档不符**
- 证据：outline §3:256 与 `README.md:174` 均写 `0 成功 / 1 输入、处理失败 / 2 写出、工具失败 / 3 参数错误`；实现 `events.cpp:17-29` 只把 `kToolError/kWriteFailed` 映射为 2，其余全部 1；`pipeline.cpp:32-43` 对非法 `--until`/`--class` 返回 `kInputError`→1；`options.cpp:187-197` 对非法 `--dump-level/--review-level` 硬编码返回 2；仅“无子命令”返回 3（`options.cpp:208-209`）；CLI11 解析错误路径也未映射。CLI 测试只有 `write_command` 的退出码断言（`write_stage_test.cpp:192-231`），无参数错误退出码测试。
- 影响：脚本/GUI 依据文档无法稳定区分参数错误；`run_cli_matrix.py` 当前若以现有退出码为基线，会把错误契约固化。
- 建议：确定一套错误码→退出码分类（参数/配置错误 3；工具/写失败 2；其余 1），改 `fail()` 与 options/pipeline 的显式返回，并加 CLI 参数错误测试（先确认评估脚本是否依赖旧值）。

**P1-8 灰度公式 11 处重复，违背 outline §1.1 的“唯一灰度口径”**
- 证据：outline §1.1:61-63 明确“全链路唯一灰度口径 common::gray_pixels……各层不得再保存自己的灰度循环”。实际仍有 `(r*299+g*587+b*114)/1000` 的内联副本：`purify/video/frame_cleanup.cpp:86-93,140,181`（3 处）、`purify/video/music_roi.cpp:32`、`purify/api.cpp:297-300,344,368`（3 处）、`purify/p_flow.cpp:50-54,76-78`（2 处）、`skeleton/api/ui_barline.cpp:40,82`（2 处）；外加 `common/image.cpp:178-183` 自己的 fallback 循环（3 通道路径用 `cv::COLOR_RGB2GRAY`，`:167-172`）。
- 影响：口径/舍入可能漂移（cv 路径与整数截断路径并存；本次未做数值对比）；新增图像处理会继续复制该公式；与 outline 的显式约束冲突。
- 建议（低风险、可逐字节不变）：在 common/api.hpp 增加与上述整数公式完全一致的内联 `luma_rgb` 小工具，先替换 11 处副本；**不要**顺手把现有循环改成 `gray_pixels` 的 cv 路径，除非先有像素级 golden 对比。长期再由 `gray_pixels` 统一。

### P2（重构/清理/可读性，收益中低，部分需 golden 保护）

**P2-1 静默 fallback 与 Result 尖锐边**
- `purify/api.cpp:63-75` 的 `to_purify_class` 把 `InputClass::kUnknown` 映射为 `PurifyClass::kP`（无错误/无 warning）；CLI 在 `pipeline_stages.cpp:241-246` 拦住了 Unknown，但直接调用 `purify` 的调用方会静默按 P 净化，违背 outline §1.2:71“不静默猜”。建议返回 `kInputError` 或显式 `PurifyClass::kUnknown`（需更新 API/spec）。
- writers 两处把 `crop.deg<=0` 静默当 17.0：`rhythm_events.cpp:154`、`rhythm.cpp:178`；measure 对同样输入直接报错（`read_measure.cpp:54-56`）。应为 warning/lossy 或拒绝。
- `Result<T>::value()/take()`（`common/api.hpp:66-68`）在错误态返回默认值而非断言/异常，误用即空值；当前未发现具体误用，是 API 设计上的“静默失败”通道，建议至少改名/加断言或在文档标注 precondition。

**P2-2 writers 的坐标/统计契约没有共享抽象；tick 数学两套**
- 坐标重建：`rhythm_events.cpp:42-58,144-145` 与 `review_page_build.cpp:31-36` 各自实现 `box + local_box` 偏移；`rhythm_events.cpp:32-40` 另判多行。建议在 skeleton public API 提供“符号局部坐标→页面坐标”的纯函数（或明确文档 + 契约测试），不要只靠两处公式保持一致。
- tick 数学：`writers/api.cpp:22,60-65,235-236` 与 `rhythm_events.cpp:18-30` 各定义 `kTicksPerQuarter=960`、时值→tick、小节 tick；严格校验与装配若漂移会出现“装配认为合拍、写层报 mismatch”。建议抽 writers 内部头一份（或 common 小工具），加单元测试对比。
- 结果聚合：measure 的 `detail::summarize`（`measure/tab/geometry.cpp:59-77`，被 `api/json.cpp:99-103` 使用）与 CLI `count_measures`（`pipeline_measure_stages.cpp:34-63`）重复口径，注释也自承“口径一致”。建议公开 `measure::summarize` 或共用内部函数，避免 `measure.json.summary` 与 `measure.done` 漂移。
- CLI 的 `recognition::RowKind`→`skeleton::RowKind` 逐项 switch（`pipeline_stages.cpp:319-332`）是冗余的：两者都是 `common::RowKind` 的别名（`recognition/api.hpp:27`、`skeleton/api.hpp:22`），可直接赋值，减少新增枚举值时的漏项。

**P2-3 反复圆点判据在 skeleton 内两份实现**
- 证据：阈值已统一在 `SkeletonThresholds::Common`（`skeleton/api.hpp:236-246`，注释还写“拆分会导致行为漂移”），但检测逻辑仍有两套：`measure_split.cpp:15,84-127` 与 `system/marks/barlines.cpp:19,95-119`（各自定义 `1.5/2.5` 行位置，分别用 connectedComponents 与 ink_band/glyph_components）。建议抽 skeleton 内部 `repeat_dots` 共享函数；需用现有 split/marks 测试保证等价。

**P2-4 字形归一化/模板匹配 3 套实现（不建议现在合并）**
- 证据：measure `tab/tab_glyphs.cpp:68,112,148,303-326`（自写 area resize + 5 抽头高斯 + cosine）；skeleton `printed/glyph.cpp:28,130-155,182`（cv::resize+`GaussianBlur`+cosine）；skeleton `marks/templates.cpp:26,117-154,150`（同样 0.8 sigma + cosine）。三者都是“16x24 letterbox + σ=0.8 + cosine”的旧 `tab/glyphs.py::normalize` 系谱，但重采样实现不同。
- 建议：**不要为去重直接合并**——三处阈值均经真实样本标定，归一化微差会改分数。若要做，先冻结 gallery/golden，再用同一 helper 逐步替换并比对；短期仅在文档/注释中互相引用。

**P2-5 死字段/死代码/半接通配置**
- `AuditOptions::min_candidate_area_deg2`（`measure/api.hpp:371`）与 `max_candidates`（`:373`）无任何读取；`audit_measure` 只用 `min_uncovered_ratio`（`audit.cpp:71`）；task-80 后 `CoverageAudit::candidates` 恒空（`measure/api.hpp:362-364`、`audit_dump.cpp:117` 标 `candidates_removed=true`），但 CLI 仍统计 candidate 数（`pipeline_measure_stages.cpp:272-285`，恒 0）。建议删除两个无效字段或标 deprecated，并在 summary 明确“已移除”。
- `StaffSymbolOptions::Stems::gap_px`（`measure/api.hpp:413-416`）注释称“M5 起不再读取”，确无读取（`stem_scan.cpp:199` 用 `gap_deg`）；删除或标 deprecated。
- `ErrorCode::kNotImplemented`（`common/api.hpp:30`）仅映射到字符串（`error.cpp:11`），无生产者；`kProcessingError` 也近乎未用（仅 recognition 两处）。可清理或补使用约定。
- `MeasureCell::index()`（`measure/api.hpp:681-697`）三者皆空时返回 0 作为哨兵；writers 以 `cells_by_index[cell.index()]` 建表（`rhythm.cpp:432-434`）。当前 index 从 1 起不冲突，但空 cell 会以 key=0 混入；建议返回 `optional<int>` 或断言非空。

**P2-6 文档/注释漂移（均有 file:line）**
- `include/aiaomr/measure/api.hpp:723` 写 `staff.json` 为 `schema_version=4`；实际 `src/measure/evidence/staff_dump.cpp:212` 写 5，测试也断言 5（`staff_dump_test.cpp:145`）。
- `measure/api.hpp:119-120` 写“附点不在本期（后续 dot pass 再加）”，但 `StaffRest` 已有 `dotted/dot_count/dot_boxes`（`:140-142`），且附点 pass 已接入（AGENTS §1.4、`StaffSymbols::dots` `:302`）。
- `skeleton/api.hpp:408` 写“不计入 158 键”；当前 `configs/skeleton.toml` 仅 24 键（`check_spec_counts` 输出 `keys=24`；`docs/spec/skeleton_spec.md:191`），`SkeletonThresholds` 有 114 字段 8 组；`:427` 写“与 configs/skeleton.toml 的键一一对应”，实际仅 24/114 个阈值可配（spec §4 已说明 8 组中仅 4 组可配）。
- `skeleton_spec.md:198`（缺键/坏类型回退默认、未知键忽略）与 `:244`（缺键回退默认、**坏类型报错**）自相矛盾；实现见 §3 P1-6。
- `options.cpp:148,150` help 的 V/S 4096 与 `pipeline_stages.cpp:103-105` 的 5120、`purify/api.hpp:193-198` 的 4096 三处不一致。
- AGENTS.md:38 仍写“节奏（时值/Beat）暂停，待重新设计”，而 writers `rhythm.cpp` 已实现 staff→时值/Beat 推导（outline §1.6:123-137 已描述）；AGENTS 是工作手册，需同步，否则新 agent 会误判现状。
- `skeleton/api.hpp:151` 嵌入 `purify::MergePart` 没有公共头层职责说明；若后续仅 skeleton/writers 消费，建议在注释明确“跨层值类型，purify 拥有”。

**P2-7 大函数与临近 500 行的 TU**
- 函数 >300 行（按花括号配平扫描）：`assemble_layout`（`writers/score_doc/assemble.cpp:86-400`，315 行）与 `detect_band_header`（`skeleton/meta/meta.cpp:39-353`，315 行）。200–300 行：`build_cell_rhythm`（`rhythm.cpp:140-421`，282）、`read_rests`（`measure/staff/rest/rests.cpp:108-373`，266）、`validate`（`writers/api.cpp:71-277`，207）等。
- 非测试 TU 接近 500 硬上限：`purify/page_finalize.cpp` 486、`writers/gp5/encode.cpp` 483、`measure/staff/rest/rests.cpp` 459、`writers/score_doc/rhythm.cpp` 452、`cli/pipeline/pipeline_measure_stages.cpp` 431、`skeleton/meta/meta.cpp` 427、`measure/staff/rest/rest_template_match.cpp` 427、`skeleton/meta/measure_signatures.cpp` 424；测试 `test_staff_fixture.cpp` 498（仅余 2 行）。`LINE_EXEMPTIONS` 为空，下一次功能改动就可能触发 check_layers 失败。建议在 P2 阶段优先拆 `assemble_layout`（按 header/barline/repeat/ending/measures 分 helper，行为敏感需 snapshot）与 `detect_band_header`（角色识别分段），并在拆前冻结相关 golden。

**P2-8 测试拓扑与错误可观测性**
- 测试统计（只读脚本）：C++ 81 个测试文件 / 324 个 `TEST_CASE` / 45 个 `SECTION`，全部在各层 `src/<layer>/tests`；`tests/` 只有 `support/` 3 个头，**无 `tests/integration`/`golden`/`assessment` C++ 测试**。Python 侧 24 个测试文件（约 3,993 行）+ `tools/assessment` 承担端到端/评估；C++ 侧只有零星确定性断言（如 `recognition/tests/api/dump_test.cpp:59`、`staff_dump_test.cpp:198-201`），没有全链路 C++ golden。
- 契约盲点：没有测试能抓到 `MeasureCrop` 白名单绕过（P1-1）、CLI 退出码契约（P1-7）、`stitch_domain` 配置在 CLI 路径是否生效（P1-4）、`configs` 与 CLI schema 是否一致（P1-6）、`assemble_layout`/`write_gp5` 直接组合时的 lossy 合并（§1.3-7）。
- 可观测性：measure 单格读失败“不产生 cell、不写 warning，只 stderr + 事件 failures 计数”（`pipeline_measure_stages.cpp:248-253`、`cell_failure.hpp:11-19`），只读 dump 的消费者可能把失败当缺失；review 写出失败只 stderr（`review_page.cpp:87-93,140-154`）、`update_review_index` 超时只 stderr（`review_index.cpp:108-113`）、review 复制 gp5 失败只 stderr（`pipeline_measure_stages.cpp:368-383`），退出码仍 0。建议至少在 `run.finished` 加 `review_errors`/`cells_failed` 字段或统一 warning，保持主链不阻断。
- 工具门禁：`check_tidy` 10 个文件中 7 个 analysis failed 仍 `PASS`；`check_format` 报 4 个改动文件不干净但不在 ctest；`check_layers`/`check_config_defaults`/`check_spec_counts` 均未接 ctest。建议至少把后三者接进 health label；tidy 在环境修复前保持 report-only 并在 README 说明。

## 4. 公共 API / 配置 / 序列化 / 缓存 / 确定性核对表

| 面 | 结论 | 证据 |
|---|---|---|
| Result / Abstain / Error | 主链基本用 `Result<T>`；但“无 TAB 行”用 CLI 空值+warning 替代 Abstain（P1-5）；`purify` 把 Unknown 静默当 P（P2-1）；writers 对 deg≤0 静默 17.0（P2-1）；measure 整格失败不写 cell/warning（P2-8）。 | 见对应条目 |
| options / TOML / defaults | 4 份 TOML 的 53 键值与应用默认 52/53 一致（skip `recognition.string_count=0`）；但 CLI 另有一份键表 + 类策略覆盖；`stitch_domain` 失效；4096/5120 三源；bad type/unknown key 语义分裂。 | `check_config_defaults` 输出；P1-4/P1-6/P2-6 |
| dump / review 输出 | 文件名与 API 注释大体一致：measure.json=`schema_version=2`（`measure/api/json.cpp:97`）、rests/audit/annotations=1、skeleton=1、score_doc=1；review `annotations.scale` 恒 1.0 与注释一致（`common/api.hpp:260-261`、`review_annotations.cpp:42`）。**唯一硬漂移**：staff.json 注释 4/实现 5（P2-6）。skeleton dump 实写 `measure_*.crop.png` + 可选 `staff.png/tab.png`（`skeleton/api/json.cpp:313-331`），API 注释只列 crop。 | `measure/api.hpp:706-741`、`skeleton/api.hpp:434-436`、`common/api.hpp:224-264` |
| schema_version | recognition 有单一常量 `kProfileSchemaVersion`（`recognition/api.hpp:21`）并被 prompt/cache 校验；其余层版本号是散落字面量（impl + test + 注释各一份），staff 已因此漂移。建议各层至少提一个内部常量供 serializer/test 共用，不必进公共 API。 | `staff_dump.cpp:212` vs `measure/api.hpp:723` |
| 缓存 | 只有 recognition 有缓存；键 = 输入指纹 + prompt_version + schema_version + model + string_count_hint + thumbnail_version（`cache.cpp:43-58`）；损坏/旧 schema 当 miss；失败不缓存；`store` 用 remove+rename（`cache.cpp:205-210`，非原子替换但 miss 可恢复）。**缺“层/算法版本”**：仅靠 prompt/schema 版本，识别后的解析/layout 逻辑变化不会失效旧缓存。 | `recognition/classify/cache.cpp:33-59,156-175`；outline:170 |
| 确定性 | 非测试代码无 `unordered_*`、无随机数、时钟仅进 timings/事件；输出经 `std::map`/显式排序；`json_number` 固定 4 位（`common/api.hpp:266-274`）。未发现确定性硬伤；但 `sort` 相等键的 tie-break 未逐一审计。 | 只读 grep + `common/api.hpp:266-274` |
| 错误/退出码 | 文档 0/1/2/3 与实现不符（P1-7）；`kNotImplemented` 空转（P2-5）。 | `events.cpp:17-29`、`options.cpp:187-209`、`README.md:174` |

## 5. 跨层重复概念清单

| 概念 | 位置 | 判断/建议 |
|---|---|---|
| 灰度/亮度公式 | 生产 12 处，common 外 11 处（5 个文件；见 P1-8） | **真实重复且违背 outline 红线**；用同公式内联 helper 替换，勿无 golden 改 cv 路径。 |
| tick 时值数学 | `writers/api.cpp:22,60-65,235-236`；`rhythm_events.cpp:18-30` | **真实重复**，同一层内两份；抽 writers 内部头。 |
| 结果汇总 | `measure/tab/geometry.cpp:59-77` vs `pipeline_measure_stages.cpp:34-63` | **真实重复**；公开/共用 summarize，保证 JSON 与事件同源。 |
| 反复圆点判据 | `skeleton/measure_split.cpp:84-127` vs `skeleton/system/marks/barlines.cpp:95-119` | **真实重复**（阈值已统一，逻辑未统一）；抽 skeleton internal helper。 |
| 坐标重建 | `writers/rhythm_events.cpp:42-58`；`cli/review/review_page_build.cpp:31-36` | **隐式重复**（跨层）；提供共享 helper + 契约测试，或把页面坐标放进 DTO。 |
| 字形归一化/模板匹配 | `measure/tab/tab_glyphs.cpp`；`skeleton/system/printed/glyph.cpp`；`skeleton/system/marks/templates.cpp` | 同源但**已分层标定**的重复；不建议直接合并，先冻结 golden 再评估。 |
| 模板数据 | skeleton `printed/glyph_templates.hpp`（印刷号二值）vs measure `tab/tab_glyph_templates.cpp`（软模板） | 注释明确“不读本表”，**有意分离，不要合并**。 |
| 领域枚举副本 | `measure::SlideKind`（`measure/api.hpp:50-57`）vs `writers::SlideKind`（`writers/api.hpp:39-46`，映射 `rhythm.cpp:38-56`）；`skeleton::BarlineKind`（`:94-101`）vs `writers::BarlineStyle`（`:82-86`，映射 `assemble.cpp:211-243`）；`measure::RestKind`（`:120-129`）vs `writers::DurationValue`（`:28-36`，映射 `rhythm_events.cpp:60-80`）；`skeleton::AccidentalKind`（internal `common.hpp:113`）vs `measure::AccidentalKind`（`:159`）；`recognition::InputClass` vs `purify::PurifyClass` | 领域→编码/输出映射是合理边界，**不要统一枚举**；建议给映射加穷举/契约测试；`InputClass::kUnknown→P` 需修。 |
| 证据/警告/审计类型 | `common::Warning`（统一）；measure `Evidence`/`CoverageAudit`；writers `LossyReason`；recognition/purify/skeleton 无独立警告类型（别名/复用 common） | 无重复 warning 结构；Evidence/Audit 仅 measure 有，暂不需要提 common；`PurifyWarning/SkeletonWarning/measure::Warning` 三个别名同一类型，只是命名噪声，低优先。 |
| deg↔px 换算 | `std::lround(...*deg)` 约 127 处/40 文件（measure 47、skeleton 77、purify 2、cli 1） | 多数是一行简单乘算，**不建议全局替换**；只在新增代码用统一 helper（如 `deg_px(deg, value, min=1)`）并保持已有取整语义。 |

## 6. 可读性 / 工程健康 / 测试拓扑

- 规模：`src+include` 415 个 C++ 文件、约 52k 行；最大层 measure 111 文件/14.2k（非空行口径），purify 109/13.9k，skeleton 71/10.8k，cli 40/4.0k，writers 21/3.9k；`include` 6 头共 1,975 行。
- 可读性总体尚可：命名/单位/文件头契约注释较一致，跨层 DTO 有明确“输入契约 vs dump/review 视图”分段（`skeleton/api.hpp:183-188`、`measure/api.hpp:1-16`）。主要问题是 **2 个 315 行函数**、**8 个 TU 在 420-486 行且硬上限 500**、以及公共头 743 行绕过限制（P2-7/P1-2）。
- 测试拓扑：层内 unit/api 覆盖较全（尤其 measure 65 cases、purify 86、skeleton 56）；writers 无独立 `tests/api` 目录但 `assemble_test/gp5_encode_test` 调用公共 API；跨层/端到端主要靠 Python assessment 与 CLI matrix，C++ 层缺 integration/golden/评估测试（P2-8）。缺 CLI 参数/退出码、配置覆盖、MeasureCrop 白名单、跨层坐标契约的失败模式测试。
- 工具健康：`check_config_defaults` 通过但 spec 覆盖率仅 21/53（skeleton 2/24、measure 0/9）；`check_spec_counts` 只覆盖 skeleton，且不验证 TOML 键是否真的被 `config.cpp` 读取（只验证字段存在）；`check_tidy` 7/10 分析失败仍 PASS；`check_format` 4 文件不净；三者未接 ctest（`check_layers` docstring 的 health label 不存在）。建议：health 三脚本入 ctest、tidy/format 在 CI 或提交脚本里显式门（tidy 先修环境/编译库）。

## 7. 重构优先级（收益 / 风险 / 改动面）

| 优先级 | 项 | 收益 | 风险/改动面 | 建议 |
|---|---|---|---|---|
| **P0** | 无 | — | — | — |
| **P1** | 修 check_layers（include/、尖括号、别名/指针、rows[]、接 health） | 立即抓住已存在的 P1-1 与 743 行公共头；长期防止边界回潮 | 低风险；`tools/check_layers.py` + ctest/CMake + 少量 README 说明 | 先做；补一个“故意违规”的自测（fixture 或临时目录） |
| **P1** | 解决 cross_measure 白名单越界 | 去掉 measure 对页面/系统布局的隐式依赖 | 中风险；`measure/staff/cross_measure.cpp` + `api.hpp` + 测试；行为需与 `test_cross_measure` 对齐 | 与 lead 拍板“移出 measure”或“登记白名单”，二选一 |
| **P1** | 去掉 CLI 对 `common::detail` 的前向声明 | 消除无 include 的跨层符号依赖 | 低风险；`common/api.hpp`/`review_draw.*`/`pipeline_stages.cpp` | 只为 review 计时，改成公开只读查询或 CLI 本地统计 |
| **P1** | 修 `stitch_domain` 配置失效 + 类策略/默认值归位 | 恢复 `--config` 生效与单一默认源；减轻 CLI 业务化 | 低-中；`options.hpp/.cpp`、`pipeline_stages.cpp`、`purify/config.cpp`/API | `--stitch-domain` 用 optional；5120/4096 统一并改 help |
| **P1** | 统一 config 契约（CLI schema 单一来源、坏类型/未知键语义） | 新增键不再三处改；消除“spec 说报错、实现回退” | 中；`cli/core/config.cpp`、四层 config.cpp/docs/spec/tests | 先定语义（推荐 bad type 报错）再改；兼容现有 4 份 TOML |
| **P1** | 修退出码契约 | 脚本/GUI 有稳定错误分类 | 中；`events.cpp`、`options.cpp`、`pipeline.cpp` + CLI 测试 + 评估基线 | 需确认 `run_cli_matrix`/assessment 是否依赖旧码；参数错误→3 |
| **P1** | 灰度公式去重（同公式 helper） | 满足 outline §1.1，避免未来舍入漂移 | 低；common + 5 个文件 11 处；可逐字节不变 | 用同整数公式 helper，不动 cv 路径；加单测 |
| **P1** | 无 TAB 行 Abstain 语义对齐 outline（或改 outline） | 恢复层 API 自洽，CLI 不再补偿 | 中-高（改 JSON 字节）；`read_measure.cpp`、`measure_cells.cpp`、outline/spec、测试 | 需 lead 决策；若保持现状只改文档并加显式原因 |
| **P2** | purify Unknown→P 改为显式错误；writers deg≤0 加 warning/lossy | 去掉静默猜测通道 | 低-中（可能影响直接 API 调用方/测试）；`purify/api.cpp`、`rhythm*.cpp` | 加测试后改，CLI 已先拦 Unknown |
| **P2** | writers tick 数学/结果汇总各抽一份 | 消除严格校验与装配的漂移风险；事件与 JSON 同源 | 低；writers internal + `measure` 公开/共用；纯重构 | 先加对比测试再合 |
| **P2** | 拆 `assemble_layout`（315 行）与 `detect_band_header`（315 行），处理临近 500 的 TU | 可读性/可维护性，避免下一次改动触硬上限 | 中-高（行为敏感）；需 golden/快照；不要与功能改动同提交 | 先打 snapshot，再纯机械拆分 |
| **P2** | 清理死字段/死代码（AuditOptions 2 字段、gap_px、kNotImplemented、candidates 统计、MeasureCell 哨兵） | 减小 API 误导与噪声 | 低；`measure/api.hpp`、`common/api.hpp`、CLI | 等 schema/行为冻结窗口做 |
| **P2** | 文档/注释漂移批量修正（staff 4→5、dots、158、4096/5120、spec 矛盾、AGENTS 节奏、MergePart 归属） | 降低后续误读/误改 | 低（纯文档/注释）；`include/**`、`docs/spec`、`AGENTS.md` | 可立即做，单独 docs commit |
| **P2** | 反复圆点/坐标 helper、glyph 归一化评估、枚举映射测试 | 减少重复，但要保护标定 | 中；skeleton internal / tests | repeat-dot 先做；glyph 归一化仅在 golden 齐备后 |
| **P2** | review/measure 失败可观测性（review_errors、失败 cell 列表/事件） | 用户请求 --review/读 dump 时不再“静默缺产物” | 低-中；CLI 事件/返回、可能改 JSON 兼容 | 优先加事件字段而非改旧 JSON 字节 |

## 8. 不要动（避免大爆炸/破坏现有 API）

- **不要拆 `include/aiaomr/*/api.hpp` 成多公共头**：AGENTS §3.1:106 要求每层一个 public 头，所有层/CLI 依赖这些头；尤其 `common/api.hpp`、`measure/api.hpp`、`skeleton/api.hpp`，拆头收益 < 全仓 include 改动与契约/测试风险。`common/api.hpp` 的 Review 段暂留（旧 review 的“暂不拆”结论仍成立）。
- **不要合并领域枚举**：`measure::SlideKind`/`skeleton::BarlineKind`/`RestKind` 与 writers 的 GP5 编码枚举语义不同；只加映射测试，不改类型。
- **不要合并两套数字模板/归一化实现**：skeleton 印刷号二值模板与 measure TAB 软模板已显式分离；三处 16x24 归一化均按各自样本标定，强行统一会改分数与门限。
- **不要改 `MeasureCrop` 字段名/顺序或既有 dump JSON 键/序列化顺序**：assessment/golden/CLI matrix 与 schema 测试依赖稳定字节；要改先改 outline/spec 并重冻基线。
- **不要为了去重全局替换 127 处 `lround(deg*...)`**：风格统一收益低，容易改到取整/夹紧边界；仅新代码用 helper。
- **不要顺手重构算法/TU 内部**（`purify/page_finalize.cpp`、`writers/encode.cpp`、`skeleton/meta/meta.cpp`、measure 检测算法）：这是本次横切审计的边界，且行为敏感；留给各层负责人和 M3/M4 拆分计划。
- **不要在修复前把 `check_tidy` 设成硬门**：当前 7/10 分析失败，先修环境/编译库；`check_layers` 可先接 health。
- **不要把 `Result<T>::value()/take()` 改成抛异常/全仓重构**：破坏兼容；只在新代码或关键调用点加断言/检查。
- **不要改 `archive/`、`assessment/` 语料、`third_party/`、构建产物**；本审计未触碰。

## 9. 旧 review 结论复核

- `docs/archive/review/coupling_review.md:195-208` 称的拆分/耦合债**基本兑现**：`main.cpp` 仅 3 行；CLI 拆为 40 文件；`PurifyOptions.source_ids`、各层 `load_options`/`to_json` 已在；`recognition::dump`/`purify::dump` 死参数已删。但 §6“层边界无违规”的结论**当前不再成立**（P1-1/P1-3）；“common Review 段未外移、recognition/api.cpp 未拆”仍成立（common 276 行；recognition/api.cpp 约 284 行）。
- `docs/archive/review/m2_skeleton_review.md:83-85` 称“`configs/skeleton.toml` 尚未接线、S9 统一进配置”已解决（24 键接线，`check_config_defaults` 通过）；同文 navigation 无模板/仅 warning、`key_major` 恒 true 仍成立（`meta.cpp:318`、`marks/marks.hpp:39`）。`m3tab_review.md:98` 的“M2 遗留大文件拆分仍在清单”部分完成（printed/marks 已拆子文件），`meta.cpp`/`measure_signatures.cpp` 仍 420+ 行。
- 旧 review 未列出、本次新发现：`cross_measure` 白名单越界、CLI 前向声明 `common::detail`、`stitch_domain` 配置失效、`staff.json` schema 注释漂移、退出码 3 未实现、`check_layers` 不扫 include/、config 双表。

## 10. 未覆盖范围

- 算法正确性/阈值标定/准确率（各层检测、staff 符号、TAB 读取、GP5 编码细节）——由其它审计员负责；本文只审查结构/耦合/契约。
- 未运行构建、`ctest`、`run_assessment`、真实 VLM/网络；未验证运行时性能、内存、并行竞态；结论均为静态阅读 + 工具输出。
- 未执行 `git` 写操作/未看完整 diff；`check_format`/`check_tidy` 的 changed-vs-HEAD 结果可能包含并行工作区改动，故只作为当前门禁状态记录。
- 未逐一审计 `tools/assessment`/`python/aiaomr_assess` 的业务逻辑（只统计测试拓扑与 `run_cli_matrix` 存在性）；未运行 `check_gallery_*`（依赖本地 fixture/语料）。
- 未覆盖 `archive/`、`third_party/`、`build/` 生成物、`assessment/` 各语料内容；未做公共头消费者全量清单（只读 6 个 `api.hpp` 与 `src/` include 计数）。
- 函数长度用只读花括号配平启发式扫描（覆盖多行签名），可能漏掉极少数特殊格式；行数为 physical lines。
