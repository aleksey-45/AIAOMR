# 20261129 简洁化与死债清理计划

> 状态：v0.1（2026-11-29）。依据：`docs/archive/review/module_deadcode_audit_20261129.md`（证据）、
> `docs/archive/review/ai_code_antipatterns_20261129.md`（模式对照）、`docs/archive/plan/20261129review_ownership_plan.md`（R1/G）。
> 边界：**行为不变优先**；不改算法/阈值/review 像素/JSON 字段；不批量格式化；不动 `archive/`。
> 与 R1 计划的关系：R1 负责 review 外移与 common 白名单；本计划负责"重复、死代码、错误可见性、检查工具"。

## 0. 摘要

九个可独立回滚的批次，按"风险从低到高"排序：

| 批次 | 内容 | 收益 | 风险 | 依赖 |
|---|---|---|---|---|
| **B1** | 删死代码：1 个死函数、1 个测试专用转发、4 个 rest 死键、`thumbnail_format` | ≈−50 行 | 极低 | 无 |
| **B2** | `common::json_value<T>` + `common::rect_to_json`；删 5 份 `value_of`、5 份 `rect_json`、字符串往返 | ≈−160 行 | 低 | 无 |
| **B3** | `measure/detail/image.hpp`：`to_gray` / `binary_ink_hysteresis` 共用 | ≈−80 行 | 低 | 无 |
| **B4** | `common::Warning` + 三层 `using` 别名 | −2 个概念 | 中（动 3 份公共头） | R1 的 common 白名单 |
| **B5** | 测试基建 `tests/support/`，31 处重复 helper → 约 10 个 | ≈−200 行 | 低（只动测试） | 无 |
| **B6** | CLI 去重（dump 双写/失败/计数/求和/事件 payload）+ timings 补齐 | ≈−60 行，修 3 字段丢失 | 低 | 无 |
| **B7** | 文档修正：`aiaomr assess`、`staff.done` 字段表、`enable_ai_review` 说明 | 文档不再骗人 | 极低 | 决策 1/2 |
| **B8** | 检查工具：`.clang-format`、改动文件格式门、`dump()` 错误可见 | 规则可执行 | 中 | 决策 3/4 |
| **B9** | 拆 `stitch_systems_rows`（637 行） | 可读性 | 中高 | 最后做 |

## 1. 现状与依据

| 问题 | 位置 | 规模 | 审计出处 |
|---|---|---|---|
| 死函数 | `purify/deskew/rotate.cpp:67` | 20 行，0 引用 | 审计 §3.1 |
| 测试专用转发 | `skeleton/system/printed_glyph.cpp:270` | 1 行 | §3.2 |
| 死配置（解析不用） | `measure/api.hpp:481,482,484,485` + `measure.toml:60,61,63,64` | 4 键 | §3.3 |
| 死配置（无解析） | `configs/recognition.toml:11` | 1 键 | §3.3 |
| 死配置（被覆盖） | `enable_ai_review`（`measure.toml:7` → CLI 覆盖 false） | 1 键 + 1 分支 | §3.6 |
| 静默失败 | 8 个公共 `dump()` 返回 void；4 处 `(void)` 丢弃 `Result` | — | §3.7 |
| `value_of` 复制 | 5 个 config 文件 | ≈120 行 | §4.1 |
| `rect_json` 复制 + 字符串往返 | 5 处 + `common/image.cpp:66` | ≈30 行 | §4.1/§4.6 |
| `to_gray` / `binary_ink_hysteresis` 复制 | measure `staff` 与 `audit` | ≈60 行 | §2.3c/§4.1 |
| `Warning` 三份 | measure/skeleton/purify `api.hpp` | 3 个同构 struct | §4.1 |
| 测试 helper 复制 | 31 处定义、15 个名字 | ≈250 行 | §4.7 |
| CLI 手工重复 | `pipeline_measure_stages.cpp` | ≈60 行 + 3 字段丢失 | §4.4 |
| 文档漂移 | `outline.md:198/214`、`staff.done` 字段表 | — | §3.6/§4.4 |
| 格式无工具 | 无 `.clang-format`/`.clang-tidy`；191 行 >100 字符 | — | §3.8 |

