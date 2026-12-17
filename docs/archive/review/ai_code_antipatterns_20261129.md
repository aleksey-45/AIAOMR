# AI 编程常见错误：业界证据与本仓对照（2026-11-29）

> 检索日期 2026-11-29。只引用公开来源；"本仓命中"的判定基于
> `docs/archive/review/module_deadcode_audit_20261129.md` 的静态审计与本次人工复核。
> 目的不是给代码贴"AI 写的"标签，而是借业界总结的失败模式做一次对照检查。

## 0. 一句话结论

业界最一致的观察是：**AI 代码的失败通常不是"写不出来"，而是"看起来对、其实没接上"**。
Stack Overflow 2024 调查里 66% 的开发者把 "AI solutions that are almost right, but not quite"
列为最大痛点；GitClear 统计 211M 行改动后发现"复制粘贴"占比从 2020 年的 8.3% 升到 2024 年的 12.3%。
本仓命中的也正是这一类：**死配置、文档漂移、字段漏接、复制工具**——而不是编译错误、空测试或幻觉 API。

## 1. 业界证据（带数字）

| 来源 | 关键数字 / 结论 |
|---|---|
| [Stack Overflow 2024 调查](https://stackoverflow.blog/2024/09/23/where-developers-feel-ai-coding-tools-are-working-and-where-they-re-missing-the-mark) | 76% 的开发者在使用或计划使用 AI 工具；**66%** 的最大痛点是"almost right, but not quite"；**42%** 信任输出准确性、**31%** 不信任 |
| [GitClear 2025（211M 行）](https://www.gitclear.com/ai_assistant_code_quality_2025_research)（[ACM 报道](https://m.acmwebvm01.acm.org/careers/279478-study-suggests-ai-puts-downward-pressure-on-code-quality/fulltext)） | "copy/pasted" 代码占比 **8.3% → 12.3%**（2020→2024），"moved" 代码降到 10% 以下 |
| [Veracode 2025 GenAI 安全报告](https://www.veracode.com/press-release/ai-generated-code-poses-major-security-risks-in-nearly-half-of-all-development-tasks-veracode-research-reveals/) | 80 个任务 × 100+ 模型，**45%** 的样本在 OWASP Top 10 范围内失败；Java 失败率 >70% |
| [vibe-coding-anti-patterns 清单](https://github.com/0xelitesystem/vibe-coding-anti-patterns) | 归纳 14 类：幻觉 API、编造 CLI flag、测试测不到东西、似是而非的逻辑、依赖蔓延、全塞一个文件、版本知识过期、吞异常、自信的错误假设、重构越界、假日志、能编译不能跑、**看着对的配置**、过早抽象 |

## 2. 14 个模式 × 本仓命中

| # | 模式 | 本仓 | 证据 |
|---|---|---|---|
| 1 | 幻觉 API（不存在的函数/参数） | **未命中** | 全量编译通过；公共 API 声明与定义一一对应 |
| 2 | 编造 CLI flag | **命中（文档侧）** | `outline.md:198/214` 与 `assessment.md:127` 把 `aiaomr assess` 描述成"C++ 薄包装"，但 CLI 只有 `run`/`write`；git `ab2ecc3` 显示**从未实现**，实际入口是 `python -m aiaomr_assess`，且文档里的 `--dump`/`--review` 也不在 Python 参数表里 |
| 3 | 测试测不到东西 | **未命中** | 47 个测试文件，0 个无断言 TEST_CASE，0 处 `CHECK(true)` |
| 4 | 似是而非的逻辑 | **未审计** | 需要语义/真值断言，静态审计做不到；本仓有 assessment 硬门兜底 |
| 5 | 依赖蔓延 | **未命中** | 依赖与 `outline.md` §4 一致（OpenCV/nlohmann/toml++/CLI11/Catch2/curl） |
| 6 | 全塞一个文件 | **命中** | 637 行函数、9 个 >300 行函数、`skeleton/api.cpp` 1275 行、`stitch/system_rows.cpp` 1558 行 |
| 7 | 版本知识过期 | 未命中 | C++20、CMake ≥3.25、依赖版本集中在 `cmake/Dependencies.cmake` |
| 8 | 吞异常 | **轻微/有意** | 配置解析 `catch (Json::exception)` 回退默认值（文档化的容错）；无 `catch (...)` |
| 9 | 自信的错误假设 | **命中（弱）** | 注释称 `prepare_purify_options` "纯编排"，实际写死 P/V 图像策略（`pipeline_stages.cpp:49-79`） |
| 10 | 重构越界 | 未审计 | git 提交基本一次一件事；未做逐提交 diff 审计 |
| 11 | 假日志 | **未命中** | 日志少而结构化，走 stderr；无"每个函数一行日志"式污染 |
| 12 | 能编译不能跑 | 未命中 | assessment 7 单元通过（仓库记录） |
| 13 | **看着对的配置**（plausible config） | **命中** | 4 个 rest 键 + `thumbnail_format` + `enable_ai_review`：都能配、都解析、都不生效 |
| 14 | 过早抽象 | **轻微** | `kEmptySymbols` 空对象哨兵；`Abstain{reason}` 单字段包 `optional` |

## 3. 本仓的三个典型样本

### 3.1 "看着对的配置"（模式 13，最严重）

```text
configs/measure.toml:60,61,63,64   4 个 rest 键
include/aiaomr/measure/api.hpp:481,482,484,485   对应字段
src/measure/staff/rest_config.cpp:85,86,88,90    解析进 struct
（之后全仓 0 次读取）                              → 改了不生效

configs/recognition.toml:11        thumbnail_format = "jpeg"
（全仓 0 次引用，连解析都没有）
```

外加 `enable_ai_review`：TOML 有键 → `measure/config.cpp:57` 解析 → CLI
`pipeline_measure_stages.cpp:180` 无条件覆盖为 false → `measure/api.cpp:238` 的分支不可达。
**配置文档在骗用户**，这是 AI 代码最典型的"almost right"。

### 3.2 复制粘贴（GitClear 模式）

- `value_of` 5 份（每份 24 行，JSON 容错规则完全一样）；
- `rect_json` 5 份（而 `common` 里那个返回**字符串**的版本，两个调用方又 `Json::parse` 回来）；
- `to_gray` 4 份（measure 内两份逐字节相同）、`binary_ink_hysteresis` 2 份；
- `Warning` 结构体 3 份；
- **测试 helper 15 组同名、31 处定义、合计 ≈250 行**（`has_warning`×6、`blank_page`×5…），
  收口到共享头后约 −200 行。

### 3.3 接口与文档漂移（模式 2 + 9）

| 文档说法 | 实际 |
|---|---|
| `aiaomr assess --set assessment/P`（outline §3） | 二进制没有 `assess` 子命令 |
| `staff.done.timings_ms` 列 8 个键（outline §3） | CLI 发 10 个键，`StaffSymbolTimings` 有 13 个字段（`accidentals/dots/connectors` 测了但没发） |
| `enable_ai_review` "true 时记 warning"（measure.toml 注释） | CLI 永远覆盖为 false |

## 4. 本仓做得好的（说明不是"AI 代码一定差"）

- **0 个空测试**、**0 处 `CHECK(true)`**：测试至少都在断言；
- **层契约有机器检查**（`tools/check_layers.py`），层间 0 违规；
- **无裸 `new/delete`、无 `printf`、无 `using namespace`、无 TODO/FIXME**；
- **错误用 `Result<T>`、弃权用 `Abstain`**，没有用空值混淆；
- **依赖没有蔓延**，和 outline 的技术栈表一致。

这些恰好是"流程上有检查"的地方——反过来说，**没有被机器检查的部分（配置接线、文档、测试基建）
就是错误堆积的地方**，和业界结论一致。

## 5. 给 AI 协作者的 8 条可执行禁令（建议写进 AGENTS §3）

1. **加配置键必须同时给出"读它的代码行"**，否则不许进 `configs/*.toml`（反例：4 个 rest 键）。
2. **新 helper 先全仓搜同名**（`value_of`/`rect_json` 的教训）；同名工具只允许一份。
3. **改 struct 字段必须 grep 所有手工聚合点**（timings 的教训：struct 13、CLI 10、文档 8）。
4. **文档里的命令必须实跑一次**再提交（`aiaomr assess` 的教训）。
5. **测试辅助只允许在 `tests/support/` 定义一次**（当前 31 处重复）。
6. **单函数 >200 行必须拆或说明理由**（当前 9 个 >300 行）。
7. **只被测试用的生产转发函数要删**（`text_digit_bitmap` 的教训）。
8. **提交前跑 `check_layers.py` + 两跑逐字节**；配置/文档改动也要跑。

## 6. 参考链接

- Stack Overflow 官方博客（2024 调查）：<https://stackoverflow.blog/2024/09/23/where-developers-feel-ai-coding-tools-are-working-and-where-they-re-missing-the-mark>
- TechRepublic（信任度报道）：<https://www.techrepublic.com/article/news-developer-trust-in-ai-declines/>
- GitClear 2025 研究：<https://www.gitclear.com/ai_assistant_code_quality_2025_research>
- ACM 对 GitClear 的报道：<https://m.acmwebvm01.acm.org/careers/279478-study-suggests-ai-puts-downward-pressure-on-code-quality/fulltext>
- Veracode 2025 新闻稿：<https://www.veracode.com/press-release/ai-generated-code-poses-major-security-risks-in-nearly-half-of-all-development-tasks-veracode-research-reveals/>
- vibe-coding-anti-patterns：<https://github.com/0xelitesystem/vibe-coding-anti-patterns>
- 本仓审计：`docs/archive/review/module_deadcode_audit_20261129.md`
