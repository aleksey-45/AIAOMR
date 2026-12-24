# CLI 事件与退出码规范（event schema spec）

> 状态：v1（A10，2026-12-15）。适用于 `aiaomr run --json` 与 `aiaomr write --json`。
> 本文是 `--json` 事件信封、事件名、字段集合、lossy / review_errors 口径与退出码的**唯一规范来源**；
> [README](../../README.md)、[outline §3](../architecture/outline.md)、[manual_review_spec](manual_review_spec.md) §0.3、
> [recognition_spec](recognition_spec.md) §8 只保留摘要或链接，冲突时以本文与实现为准（由契约测试守护）。
> 实现：`src/cli/core/events.{hpp,cpp}`、`src/cli/core/options.cpp`、`src/cli/pipeline/*`。
> 事实基准：2026-12-15 用当前构建对 P/kletka 跑 `--until recognition|purify|skeleton|staff|measure|write`、
> `--review`、`--no-review --dump`、参数/输入失败与 `aiaomr write` 的实际 stdout 事件流核对。
> 2026-12-24：写出产物改为 Guitar Pro 7/8 `.gp`（`run --until write` / `aiaomr write --out`）；
> `--musicxml` 同次另写 `<out>/<song>.musicxml`，不新增事件字段（见 §3 `write.done` 后注）。

## 1. 信封与输出约定

- `--json` 时 stdout **一行一个 JSON 对象**（UTF-8，无缩进；键序由 nlohmann::json 字典序决定，读取方不得依赖键序）。
  stderr 仍是人类可读日志/warning/lossy；非 `--json` 模式 stdout 只有人类摘要，**不输出任何事件**。
- 信封固定三键：`event`（string）、`schema_version`（int，当前 `1`）、`data`（object）：

```json
{"data": {"song": "kletka", "until": "write"}, "event": "run.finished", "schema_version": 1}
```

| 键 | 类型 | 必有 | 说明 |
|---|---|---|---|
| `event` | string | 是 | 事件名，见 §2/§3 |
| `schema_version` | int | 是 | 事件信封/字段契约版本；当前 `1`，对应 `aiaomr::cli::kEventSchemaVersion`。**含 `run.failed`、`review.*` 在内每个事件都带** |
| `data` | object | 是 | 事件负载，字段见 §3；`data` 本身永不为 null/数组 |

- `schema_version` 与各层 dump JSON 的 `schema_version`（如 `measure.json=2`、`skeleton.json=1`）相互独立：
  事件版本只描述 CLI 信封与事件字段契约，不随层 dump 版本变化。
- A10 之前的事件流没有 `schema_version` 键；读取方必须按 `1` 处理（见 §6.1）。
- 同一输入重复运行，除 §6.3 列出的易变字段外，事件序列与稳定字段值一致。
- 参数/配置/输入校验在 `run.started` 之前失败时只发 `run.failed`（若 `--json` 已知）；
  CLI11 解析失败（缺必填、未知选项、类型转换失败等）与无子命令**不发事件**（见 §5）。

## 2. 事件总表与发射顺序

| 事件 | 何时 | 次数 | 备注 |
|---|---|---|---|
| `run.started` | `run` 子命令通过参数/配置/输入校验后、读图前 | 1 | 校验失败时不发（只有 `run.failed`） |
| `recognition.done` | 每页 recognition 完成 | 每输入页 1 条 | 按输入页序；`--class` 跳过 AI 时也发 |
| `purify.done` | purify 全部页完成 | 1 | `--until recognition` 不发 |
| `skeleton.started` | skeleton 阶段开始 | 1 | 仅 `--until skeleton|staff|measure|write` |
| `skeleton.done` | skeleton 阶段完成 | 1 | 同上 |
| `staff.done` | staff 符号检测完成 | 1 | 仅 `--until staff|measure|write` |
| `measure.started` | measure 阶段开始 | 1 | 仅 `--until measure|write` |
| `measure.done` | measure 汇总完成 | 1 | 仅 `--until measure|write` |
| `write.started` | 开始写 `.gp` | 1 | `run --until write` 与 `write` 子命令各 1 条 |
| `write.done` | `.gp` 写出完成 | 1 | 同上；`write` 子命令成功流到它结束 |
| `review.render` | 显式 `--review` 且实际发生渲染（`total_ms > 0`） | 至多 1 条 | 仅 `--review`；`--no-review --dump` 不发 |
| `review.write_failed` | review 写/复制/index 失败 | 0..N 条 | 不中止主流程；见 §3/§4 |
| `run.finished` | 流水线正常收尾（含 `--until` 早退） | 1 条，最后 | 仅 `run` 子命令；`--review` 有 review 错误时仍发且退出码 2 |
| `run.failed` | 失败退出 | 1 条，最后 | 失败后不再发 `run.finished`；`fail()`/`fail_bad_arguments()` 发出 |