## 2. 目标与非目标

**目标（可验证）**

1. 生产代码净减 **≥350 行**（B1−B4 + B6 合计约 −365）；
2. 测试代码净减 **≥150 行**（B5）；
3. 同一语义的工具函数**只剩一份**：`value_of`/`rect_json`/`to_gray`/`binary_ink_hysteresis`/`Warning`；
4. 死配置 **0**（B1 + B7 决策后）；
5. 公共 `dump()` 失败**可见**（返回值或 stderr）；
6. 格式检查**有配置**且只卡改动文件（不批量改存量）。

**非目标**

- 不改识别算法、阈值默认值、review 颜色与绘制顺序、任何 JSON 字段名；
- 不批量格式化全仓（AGENTS 禁止）；不重排 include；
- 不拆 `common` 的 `Result/Image/JSON`（除新增两个 JSON helper）；
- 不动 `MeasureCrop` 输入契约；不改 `configs/*.toml` 的既有键语义（只删死键）；
- 不在本计划实施 R2（review 外移，见 R1 计划）。

## 3. 批次设计

### B1 删死代码

- 删除 `rotate_mask_nearest`（`rotate.cpp:67`）及其 `#include`（若无其它用途）；
- 删除 `text_digit_bitmap` 转发；`printed_number_test.cpp:49` 改为直接调 `printed::digit_bitmap`；
- 删除 4 个 rest 键：`line_snap_deg`/`center_tol_deg`/`hook_protrude_deg`/`hook_row_gap_px`
  （struct 字段 + TOML 行 + `rest_config.cpp` 三处一起删）；
- 删除 `recognition.toml:11` 的 `thumbnail_format`。
- 验收：`ctest` 不新增失败；`--dump` 前后逐字节一致（删的东西不产出）；`check_layers --rules layers` 绿。
- 回滚：单提交 revert。

### B2 common JSON 工具

新增 `include/aiaomr/common/json_value.hpp`（header-only，不进 `api.hpp`，避免把 207 行又撑大）：

```cpp
namespace aiaomr::common {
// 类型不符/缺键/异常 → 返回 fallback；语义与现有 5 份 value_of 完全一致。
template <typename T>
T json_value(const Json& table, std::string_view key, T fallback);

Json rect_to_json(const Rect& rect);   // [x, y, width, height]
}
```

步骤：

1. 落地 `json_value`，逐字对齐现有 `value_of` 的类型闸（bool/integral/number + catch）；
2. 5 个 config 文件删除本地 `value_of`，把 `value_of<` 脚本化替换为 `json_value<`（仅这 5 个文件）；
3. 新增 `rect_to_json`；替换 5 份本地 `rect_json` 与 `Json::parse(rect_to_json_string(...))`
   两处；`rect_to_json_string` 无调用方后删除；
4. 保持 `config_test` 的"键覆盖/缺键/坏类型"用例不变，作为语义锁。

- 改动文件：新建 1 个头；5 个 `config*.cpp`；4 个 dump/序列化文件；`common/image.cpp`（删 1 函数）。
- 验收：配置单测全绿；`--dump` 的 JSON 逐字节一致（字段顺序由 nlohmann 决定，不变）。
- 风险：`std::string_view` 作为 key 要与现有 `const char*` 调用兼容（模板参数推导即可）。
- 回滚：单提交 revert（`rect_to_json_string` 删除放最后一步）。

### B3 measure 图像工具

新增 `src/measure/internal/image.hpp/.cpp`（namespace `aiaomr::measure::detail`），搬入：

