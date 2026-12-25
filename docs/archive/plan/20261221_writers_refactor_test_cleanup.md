# writers 结构整理 + 低价值测试删除计划（2026-12-21）

范围：`include/aiaomr/writers/api.hpp`、`src/writers/**`（含 writers 测试）。
依据：上一轮只读审查（结构/耦合 14 项；测试删除判断）。

目标：去重复、去死代码、收窄隐式状态，删掉锁实现/锁重构过程的测试。
不改公开 API、`ScoreDocument` JSON schema、GP5 字节、warnings/lossy 顺序、判定阈值；
不引入新抽象、工厂、分类器。

## 边界与不做

- 不重写 GP5 字节写入（格式本身线性）；不合并类型；不加 adapter/注册表。
- 不改阈值语义：`crop.deg<=0 → 17.0` 留在原处另案（涉及阈值纪律/诊断策略）。
- 不改 warning/lossy 文案与顺序、strict/原子写语义（测试断言可放松，产出不可变）。
- 不跑 10 单元 A/B；用现有测试 + 全量 C++ + health 门禁；GP5 字节 golden 必须原样通过。
- 测试只删高置信度项；新增仅两条行为回归：重复 index 取第一份、装配/写层 lossy 合并顺序。
- 一项一次提交、可单独回滚。W0/W1 保行为；W2 只改两处“非法输入”下已分叉的口径（显式行为变化）。

## W0 纯删除 / 显式化（无行为变化）