`run` 子命令在各 `--until` 下的成功序列（`[]` 表示 0..N 条可插入，`?` 表示条件出现）：

- `recognition`：`run.started` → `recognition.done`×N → `run.finished`
- `purify`：`run.started` → `recognition.done`×N → `purify.done` → [`review.write_failed`]* → [`review.render`]? → `run.finished`
- `skeleton`：… → `skeleton.started` → `skeleton.done` → [`review.write_failed`]* → [`review.render`]? → `run.finished`
- `staff`：… → `skeleton.done` → `staff.done` → [`review.write_failed`]* → [`review.render`]? → `run.finished`
- `measure`：… → `staff.done` → `measure.started` → `measure.done` → [`review.write_failed`]* → [`review.render`]? → `run.finished`
- `write`：… → `measure.done` → `write.started` → `write.done` → [`review.write_failed`]* → [`review.render`]? → `run.finished`

约定：`run.started` 是 `run` 成功流的首条；`run.finished` 是最后一条；`review.render`（若出现）紧邻
`run.finished` 之前；`review.write_failed` 可在带 review 的任一阶段内出现，且全部在 `run.finished` 之前。
`run.failed` 可出现在任意点（失败的阶段事件之后），且之后不再有其它事件。

`aiaomr write --json`（开发/测试旁路）：成功为 `write.started` → `write.done`；失败时可能先有
`write.started` 再有 `run.failed`，或只有 `run.failed`。**不发 `run.started`/`run.finished`**。

## 3. 事件字段

约定：`必填=是` 表示该事件每次出现都带；`否` 表示仅满足条件时出现（说明列写条件）；`条件` 表示随
`--until`/子命令变化。字段顺序无意义。

### `run.started`

| 字段 | 必填 | 类型 | 说明 |
|---|---|---|---|
| `input` | 是 | string \| string[] | 单个 `--input` 原样字符串；多个输入为数组，顺序即处理顺序 |
| `song` | 是 | string | ASCII 歌曲名（`--song` 或输入文件名主干） |
| `class` | 是 | `"auto"\|"P"\|"V"\|"S"` | CLI `--class` |
| `until` | 是 | `"recognition"\|"purify"\|"skeleton"\|"staff"\|"measure"\|"write"` | 停止层 |
| `provider` | 是 | `"deepseek"\|"stub"` | CLI 请求的 provider；实际 profile 来源看 `recognition.done.provider` |
| `dump_level` | 是 | `"json"\|"eval"\|"core"\|"crops"\|"full"` | `--dump-level` |
| `review_level` | 是 | `"minimal"\|"full"` | `--review-level` |
| `review` | 是 | bool | 最终是否走 review 路径（`--no-review` 覆盖后为 false） |

### `recognition.done`