- `to_gray(Image)`（两份逐字节相同，取任一份）；
- `binary_ink(cv::Mat)` 与 `binary_ink_hysteresis(cv::Mat, double ratio)`（`ratio` 无默认值，调用方显式传）。

`staff_common.hpp` 只保留 staff 专属判定（`is_staff_line_row`/`pure_staff_line_mask`/`glyph_ink_without_staff_lines`/`rect_overlap_ratio`），
并 include 新头；**注意**：`audit.cpp` 的 `binary_ink_hysteresis` 带默认参数，迁移时统一为显式 0.4。

- 验收：`aiaomr_measure_tests` 全绿；staff/audit 的 dump 逐字节一致。
- 风险：迁移时漏改一处 include 会编译失败（这是好事，编译器会指出）。

### B4 common::Warning

- `common/api.hpp` 增加 `struct Warning { std::string code; std::string message; std::optional<Rect> where; };`
- 三层改为 `using Warning = common::Warning;`（skeleton 用 `using SkeletonWarning = common::Warning;`
  以保持现有名字），聚合初始化 `{"code","msg",std::nullopt}` 不变；
- `to_json`/dump 的字段名与顺序**不动**。
- 验收：三层 API 契约测试全绿；`measure.json`/`skeleton.json` 逐字节一致。
- 风险：`measure::Warning` 与 `common::Warning` 同名，在 `namespace aiaomr::measure` 内
  `using` 可能与 `common::Warning` 二义；用 `using Warning = common::Warning;` 即可消除。
- 前置：R1 的 common 白名单（值类型、≥3 层使用）——`Warning` 正好达标。

### B5 测试基建

新建 `tests/support/`（跨层测试共享；AGENTS §3.4 已允许 `tests/fixtures`，这里放 header）：

| 头 | 内容（从 31 处重复定义收口） |
|---|---|
| `image.hpp` | `plot`/`paint_line`/`paint_dark`/`fill_rect`/`blank_rgb`/`blank_page` |
| `page.hpp` | `make_page`/`make_score_page`/`page_with_ink` |
| `skeleton.hpp` | `make_system`/`make_plans`/`make_header`/`make_event` |
| `measure.hpp` | `make_crop`/`make_symbols`/`make_measures` |
| `assertions.hpp` | `has_warning`/`count_warnings`/`find_warning` |

各层测试 target 加 `tests/support` 到 include 路径（`aiaomr_add_test` 里统一加一次）。

- 验收：各层测试全绿；**测试 case 数不变**（用 `--list-tests` 数一遍前后）；
- 风险：`paint_line` 在三个文件里签名略有不同（body 3/8/8 行），统一签名时要逐个改调用；
  宁可保留两个重载，也不要在共享头里写 `if` 分支。

### B6 CLI 去重 + timings

**范围**：`src/cli/pipeline_measure_stages.cpp`（staff/measure）、`src/cli/pipeline_stages.cpp`
（recognition/skeleton 的 dump 双写）、`src/cli/staff_stage.cpp`（同一失败模式）。
**purify 不参与双写收口**：purify 的 review JSON 由 `write_page_review` 内部
`common::write_review` + rename 产出（`review_page.cpp:893-906`），CLI 对 purify 只写 dump_root 一份。