1. [assemble.cpp:165](../../../src/writers/score_doc/assemble.cpp#L165) 删
   `BarlinePlan::repeat_close_defaulted` 死字段（真正计数在 `MeasureLoopState`）。
2. `rhythm_internal.hpp` + `rhythm_events.cpp` + `rhythm.cpp`：`collect_events` 去掉只增不读的
   `int* unknown_heads, int* double_dots` 及 `rhythm.cpp` 里两个局部变量。
3. `rhythm_events.cpp` 删 `tab_column_page_x` 转发包装及声明；`rhythm_align.cpp` 直接调
   `skeleton::tab_page_x`。
4. [assemble.cpp:447-449](../../../src/writers/score_doc/assemble.cpp#L447-L449) 删不可达的
   `measures.empty()` 检查（`validate_display_order` 已拒空
   crops，`append_measures` 每格至少产 1 条）。
5. [rhythm.cpp:169-179](../../../src/writers/score_doc/rhythm.cpp#L169-L179) `CellRhythmState`
   改用 C++20 designated initializers（字段名显式）。
6. `api.hpp` 注释按实现修正：staff 音高兜底只 warning、不进 lossy；`columns_dropped` 只数
   落在休止上的列（无符头列已是 `defaulted`）。
7. `encode.cpp`：把 `write_beat` 的 >7 音符检查挪到 `write_sorted_notes` 的 `array<7>` 写入处
   （就地返回 error），保护与使用点同处，错误文案不变。
8. `api.cpp`：把校验链（`validate_header/note/beat/measure/append_lossy_reasons/validate`
   约 250 行）整体搬到 `score_doc/validate.cpp`，`api.cpp` 只调 `detail::validate_document`，
   函数体不变（契约里 validate 本就列在 score_doc 名下）。

验收：writers 测试（测试清理之外）全过；字节 golden 不变；公开头无变动。

## W1 去重复（保行为）

1. `rhythm_align.cpp`：抽 `apply_tab_tie(writers::Note&, const measure::TabNote&, CellRhythmState&)`，
   `fill_tab_beat` 172-179 与 `emit_orphan_beat` 207-216 共用；tie 规则只留一处。
2. `rhythm_events.cpp`：`collect_events` 只拆两段——
   - 休止段 211-238 → `append_rest_events(events, rests, crop, bar_ticks)`；
   - slur 段 241-268 → `annotate_slurs(events, connectors, notehead_count)`，必须在 sort 之后调用。
   事件生成/排序键/输出顺序不变。
3. `assemble.cpp` `append_measures`：抽“每显示格常量”（key/time/有效拍号等）与
   repeat/alt/barline 落位 helper，只留一个展开循环，去掉重复的 `offset == count - 1` 判断。
   若 diff 超过 ~120 行或顺序不可证，放弃本项，W0/W1 其余照做。
4. **不拆 `CellRhythmState`**：把 16 字段拆成更多 struct 是净 churn；只删 helper 用不到的字段
   入参/返回值，不动不必要的地方；不变量写入注释。

验收：warnings、lossy code 及顺序、alignment JSON、GP5 字节逐一不变。

## W2 单源化（两处行为变化，单独提交）

1. **effective_key 单源**：`assemble.cpp:46-61` 与 `rhythm.cpp:32-46` 两份实现。新增
   `score_doc/score_meta.hpp+cpp` 的 `detail::effective_key(meta, display)`，两处删本地副本。
   统一口径：从 `meta.key`（缺省 C/1）开始，按 `key_changes` 顺序推进，忽略 `measure<=0`，
   遇 `measure>display` 停（assemble 的“遇未来停” + rhythm 的“忽略非正”）。
   合法 skeleton 输出不变；非法（`measure<=0`/乱序）时不再出现小节头调号与音高上下文不一致。
   测试：`measure<=0` 被忽略；同一格 header 与音高用同一 fifths。
2. **index→cell 映射单源**：assemble 的 `index_measure_data` 第一份胜出 + lossy；
   `build_rhythm` 里 `cells_by_index[cell.index()] = &cell` 最后一份胜出。改为 assemble 内
   遍历 `measures.cells` 一次建 `index→const MeasureCell*` 的 **first-wins** 表（同 index 的
   measure/rests 都取第一份），`index_measure_data` 由该表派生，并把它传给 `build_rhythm`
   （改内部签名），删除 rhythm 内建图。测试：两份同 index 不同 fret/拍号，断言 beats 取第一份。

## 测试删除

基线 writers 测试 10 文件 / 52 `TEST_CASE`；删后预计约 48。逐条给出接管者：

| 位置 | 删什么 | 接管者 / 理由 |
|---|---|---|
| `gp5_encode_split_test.cpp:130-147` | “拆分前字节一致”sha 用例 | 重构产物；`gp5_encode_test` features sha 锁同一编码路径 |
| `gp5_encode_split_test.cpp:184-195` | 直调 `detail::encode_gp5` 的 >7 音符用例 | 公开路径不可达（validate 先拒）；detail 是内部 |
| `gp5_encode_split_test.cpp:149-182` | 不删，搬进 `gp5_encode_test.cpp` | 255/256 上限是公开 E_WRITE 行为 |
| `gp5_encode_test.cpp:311-322` | 两次写出逐字节一致 | 固定 sha golden 已覆盖确定性 |
| `rhythm_test.cpp:257-266` | `collect_events` 的 `doubles/unknown` 断言 | 出参 W0 删除；同用例 268-276 的公开断言保留；删后该文件去掉 `rhythm_internal.hpp` include |
| `write_score_test.cpp:98-143` | “旧分步路径 parity” | `write_score` 就是 assemble+write_gp5；改写为合并顺序断言 |

改写而非删除：

- `write_score_test.cpp`：在 LayoutResult strict 用例里加“装配 + 写层同时有损”的文档
  （layout.lossy 含 `navigation_dropped`，某小节 beats 清空），非 strict 断言
  `lossy_reasons` 顺序为 `["navigation_dropped", "empty_measure", ...]`（装配在前），
  strict 拒绝且不落盘。
- 放松逐字错误文案断言：`write_score_test.cpp:171-172` 的整串 `==`、split 的 warning 原文、
  split:160/169 的整句 error → 只断言 ErrorCode + code/关键片段；顺序断言不放松。

明确保留（避免误删）：

- `rhythm_tie_test.cpp` / `validate_tie_test.cpp`：各状态转移（跨小节、和弦局部、rest/dead/empty、
  迟到 tie）都是真实 bug 回归；
- `gp5_encode_test` 的 minimal/features sha、cp936、JSON 往返/错枚举、empty measure/empty beat lossy；
- `assemble_test`（展开/反复/拍号/非法输入）、`rhythm_test` 的 dot_count 单源/无符头列/staff 音高/
  时值不足不补休止、`assemble_rhythm_order_test` 的对齐诊断（alignment.json schema）；
- `staff_pitch_test.cpp`：保留（调号/还原号/加线/未知谱号/最低把位是领域规则，非平凡工具）。
  若以后坚持只测公开入口，可把关键用例折进 `rhythm_test` 的 staff-only 用例再删，不属本计划。

## 验证

- 改动前记录基线：writers test exe 的 cases/assertions；全量 C++ 测试、pytest、health 7/7。
- 每步：`cmake --build build/ninja --target aiaomr_writers_tests` 并运行；最终跑 common/cli/
  measure/skeleton/writers/purify/recognition 全部 `*_tests.exe`（fixture env 按 AGENTS）。
- health 7 项（layers/format/config_defaults/spec_counts/units/calibration_registry/px_thresholds）
  与 `check_layers --strict-submodules`、`git diff --check`；C4 无阈值改动，若行号引用变再按
  工具要求处理。
- W1 额外：对一份现有 `assemble_layout + write_gp5` 文档比对前后 `to_json` 与 GP5 sha；
  W2 只在构造的重复 index / 非法 key_change 输入上允许变化（新测试显式锁住）。
- 计划末尾记录生产净行数（src+include 非测试）与实际 cases/assertions。

## 验收与回滚

- 公开 API / JSON schema / GP5 字节 / 警告顺序不变（W2 两处非法输入除外，且测试写明）。
- 测试数下降但真实分支覆盖不降（逐条对照上表）；warnings/lossy/strict/错误路径仍有测试。
- 每项独立 commit；W2 两项分开提交、可回退到 W1 后状态。
- 顺序敏感：warnings、lossy_reasons、alignment.columns 的 push 顺序是对外契约，先固定断言再拆。

## 风险

1. 顺序敏感：拆函数不得改 push 顺序；先加/保留顺序断言再动。
2. 重复 index 取第一份会改非法输入的 beats/rests；W2 单独提交并加显式测试。
3. effective_key 忽略 `measure<=0` 与 assemble 现行为不同；只影响非法 meta，先确认 skeleton
   无其它生产者，测试锁住。
4. 删测试/删符号前 grep 全仓引用（`rhythm_internal.hpp` 仅内部；`detail::encode_gp5` 只被
   api.cpp 与旧测试引用）。

## 结果（2026-12-21，已完成）

- W0/W1/W2 全部落地；W1.3 `append_measures` 已做（`prepare_crop` 抽显示格参数、反复/小节线/结尾
  /beats 查找提到展开循环外），diff 在约定范围内。
- 生产净行数（`src+include` 非测试，含新文件）：**+60 行**（tracked +217/−500；新增
  `validate.{hpp,cpp}` 305 行、`score_meta.{hpp,cpp}` 38 行）。增量来自迁文件的新头/新命名空间
  样板与两处小 helper；判定、输出、阈值未改。
- writers 测试：**52 cases / 494 assertions → 49 cases / 472 assertions**（−3 cases / −22）。
  删 4 个 case（split parity、直调 detail 的 >7 音符、两次写出确定性、write_score 旧分步 parity）；
  新增 1 个 case（有效调号单源 + measure<=0 忽略）；重复 index 取第一份、合并顺序断言并入现有
  case。`gp5_encode_split_test.cpp` 整文件删除（255/256 边界 case 移入 `gp5_encode_test.cpp`）。
- 行为变化仅两处（均在 W2、已有回归）：重复 index 的 beats/rests 取第一份 cell；`effective_key`
  忽略 `measure<=0` 的 key_change。
- 门禁（真实运行，2026-12-21）：7 个 C++ 测试 target 构建通过；`ctest --test-dir build/ninja`
  **14/14 passed**（7 health + 7 测试套）；writers 49/472；pytest **67 passed**；
  `check_layers --strict-submodules` exit 0；`check_format` exit 0；`git diff --check` exit 0；
  C4 registry 未改（无阈值改动，health_calibration_registry 通过）。
- 未做：10 单元 A/B、Guitar Pro oracle 重跑（GP5 字节 golden 原样通过，编码路径未改）。