| 字段 | 必填 | 类型 | 说明 |
|---|---|---|---|
| `page` | 是 | int | 1 起，输入页序 |
| `class` | 是 | `"P"\|"V"\|"S"\|"Unknown"` | profile 判定；`Unknown` 会在后续以 `E_LOW_CONFIDENCE` 失败 |
| `rows` | 是 | string[] | 元素 `"staff"\|"tab"\|"number"`；有效 RowPlan 首个 pattern 的旧 flat 投影；可为空数组 |
| `row_plan` | 是 | object | 有效 RowPlan（`{patterns:[{rows:[{kind,instrument,disposition,target,...}],binding?}]}`）；`--rows` 给出时是 CLI 计划（不合并/不覆盖 AI 观察），否则是 recognition 观察；见 [row_plan_spec.md](row_plan_spec.md) |
| `provider` | 是 | string | profile 实际来源：`"deepseek"\|"stub"\|"class-hint"\|"fallback"`（`--class` 跳过 AI 时为 `class-hint`；stub 失败回落为 `fallback`） |
| `confidence` | 是 | number | `[0,1]`；class-hint 为 `1.0`，fallback 为 `0.0` |
| `duration_ms` | 是 | number | 本页 recognition 墙钟毫秒；**易变** |

### `purify.done`

| 字段 | 必填 | 类型 | 说明 |
|---|---|---|---|
| `pages` | 是 | int | 净化后页数 |
| `warnings` | 是 | int | `PurifyReport.warnings` 条数（计数，不是数组） |
| `class` | 是 | `"P"\|"V"\|"S"` | purification 使用的类别 |
| `input_max_side_px` | 是 | int | 生效的输入降采样上限 |
| `page_max_side_px` | 是 | int | 生效的输出页上限 |

### `skeleton.started`

| 字段 | 必填 | 类型 | 说明 |
|---|---|---|---|
| `pages` | 是 | int | 输入净化页数 |

### `skeleton.done`

| 字段 | 必填 | 类型 | 说明 |
|---|---|---|---|
| `systems` | 是 | int | 系统数 |
| `cells` | 是 | int | `skeleton.measures.size()`（显示格数，含多小节休止格） |
| `expanded_measures` | 是 | int | 展开后小节数：`multi_rest_count>0` 按其值，否则 1 |
| `printed_read` | 是 | int | 读到印刷小节号（`printed>0`）的格数 |
| `warnings` | 是 | int | `skeleton.warnings` 条数（计数） |

### `staff.done`

| 字段 | 必填 | 类型 | 说明 |
|---|---|---|---|
| `cells` | 是 | int | 处理的 staff 格数 |
| `noteheads` | 是 | int | 符头总数 |
| `stems` | 是 | int | 符干总数 |
| `beams` | 是 | int | 横梁总数 |
| `flags` | 是 | int | 符尾总数 |
| `timings_ms` | 是 | object | 固定 13 键：`preprocess`/`prefilter`/`template_solid`/`template_hollow_small`/`template_hollow_large`/`candidates`/`postprocess`/`stems`/`beams`/`flags`/`accidentals`/`dots`/`connectors`，值为 number（ms，1 位小数）；仅观测、**易变** |
| `counts` | 是 | object | `{thresholded,local_max,verified,hollow_checked}`，均 int；诊断计数 |
| `cells_ms` | 是 | object | `{count:int, mean:number, p50:number, p95:number, max:number}`，逐格读图耗时分布（ms）；空样本时数值为 0；**易变** |

### `measure.started`

| 字段 | 必填 | 类型 | 说明 |
|---|---|---|---|
| `cells` | 是 | int | `skeleton.measures.size()`（进入 measure 的显示格数） |

### `measure.done`

`measure.done` 的 `data` 即 `measure_summary` 对象；`run.finished(until=measure)` 复用同一对象（§4）。

| 字段 | 必填 | 类型 | 说明 |
|---|---|---|---|
| `cells` | 是 | int | 成功产出 measure 数据的格数（只统计 `measure` 有值的 cell；TAB 读失败格不计） |
| `columns` | 是 | int | TAB 列总数 |
| `notes` | 是 | int | TAB 音符总数 |
| `rests` | 是 | int | 休止总数 |
| `abstained` | 是 | int | 带 `abstain` 的 measure 格数 |
| `failures` | 是 | int | measure 读格失败数（rests/audit 失败只进 warning，不计入此处） |
| `audit_skipped` | 是 | bool | 未带 `--dump`/`--review` 时为 true（不跑 audit） |
| `audit_warnings` | 是 | int | 各 cell audit warnings 条数之和 |
| `cell_failures` | 否 | array | 仅存在失败时出现；元素 `{index,stage,code,message}`（stage=`measure|rests|audit`）；无失败时**不输出**，旧事件形状不变 |