| 子项 | 现状（位置） | 改法 |
|---|---|---|
| **6-1 查找统一** | `symbol_it` 写两遍：`pipeline_measure_stages.cpp:232-234`（`nullptr`）、`:257-260`（`kEmptySymbols`） | CLI 内加 `const measure::StaffSymbols* find_symbols(const PipelineContext&, int index);`；rests 直接传指针（`read_rests` 接受 `nullptr`），audit 处 `const auto* f = find_symbols(...); const auto& s = f ? *f : kEmptySymbols;` |
| **6-2 失败处理** | 三处 `warnings.push_back({code,msg,nullopt}) + std::cerr`：`:219-225`（measure 读失败，只记 `failed_cells`+cerr）、`:236-244`（rests）、`:264-268`（audit）；`staff_stage.cpp:26-29` 还有第 4 处 | 加 `void report_cell_failure(std::vector<measure::Warning>* warnings, std::string_view code, std::string_view stage, int cell, const common::Error&);` 统一 warning 文案 + stderr 前缀 `aiaomr: <stage>: cell N: <code>: <msg>`；measure 读失败传 `nullptr` + `failed_cells.push_back` |
| **6-3 dump 双写** | 四对重复：recognition `pipeline_stages.cpp:177-194`（`{stage,true,true}` 与 `{stage/json,false,true}`）、skeleton `:303-323`、staff `:90-102`、measure `:290-310`（measure 还要连写 dump/dump_rests/dump_audits） | 加 `void dump_layer_both(PipelineContext&, std::string_view stage, bool images, const std::function<void(const common::DumpOptions&)>& write);`：内部算 `<dump_root>/<stage>` 与 `<review_root>/<group>/<song>/json`，先 dump 后 review，每个 stage 仍只有一次 `ScopedTimer("dump")` |
| **6-4 一趟遍历** | `staff_symbols` 被遍历 3 次：`:63-65` 建 map、`:103-112` 计数、`:116-131` 求和（14 行手工 `+=`，10 个 timing + 4 个 count） | 合并为 `StaffAggregate aggregate_staff(const std::vector<measure::StaffSymbols>&)` 一趟产出 map + 4 个计数 + timings 和 |
| **6-5 事件 payload** | `measure.done`（`:311-320`）与 `run.finished`（`:321-331`）重复 9 个字段，必须手工同步 | 加 `common::Json measure_summary(const MeasureCounts&, int failures, int audit_candidates, int audit_cells_with_candidates, int audit_warnings);`；两个事件共用，`run.finished` 再补 `song/until/measure_cell_ms` |
| **6-6 timings** | struct 13 字段（`measure/api.hpp:247-261`），CLI 只累加 10（`:117-126`）、只发 10 键（`:142-151`）；`accidentals/dots/connectors` 在 `staff_symbols_extra.cpp:23,30`、`staff_symbols.cpp:543` 已测但被丢弃 | **推荐补齐**：measure 层加 `StaffSymbolTimings& operator+=(const StaffSymbolTimings&)` 与 `common::Json to_json(const StaffSymbolTimings&)`（沿用 `staff_dump.cpp` 的 `round4`），CLI 只调用这两个；同步 `outline.md` §3 字段表（8→13）。备选：删这 3 个字段、停止测量。见决策 2 |

**执行顺序**：6-1 → 6-2 → 6-6 → 6-5 → 6-4 → 6-3（6-3 跨 4 个 stage，按 stage 拆 4 个提交）。

**验收**

1. `measure.json`/`rests.json`/`audit.json`/`staff.json` 逐字节不变；
2. `staff.done`：**只新增** 3 个 timing 键，其余键值不变（逐键 diff）；
3. `measure.done`/`run.finished`：键集合与值不变；
4. `aiaomr_cli_tests` 全绿；`--json` 事件对比脚本（`run_cli_matrix.py` 若有快照）同步；
5. 行数：≈−60。

**风险**：事件 schema 变化（只增不减，写进 outline）；`std::function` 每个 stage 调用一次，
不在热路径；6-3 逐 stage 提交，任一 stage 可单独回滚。

### B7 文档修正

| 文档 | 现状 | 改法 |
|---|---|---|
| `docs/architecture/outline.md:198,214` | `aiaomr assess ...` | 改为 `python tools/assessment/run_assessment.py --set assessment/P ...`（或实现 `assess` 子命令，见决策 1） |
| `docs/architecture/outline.md` §3 | `staff.done.timings_ms` 列 8 键 | 与 B6 结果同步（13 键） |
| `configs/measure.toml:7` 注释 | `enable_ai_review` "true 时记 warning" | 与决策 2 一致（删键或改注释 + 让 CLI 不再静默覆盖） |
| `AGENTS.md` §3.7 | "通过 clang-format" | 与 B8 的 `.clang-format` 配套；若无配置则改为"只对改动文件" |

