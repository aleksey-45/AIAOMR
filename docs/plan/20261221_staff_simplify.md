# staff 几何识别整理（P0/P1/P2，2026-12-21）

## 边界

只整理 **beam / stem / dot** 这三块纯几何规则代码，目标是**更短的函数、明确的状态边界、
更少的重复管道和更低的阅读成本**。不改阈值、不改算法判定、不改公开 API、不引入分类器；
不跑 10 单元 A/B（按要求），以现有测试、truth 计数与 health 门禁验证行为不回退。

三块工作写作用域互不重叠，由三个子代理并行完成，root 负责计划、集成、构建、测试和提交。

| 项 | 子代理 | 写作用域 |
|---|---|---|
| P0 横梁 | beam-refactor | `src/measure/staff/beam/**` |
| P1 符干 | stem-refactor | `src/measure/staff/symbols/stems_marks.cpp`、`stem_scan.cpp`、`stem_scan.hpp` |
| P2 附点 | dot-refactor | `src/measure/staff/marks/dot_scan.cpp`、`src/measure/internal/dot_scan.hpp` |

root 独占：计划/文档、`src/measure/tests/**`（必要时仅适配内部签名，不改语义）、最终构建测试、提交。
子代理不运行构建、不跑 A/B、不提交；root 集成后统一验证。

## P0：横梁（主要可读性热点）

现状：`beam/` 约 1,078 行 `.cpp`；`BeamAdaptive` 同时承载阈值和诊断计数器；三个 build 入口
（`build_band` / `build_band_or_pair` / `build_band_or_pair_staffline_retry`）重复包装；
`detect_beams` 同时负责排序、配对、合并、认领、数层和 9 处 `AIAOMR_DEBUG_BEAM` 输出。

目标：

1. 拆分 `BeamAdaptive`：不可变的实测阈值（thresholds）与可变的诊断计数器（diagnostics）分开；
2. 用一个 `BeamContext` 收拢 binary/deg/staff_lines/options/thresholds/diagnostics，减少
   6–8 个参数的层层传递；
3. 把散落的 `getenv + fprintf` 收进一个 debug helper，主流程只在阶段边界记录；
4. 合并 build/retry 包装：一个无副作用的 build 结果（band + reject 原因），重试和计数在
   orchestration 层处理；保留现有 gate 顺序、重试条件和阈值；
5. 从 `detect_beams` 抽出“按 stem 汇总 band 并计算层数”的 helper，主函数只保留阶段调用；
6. 保留 `detect_beams` 两个重载签名、`BeamMark`/`Stem` 输出和 debug 计数含义，不改判定。

验收：构建通过；beam/dot/stem 现有 C++ 测试全过；生产代码净减少（目标至少 ~80 行，以实际
为准）；没有新增阈值，没有删除任何回归防护。

## P1：符干（去 O(n²) 分组 + 抽 helper）

现状：`stems_marks.cpp` 的 `read_stems_and_marks` 内用嵌套 `groups × members` 做和弦分组；
`stem_scan.cpp` 的 `find_band`/`best_side_candidate` 把顶点选择、列扫描、竖带扩展混在一起。

目标：

1. 用输入已按 `cx`/`cy` 排序的事实，把分组改成**线性相邻扫描**（每格最多几十个符头；
   这不是性能热点，但不该保留 O(n²) first-fit 写法）；helper 名和输入约定写清；
2. 把“选择和弦贴头顶点/符头”提成小 helper，简化 `attach_head`/`vertex` 的手工遍历；
3. 把“生成列信息 → 找合格竖带 → 选最优”拆成命名步骤；保留左右侧、上/下、Otsu/hysteresis
   两次重试、所有 Stems 阈值和几何判断；
4. 不改 `Stem` 数据、不改 `stems` 输出顺序、不改 `detect_beams` 入参。

验收：现有 stem/beam 测试、truth STEM counts 相关回归全过；分组helper 在现有输出上等价；
生产代码净减少。

## P2：附点（局部整理）

现状：`detect_dots` 对每个符头遍历全部 `DotCandidate`，再窗口过滤；`collect_dot_candidates`
把尺寸/面积/aspect/填充率的接受逻辑都堆在循环里。