### `write.started`

| 字段 | 必填 | 类型 | 说明 |
|---|---|---|---|
| `out` | 是 | string | 输出 `.gp` 路径 |
| `strict` | 是 | bool | `--strict` 是否生效 |
| `score_doc` | 条件 | string | **仅 `aiaomr write` 子命令**出现（输入 `ScoreDocument` JSON 路径）；`run --until write` 无此键 |

### `write.done`

| 字段 | 必填 | 类型 | 说明 |
|---|---|---|---|
| `out` | 是 | string | 输出 `.gp` 路径 |
| `bytes` | 是 | int | 写出字节数（uint64） |
| `measures` | 是 | int | 写出的 GP7 小节数 |
| `incomplete_beats` | 是 | int | `kEmpty` 占位拍数（>0 需人工补） |
| `lossy` | 是 | bool | 是否 lossy；等价于 `lossy_reasons` 非空 |
| `lossy_reasons` | 是 | array | 元素 `{code:string, message:string}`；**始终输出数组，空数组也输出**；`code` 稳定可机器分类，`message` 人类可读、不保证稳定文本 |
| `warnings` | 否 | string[] | 仅非空时出现；人类可读，不用于机器分类 |
| `repeat` | 否 | int | 仅 `aiaomr write --repeat N`（N>1）出现 |

> `--musicxml`（仅 `run --until write`）：同一次写出另写 `<out>/<song>.musicxml`（MusicXML 4.0），
> 但**不新增事件或字段**——`write.started`/`write.done`/`run.finished` 的 `out`/`bytes` 仍指 `.gp`；
> 非 `--json` 人类摘要额外打印 `write: musicxml=<path> bytes=<N>`。MusicXML 写失败按 `E_WRITE`
> 失败（`run.failed`、退出 2；已写出的 `.gp` 不回收）。

### `review.render`

| 字段 | 必填 | 类型 | 说明 |
|---|---|---|---|
| `total_ms` | 是 | number | review 画布渲染累计墙钟毫秒（>0 才发事件）；**易变** |
| `pages` | 是 | int | 渲染页数 |

### `review.write_failed`

| 字段 | 必填 | 类型 | 说明 |
|---|---|---|---|
| `stage` | 是 | `"purify"\|"skeleton"\|"staff"\|"measure"\|"write"` | 失败所属阶段 |
| `operation` | 是 | `"write"\|"copy"\|"index"` | `write`=review PNG/annotations 写出或移动；`copy`=最终 `.gp` 复制；`index`=index 写入 |
| `message` | 是 | string | 错误描述（人类可读） |

### `run.finished`