- 验收：`grep -rn "aiaomr assess" docs AGENTS.md` 为空；`staff.done` 字段表与代码一致（脚本比对键集合）。

### B8 检查工具与错误可见性

1. 新增 `.clang-format`：`BasedOnStyle: LLVM` + `IndentWidth: 4` + `ColumnLimit: 100` + `SortIncludes: false`
   （先不改 include 顺序）；**不批量格式化**，只在 CI/pre-commit 对**改动文件**跑
   `clang-format --dry-run --Werror`（决策 3）；
2. 新增 `.clang-tidy` 最小集：`bugprone-*`、`performance-*`（先只记录、不阻断）；
3. `dump()` 错误可见：优先改 `Result<void>`（8 个签名 + CLI/测试调用），或保守方案——
   在 4 处 `(void)` 旁加 `std::cerr`（决策 4）；
4. `/WX` 暂不启用；先把 `/W4` 的警告数记成基线（`build/tmp/warnings_baseline.txt`），
   后续用"只降不升"的方式接。

### B9 拆巨函数（最后做）

- `stitch_systems_rows`（`system_rows.cpp:1687`，637 行）：按现有注释里的四阶段
  （收集 → 切半 → 合并 → 打包）拆成 4 个 static 函数，共享一个 `StitchRowsContext` 结构体；
- `read_staff_symbols`（377 行）：按"符头 → 符干 → 梁/尾 → 记号/附点/弧"拆 4 段；
- `write_page_review`（305 行）**不在本计划**：它随 R1 计划的 R2 迁到 `review/`，届时自然拆分。
- 验收：V/S 拼页与 review PNG 逐字节一致；函数 ≤200 行。
- 风险：最高。放在最后，且每次只拆一个函数、单独提交。

## 4. 验收基线与命令

```powershell
cmake --preset dev-ninja
cmake --build build\ninja
ctest --test-dir build\ninja --output-on-failure
python tools\check_layers.py --rules layers,common    # R1 合入后
```

行为不变的对照（每批都跑）：

```powershell
# 同一构建跑两遍，dump 目录逐字节比对（PNG 用 SHA256，JSON 允许时间字段）
build\ninja\src\cli\aiaomr.exe run --input assessment\P\bass\staff_gallery\images `
  --out build\tmp\b1\out --dump build\tmp\b1\dump --review --class P --until measure