目标：

1. 抽出单个候选的接受 helper（尺寸带 + 真实填充率），主循环只做遍历；
2. 按 x 建候选索引（排序索引 + 窗口 lower_bound），避免每个 head 全扫所有 candidates；
   匹配候选仍按到 head 的距离、原候选顺序做稳定排序，保持 `max_dots_per_note`/`used` 语义；
3. 抽出一个 `match_dots_for_head` 或等价 helper，降低 `detect_dots` 嵌套；
4. 不改 Dots 阈值/窗口/尺寸比，不改休止附点调用路径和 `DotMark` 输出。

验收：`test_dot_scan` 与 measure/writers 相关测试全过；稳定排序/tie 语义与旧实现一致；
生产代码不增。

## 集成与验证

- 子代理完成后 root 通读 diff，检查无阈值/判定语义改动、无越界文件；
- `build_all.bat`；C++ 7 套测试（预期 223 cases / 13,947 assertions）；
- pytest 64；health 7/7；`check_layers --strict-submodules`、`check_format`、`git diff --check`；
- **按用户要求不跑 A/B**；因此不声明与基线的逐字节输出对照，行为依赖现有测试与 truth 回归。
- 记录生产净行数到本文件末尾。

## 结果（2026-12-21）

三个子任务均已完成并集成；**没有跑 10 单元 A/B**（按用户要求），因此不声称与旧输出逐字节
一致。现有测试与 health 门禁全过。

| 项 | 生产 `src` 净变化 | 结果 |
|---|---:|---|
| P0 横梁 | **−26 行**（430+/456−） | `BeamThresholds` / `BeamDiagnostics` / `BeamContext` 拆开；`build_pair_band` 收拢补中点+过厚谱线重试；`scan_stem_pairs`、`assign_stem_layers`、`collect_beams` 拆出；9 处 `getenv` 集中为 `debug_enabled/debug_log`。未达到计划里 ~80 行的估计：结构体/拒因/上下文本身约 +45~50 行，抵消了去重收益；保留了诊断粒度。 |
| P1 符干 | **−25 行**（153+/178−） | `group_chord_heads` 改为按已排序 `cx` 的线性扫描（带输入契约注释）；`scan_columns` / `attachment_head` / `find_band` 直接返回 `StemCandidate`；`best_side_candidate` 变为 guard→attach→scan→find→select。Stems 阈值、双向 Otsu/hysteresis、`Stem` 字段/顺序未改。 |
| P2 附点 | **−6 行**（93+/99−） | 新增 `accept_dot_candidate`、`match_dots_for_head`；`x_order` + `lower_bound` 窗口检索替代每 head 全扫；距离排序以 `(距离, 原下标)` 显式保留旧 stable_sort tie；`used`/`max_dots_per_note`/窗口/阈值不变。 |
| **合计** | **−57 行**（676+/733−） | 测试代码 0 改动；没有新增阈值、依赖或分类器。 |

P0 的 debug 输出有一处可观察差异：删除了 `measure_beam_adaptive` 开头恒为 0 的
`[beam-rej]` 行；4 条原本含字面 `\\n` 的日志改为真正换行。字段、真实 reject 计数和判定
不变。其余阶段调用顺序、gate 顺序、重试条件、`BeamMark`/`Stem` 输出保持不变。

验证（真实运行）：

- `build_all.bat` 通过；
- C++ 7 套测试 **223 cases / 13,947 assertions** 全过；
- `pytest` **64 passed**（需用默认 TMP；把 TMP 指到 `build/tmp` 会让既有
  `test_clean_review_root_rejects_uncontrolled[root]` 因“build/tmp 是受控根”而失败，与本次改动无关）；
- health **7/7**；`check_layers --strict-submodules`、`check_format`、`git diff --check` 通过；
- C4 registry 已重建（435 条，样本引用 138 行；无阈值改动）。

未做：A/B 输出对照、5 单元 truth 重跑（按用户要求不跑 A/B）；P0 的 debug 输出未做逐字
对照；跨 reader/离线性能未测。后续若需要，可基于现有测试与明确样本做定向输出核对，但不
把 A/B 作为本次重构的验收前提。