| 字段 | 必填 | 类型 | 说明 |
|---|---|---|---|
| `song` | 是 | string | 所有 `--until` 均带 |
| `until` | 是 | string | 实际停止层（同 `run.started.until`） |
| `timings_ms` | 是 | object | 阶段名→ms，另有 `total`；键集合随 `--until` 与路径变化（如 `decode`/`recognition`/`purify`/`skeleton`/`staff`/`measure`/`measure_rests_sum`/`measure_audit_sum`/`dump`），**不得依赖固定键集**；仅观测、**易变** |
| `review_errors` | 是 | array | 元素 `{stage,operation,message}`（同 `review.write_failed`）；**空数组也输出** |
| `review_render_ms` | 否 | number | 仅 `--review` 且实际渲染时出现；与 `review.render.total_ms` 同源 |
| `review_render_pages` | 否 | int | 同上，与 `review.render.pages` 同源 |
| `pages` | 条件 | int | `until=recognition`（输入页数）或 `until=purify`（净化后页数） |
| `systems` | 条件 | int | `until=skeleton`：系统数 |
| `cells` | 条件 | int | `until=skeleton`：`skeleton.measures.size()`；`until=measure`：成功产出 measure 数据的格数（与 `measure.done.cells` 同源，语义不同，按 `until` 区分） |
| `expanded_measures` | 条件 | int | `until=skeleton`：展开后小节数 |
| `columns` | 条件 | int | `until=measure`：同 `measure.done.columns` |
| `notes` | 条件 | int | `until=measure`：同 `measure.done.notes` |
| `rests` | 条件 | int | `until=measure`：同 `measure.done.rests` |
| `abstained` | 条件 | int | `until=measure`：同 `measure.done.abstained` |
| `failures` | 条件 | int | `until=measure`：同 `measure.done.failures` |
| `audit_skipped` | 条件 | bool | `until=measure`：同 `measure.done.audit_skipped` |
| `audit_warnings` | 条件 | int | `until=measure`：同 `measure.done.audit_warnings` |
| `cell_failures` | 条件 | array | `until=measure` 且非空时：同 `measure.done.cell_failures` |
| `measure_cell_ms` | 条件 | object | 仅 `until=measure`：`{count, mean, p50, p95, max}` 逐格读图耗时；**易变** |
| `out` | 条件 | string | `until=write`：同 `write.done.out` |
| `bytes` | 条件 | int | `until=write`：同 `write.done.bytes` |
| `measures` | 条件 | int | `until=write`：同 `write.done.measures` |
| `incomplete_beats` | 条件 | int | `until=write`：同 `write.done.incomplete_beats` |
| `lossy` | 条件 | bool | `until=write`：同 `write.done.lossy` |
| `lossy_reasons` | 条件 | array | `until=write`：与 `write.done.lossy_reasons` 同源同值 |
| `warnings` | 条件 | string[] | `until=write` 且非空时：同 `write.done.warnings` |

`until=staff` 只带公共字段（`song`/`until`/`timings_ms`/`review_errors`/`review_render_*`）。

### `run.failed`

| 字段 | 必填 | 类型 | 说明 |
|---|---|---|---|
| `code` | 是 | string | 参数错误为 `E_BAD_ARGUMENTS`；运行期错误为 `E_INPUT`/`E_PROCESSING`/`E_TOOL`/`E_IMAGE_INVALID`/`E_VLM_UNAVAILABLE`/`E_VLM_SCHEMA`/`E_LOW_CONFIDENCE`/`E_PURIFY_FAILED`/`E_SKELETON_FAILED`/`E_MEASURE_FAILED`/`E_WRITE`/`E_CONFIG_ERROR` 之一 |
| `message` | 是 | string | 错误描述（人类可读；不保证稳定文本） |

## 4. 同源字段（single source）

- **写出摘要**：`write.done.data` 与 `run.finished(until=write).data` 中
  `out`/`bytes`/`measures`/`incomplete_beats`/`lossy`/`lossy_reasons`（以及条件 `warnings`）由
  `src/cli/core/events.cpp::write_result_json(const writers::WriteResult&, int repeat)` 一次构造，
  `run.finished` 在其上追加 `song`/`until` 与收尾字段；`aiaomr write` 的 `write.done` 也用同一 helper
  （多一个条件 `repeat`）。`lossy == !lossy_reasons.empty()`；事件中**没有** lossy 计数键，计数取数组长度。
- **measure 摘要**：`measure.done.data` 与 `run.finished(until=measure).data` 共用
  `measure_summary(...)` 对象；后者在其上追加 `song`/`until`/`measure_cell_ms` 与收尾字段。
- **review 计时**：`review.render.data` 与 `run.finished.review_render_ms/review_render_pages` 来自同一
  `ReviewRenderStats`；只在 `--review` 且 `total_ms > 0` 时同时出现。
- **review 错误**：每条 `review.write_failed.data` 与 `run.finished.review_errors[]` 来自同一
  `ReviewFailure{stage,operation,message}`；`--review` 且 `review_errors` 非空时退出码 2。
- **skeleton 摘要**：`run.finished(until=skeleton)` 的 `systems`/`cells`/`expanded_measures` 与
  `skeleton.done` 同值；`run.finished` 不重复 `printed_read`/`warnings`。

## 5. 退出码