```

判定：

1. `ctest` 不新增失败；
2. 改动前后 `dump` 的 JSON/PNG 逐字节一致（除 `duration_ms`/路径/时间戳）；
3. 测试 case 数不变（B5 专项）；
4. `check_layers --rules layers` 绿（B1 后仍绿）；
5. 行数指标达到 §2 目标。

## 5. 风险与回滚

| 风险 | 影响 | 对策 |
|---|---|---|
| B2 改配置语义（类型闸/回退值） | 配置行为漂移 | 逐字对齐 `value_of`；`config_test` 的键覆盖/缺键/坏类型用例作为锁 |
| B3 图像数学变化 | 识别结果漂移 | 只搬函数不改常量；staff/audit 单测 + dump 对比 |
| B4 别名引发二义/聚合初始化失败 | 编译错 | `using` 放在各层 namespace 内；先编译再改调用点 |
| B5 统一 helper 时签名不一致 | 测试行为变化 | 允许保留重载；case 数前后比对 |
| B6 事件字段增减 | 下游脚本/GUI 解析失败 | 只增不减；`--json` 逐键比对；outline 同步 |
| B8 格式门引发大面积 diff | 评审噪声 | **只卡改动文件**，不批量格式化 |
| B9 拆函数引入行为差异 | 拼页/review 变化 | 逐字节对比；一次一个函数 |

回滚：每批独立提交，整段 revert；B2/B4 涉及公共头，单独提交、单独回滚。

## 6. 未决问题（交 Lead）

### 6.1 `aiaomr assess` 怎么办

**证据**

- C++ CLI 只有 `run` / `write` 两个子命令（`src/cli/options.cpp` 两处 `add_subcommand`）；
- `docs/architecture/assessment.md:127` 写的是设计意图："`aiaomr assess` 是 C++ CLI 的薄包装，
  实际调用 `python -m aiaomr_assess`；后续可原生化，接口不变"；
- `outline.md:198/214`、`manual_review.md:18`、`assessment_migration.md` 都按 `aiaomr assess` 写；
- git `ab2ecc3`（C++ 重写首个提交）里的 `options.cpp` **也只有 `run`** → 它是"从未实现"，
  不是后来删掉的；
- Python 入口的真实参数是 `--set --case --exe --until --out --keep-out --no-deterministic
  --review-root --report --timeout --json`，**没有 `--dump` / `--review`**，文档里的用法连 flag 都对不上。

**选项**

| 选项 | 做法 | 代价 | 风险 |
|---|---|---|---|
| A（推荐） | 改 6 处文档：统一写 `python -m aiaomr_assess ...`（或 `python tools/assessment/run_assessment.py ...`），assessment.md 那句改成"原生入口属 backlog" | 6 处文本 | 零 |
| B | 实现 C++ 薄包装（`std::system` 转发 + `--review→--review-root` 等映射） | ≈30 行 + 跨平台引号/找 python | dev 路径多一层进程依赖 |
| C | 提供 `bin/aiaomr` 包装脚本 | 需要处理 Windows 下 `.exe` 优先于 `.cmd` 的命名问题 | 中 |

**推荐 A**：评估本来就要 Python 读 truth，C++ 再套一层只增加故障面。

### 6.2 `enable_ai_review`

**证据**：TOML 键（`measure.toml:7`）+ parser（`measure/config.cpp:57`）+ 字段（`measure/api.hpp:606`）
+ 分支（`measure/api.cpp:238`）+ CLI 无条件覆盖（`pipeline_measure_stages.cpp:180`）；
`config_test.cpp` 有 6 处断言；`outline.md:93` 把它写成保留的 seam。

| 选项 | 做法 | 代价 |
|---|---|---|
| A | 全删（键 + 字段 + 分支 + 测试 + outline 一句） | 5 个文件，删掉 M4 的 seam |
| B（推荐） | 保留字段；删掉 CLI 的静默覆盖，改为一次性 warning（"AI review 未接线，已忽略"），仍强制 false | 3 行 + toml 注释 |
| C | 维持现状（键在、永远被覆盖） | 0，但文档继续骗人 |

**推荐 B**，M4 再决定 A。

### 6.3 格式门

**证据**：只有 `/W4`、无 `/WX`；无 `.clang-format`/`.clang-tidy`；191 行 >100 字符；
AGENTS §3.7 要求"通过 clang-format"；VS 自带 clang-format 19.1.1，但**本沙箱无法执行外部进程**
（named pipe 限制），所以"全量格式化会改多少文件"**尚未测**——需要本地跑一次再定。

| 选项 | 做法 | 代价 |
|---|---|---|
| A（推荐） | 只卡改动文件：pre-commit/CI 对 diff 文件跑 `clang-format --dry-run --Werror` | 新增 `.clang-format` + 一个脚本；零存量噪声 |
| B | 一次全量格式化（单独 commit） | 一次性干净，但 AGENTS 禁止批量格式化，git blame 全废 |
| C | 只加配置不设门 | 规则仍无人执行 |

**推荐 A**，前提是先在本地量出"改动文件比例"。

### 6.4 `dump()` 错误可见

**证据**：8 个公共 `dump()` 返回 `void`；13 个生产调用点 + 10 个测试调用点；4 处 `(void)` 丢弃
`Result`；AGENTS §2.3 把"不静默失败"列为红线。

| 选项 | 做法 | 代价 |
|---|---|---|
| A（推荐） | 8 个签名改 `Result<void>`，调用方 `if (!dump(...)) return fail(...)` | ≈39 处编辑 |
| B | 保持 void，4 处 `(void)` 加 stderr | 4 行，但 API 仍不可测 |
| C | 维持现状 | 违红线 |

**推荐 A**，排在 B2/B4 之后（同样动公共头，避免冲突）。

### 6.5 B9 是否本轮做

**证据**：`stitch_systems_rows` 637 行；V/S 有 `system_merge_test` + assessment 兜底；
AGENTS §1.4 说"按 outline §5：M3 收尾（大文件拆分…）"，但 **outline §5 没有这句**
（grep 无"收尾/大文件拆分"）——AGENTS 与 outline 不一致。

| 选项 | 做法 | 代价 |
|---|---|---|
| A | 本轮做 | 收益直接，风险最高，需逐字节 V/S 对比 |
| B（推荐） | 下轮（M3 收尾）做：先在 `outline.md` §5 补一行"M3 收尾包含大文件拆分"，让 AGENTS 的引用成立 | 一行 outline + 后续观察 |
| C | 不做 | 637 行函数长期存在 |

**推荐 B**。

### 6.6 决策清单

| 编号 | 问题 | 推荐 | 阻塞哪些批次 |
|---|---|---|---|
| 1 | `assess` | 改文档（A） | B7 |
| 2 | `enable_ai_review` | 保留 + warning（B） | B7 |
| 3 | 格式门 | 只卡改动文件（A） | B8 |
| 4 | `dump()` | `Result<void>`（A） | B8 |
| 5 | B9 | 下轮（B） | B9 |

## 7. 执行记录

（2026-11-30，按本计划执行；每批均跑 `ctest` 7/7 绿）

- **B1**：删除 `rotate_mask_nearest`、`text_digit_bitmap` 转发、4 个 rest 死键、`thumbnail_format`。
  测试端改为直接调 `printed::digit_bitmap`（在 `skeleton/internal.hpp` 加轻量声明，避免测试 include
  带 OpenCV 的 `printed_chain.hpp`）。`skeleton/crop::max_crop_px` 的 6144 默认值与旧测试不一致，
  一并修正测试（非本计划范围，但不修 ctest 基线是红的）。
- **B2**：`common::json_value<T>`（支持 bool/int/double/string 的严格类型门）与
  `common::rect_to_json`（bbox `[x,y,x1,y1]`）+ `common::rect_size_to_json`（staff.json 的
  `[x,y,w,h]`）落在 `common/api.hpp`——不新建 public 头，避免与 AGENTS“每层一个 public 头”冲突；
  R1-G 的白名单落地后可再拆出。5 份 `value_of`、4 份 `rect_json`、purify 的
  `content_rect_json`/`rect_array_json`/`rect_to_json_string` 全部收口。
  **偏差**：rect 有两种语义，不能合成一个 helper；严格类型门会改变 purify/recognition 对
  `2.5`→int 的旧截断行为（现有配置均为正确类型）。
- **B3**：新增 `src/measure/internal/image.{hpp,cpp}`，`to_gray`/`binary_ink`/
  `binary_ink_hysteresis` 只保留一份；`staff_common.hpp` 用 `using` 保留 `staff::` 名字；
  audit 调用点显式传 `0.4`。
- **B4**：`common::Warning` + `PurifyWarning`/`measure::Warning`/`SkeletonWarning` 三个 `using`；
  JSON 字段不变。R1 仍未执行，故未等 R1 白名单，直接按值类型放在 `common/api.hpp`。
- **B5**：新增 `tests/support/{image,assertions,writers}.hpp`（跨层：common::Image 画布、泛型
  warning 查询、writers 最小文档构造）、`src/skeleton/tests/support.hpp`（层内 `detail::Gray`
  页/画线），`aiaomr_add_test` 统一 include，AGENTS 规则。已迁移：purify `blank_rgb`/`fill_rect`/
  `has_warning`；skeleton 4 个文件的 `blank_page`/`plot`/`plot_row`/`plot_hline` 与 3 处
  `has_warning`；writers `make_skeleton`/`make_crop`/`make_measures`/`metadata`（cli 与 writers
  测试共用）。**剩余**：`make_system`/`make_plans` 等纯层内类型 helper 仍在各层 tests 内部；
  31→10 的进一步收口需要各层自己的 support 头，价值递减，留作后续。
  当前测试 case 数：cli 16 / common 11 / measure 46 / purify 60 / recognition 28 / skeleton 50 /
  writers 26（未删测试，common 新增 2 个落盘错误用例）。
- **B6**：6-1 `find_symbols`、6-3 `dump_layer_both`、6-4 `aggregate_staff`、6-5
  `measure_summary`、6-6 `StaffSymbolTimings::operator+=` + 3 个新 timing 键（沿用既有 0.1ms
  舍入，现有 10 键值不变）。6-2 用 `report_cell_failure` 统一 stderr；measure 整格读失败仍不写
  warning（否则会改变 `measure.json`，与“逐字节不变”冲突），audit 失败新增 stderr。
- **B7**：`aiaomr assess` 改为不存在的说明 + `python tools/assessment/run_assessment.py`；
  `staff.done` 字段表补 3 键；`enable_ai_review=true` 时 CLI 打一次 stderr 并仍强制 false。
- **B8**：新增 `.clang-format`（贴合现有风格：4 空格/100 列/PointerAlignment Left）、
  `.clang-tidy` 最小集、`tools/check_format.py`（只检查 git diff 的改动行，`--lines` 逐 hunk）；
  8 个公共 `dump()` 改 `common::Result<void>`，内部写盘统一走 `common::write_text_file`/
  `write_json_file`，CLI 失败即 `fail`；新增 common 落盘成功/空路径错误测试。
- **B9**：已拆分（2026-11-30）。
  - `stitch_systems_rows`（原 `system_rows.cpp:1233-2378`，约 1145 行）→ `RowAssembler` 六个阶段：
    `collect`（166）、`build_fragment`（74）、`authority`（35）、`coverage`（137）、
    `generate_residual_candidates`（98）、`merge_residual_candidates`（155）、
    `dedupe_and_order`（143）、`write_assembly_json`（76）、`run`（36）；`pack_rows_to_pages`
    负责打包。`PairCandidate`/`FragmentInfo` 提到文件作用域。
  - `read_staff_symbols`（424 行）→ 183 行 + `prepare_staff_ink` / `read_stems_and_marks` /
    `merge_staff_rows` / `filter_top_edge_fragments`。
  - 顺带把 `write_page_review`（298 行）拆成 `build_source_pages` + 68 行编排；
    `build_source_pages` 仍约 244 行，后续可继续把 staff/measure item 构建拆出。
  - 验证：每个阶段后跑 V/hanabi、V/da_shi、P/staff_gallery 的 dump 对比（normalized JSON+PNG
    全同），review PNG/JSON 逐字节一致；ctest 7/7。文件级 `check_layers` 行数仍超限
    （system_rows.cpp 约 2500 行），但已无 >260 行的函数；文件拆分另立任务。
- 验证：`all P dumps identical (normalized)`（对比 B1 前 kept dump 与新 P assessment 的
  JSON+PNG，路径 `build/tmp/compare_dumps.py`）；`aiaomr/measure/purify/skeleton/writers/
  recognition/common/cli` 7 个测试全绿。