| 退出码 | 含义 | 触发（含示例） | 事件 |
|---|---|---|---|
| `0` | 成功 | `run`/`write` 正常完成；`--help`/`--version` | 成功流以 `run.finished` 收尾；`--help`/`--version` 无事件 |
| `1` | 输入/处理失败 | 读图/识别/净化/骨架/measure/配置运行期错误，`E_INPUT` 等（含 `aiaomr write` 的 `--score-doc` 读/解析失败） | `run.failed`（`code` 对应错误码） |
| `2` | 写出/工具失败 | `E_WRITE`/`E_TOOL`；`--strict` 因 lossy 拒绝写出（`E_WRITE`，不落盘）；`--review` 下 `review_errors` 非空 | `--strict` 失败为 `run.failed`；review 错误为 `run.finished`（`review_errors` 非空） |
| `3` | 参数错误 | 非法枚举（`--until`/`--class`/`--rows`/`--write-tracks`/`--provider`/`--dump-level`/`--review-level`/`--review-group`）、非法 `--rows` 语法/kept instrument、非法 `--review-root`、`--provider stub` 缺 `--stub-path`；CLI11 解析失败（缺必填项、未知选项、类型/范围错误，如 `--repeat 0`）；无子命令 | 语义参数错误：`run.failed` 且 `code=E_BAD_ARGUMENTS`；CLI11 解析失败与无子命令：**不发事件** |

错误码 → 退出码（`exit_code_for`，单一映射）：

| 错误码 | 退出码 |
|---|---|
| `E_WRITE`、`E_TOOL` | `2` |
| `E_INPUT`、`E_PROCESSING`、`E_IMAGE_INVALID`、`E_VLM_UNAVAILABLE`、`E_VLM_SCHEMA`、`E_LOW_CONFIDENCE`、`E_PURIFY_FAILED`、`E_SKELETON_FAILED`、`E_MEASURE_FAILED`、`E_CONFIG_ERROR` | `1` |
| `E_BAD_ARGUMENTS`（仅参数错误事件） | `3` |

补充约定：

- 常量：`kExitCodeOk=0`、`kExitCodeRuntime=1`、`kExitCodeWriteOrTool=2`、`kExitCodeBadArguments=3`
  （`src/cli/core/events.hpp`）。
- CLI11 解析：help/version 的 `0` 保持 `0`；其余解析错误统一映射为 `3`（`exit_code_for_cli_parse`）。
- 无子命令：打印 `--help` 到 stdout 并退出 `3`；`--json` 不改变该行为，不发事件。
- `--review` 且 `review_errors` 非空：主产物已写出，发 `run.finished`（不补发 `run.failed`），退出 `2`。
- `--strict` 失败：`fail()` 发 `run.failed`（`code=E_WRITE`），不写 `.gp`、不发 `write.done`/`run.finished`。
- `aiaomr write` 继承同一 0/1/2/3 表；但成功流只到 `write.done`（无 `run.finished`）。

## 6. 兼容策略

### 6.1 当前版本与旧事件流

- 当前 `schema_version = 1`（整数）。v1 基线由 A10 确立：信封三键 + §2/§3 事件与字段。
- **A10 之前的旧读取方/旧事件流**：事件无 `schema_version` 键。读取方必须把缺失视为 `1`；
  旧事件流中 `run.finished(until=write)` 没有 `bytes`/`warnings`、`recognition` 早退无 `song`，
  这些属于 v1 内新增的可选/条件字段，读取方按可选处理即可。
- 读取方规则：按 `event` 名过滤（不按位置/条数）；忽略未知顶层键与未知 `data` 字段；不要求 `data`
  键集完全等于本文；缺失的可选/条件字段按缺省处理（如 `warnings` 缺省=无、`review_render_ms` 缺省=未渲染）。

### 6.2 v1 内允许（向后兼容的增量）

- 新增事件名；新增 `data` 字段（可选或条件字段；即使总是输出，旧读取方也须忽略未知字段）。
- 新增枚举成员/新 `provider` 值（读取方应容忍未知字符串，而不是崩溃）。
- 修正字段值（如更准确的计数）不视为契约破坏，但涉及语义变化的须在 §8 变更记录说明。

**破坏性变更**（必须递增 `kEventSchemaVersion`，并更新本文 §8 迁移说明、C++ 与 Python 契约测试）：
删除/重命名/改类型既有字段；改变既有字段或 `code`/`operation` 的含义；把可选字段改为必填；
删除事件或改变 §2 的顺序保证；`data` 不再是 object。

兼容期：v1 内保证只增不删；破坏性变更进入新 major 版本，须在同一变更中更新本 spec 与读取方说明，
旧版本事件流不再由 CLI 产出，但读取方对上一版本缺失/旧字段的容错至少保留一个版本（Python 读旧 dump/
fixture 时忽略未知或缺失字段，不因旧事件流崩溃）。不存在 v1/v2 双版本同时发射；版本切换单列提交。

### 6.3 易变字段（契约测试与读取方不得钉死）

`duration_ms`、`timings_ms.*`、`cells_ms.*`、`measure_cell_ms.*`、`review.render.total_ms`、
`review_render_ms`、`bytes`（随编码器版本/输入）、`out`/`input`/`score_doc` 路径（随 cwd/参数）、
`warnings[].` 与 `review_errors[].message` 等人类可读文本、`confidence` 的显示精度。
机器分类只用 `lossy_reasons[].code`、`error.code`、`review_errors[].stage/operation`；
契约测试只对这些易变字段断言存在性/类型，不断言数值。

## 7. 读取方与测试守护

- Python：`python/aiaomr_assess/cli/cli_io.py::parse_events` 只解析 JSON 行（非 JSON 行忽略）；
  `cli_run.py::events_review_errors` 读 `run.finished.data.review_errors`（空/缺失返回 `[]`）；
  `cli_run.py::_attach_final_gp` 读 `write.done`（`bytes/measures/incomplete_beats/lossy/
  lossy_reasons`）与 `write.started.strict`，并把最终 `.gp` 挂到 `final_gp`/`review_final_gp`。
  这些读取方忽略新信封的 `schema_version`，对旧事件流保持兼容。
- 工具：`tools/assessment/benchmark.py` 读 `run.finished.data.timings_ms`；
  `tools/webui` 读 `write.done`/`write.started` 的 `data`。均只按 `event`/`data` 取字段。
  （旧 `tools/perf/run_perf.py` 已随 2026-12-19 Python 清理删除。）
- C++ 契约测试：`src/cli/tests/api/event_contract_test.cpp`（`aiaomr_cli_tests`）守护信封三键与
  `schema_version`、`run.failed`、`write_result_json` 字段集合/可选规则、`write` 子命令事件序列、
  `finish_event` 公共字段与 review 同源、退出码表。
- Python 读取方测试：`python/aiaomr_assess/tests/test_event_contract.py` 已随 2026-12-19 清理整体删除；
  读取方仍由评估主链使用，事件/退出码契约由 C++ 契约测试守护。

## 8. 变更记录

- **v1（A10，2026-12-15）**：确立信封 `{"event","schema_version":1,"data"}`（所有事件统一带
  `schema_version`）；补齐 `run.failed`/`review.write_failed` 等实际事件文档；新增独立事件 spec 并修正
  README/outline 事件/退出码描述。增量字段（均向后兼容）：所有事件信封新增 `schema_version`；
  `run.finished(until=recognition)` 新增 `song`；`run.finished(until=write)` 与 `write.done` 改由
  `write_result_json` 同源构造，因而新增 `bytes` 与（非空时的）`warnings`。未删除/重命名/改类型任何
  既有字段。
- **2026-12-24（schema 仍 1，产物格式变更）**：写出产物由旧二进制改为 Guitar Pro 7/8 `.gp`
  （`write.started.out`/`write.done.out` 后缀 `.gp`；`measures` 为 GP7 小节数；`lossy_reasons` 的
  code 集合改为 GP7 写层口径，见 [gp7_format_notes.md](gp7_format_notes.md) §5）；新增 `--musicxml`
  并列输出但不新增事件字段。信封、事件名、字段集合与退出码不变。
