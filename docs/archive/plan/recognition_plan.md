# recognition 实现计划

> 状态：v0.2（2026-11-13）。规范见 [spec/recognition_spec.md](../../spec/recognition_spec.md)、
> [spec/prompt_spec.md](../../spec/prompt_spec.md)；架构见 [architecture/recognition.md](../../architecture/recognition.md)。
> 目标：实现“图片 → ImageProfile（class/乐器/行序列）”的 C++ 层，跑通 stub 与真实 VLM。
> 前置：M0a（CMake/`common`/`Result<T>`/`Image`/`ImageProfile` 类型、`aiaomr_recognition` target）。
> **并行分工见 [m1_coordination.md](m1_coordination.md)：本文件 R0–R5、R7 属 recognition-team；
> R6（CLI 接线）与 R8（assessment 接入）由 Lead 统一实现，避免与 purify 队抢 CLI。**

## 0. 范围

- 输入：`common::Image`（RGB 8-bit）。
- 输出：`ImageProfile`：`cls`、`instrument`、`string_count`（0/4..12）、`rows`（单个小节的垂直结构，`RowKind`=staff/tab/number 有序列表）、
  系统 confidence、provider/model/prompt_version。
- AI 只输出 `class`、`instrument`、`rows`；不输出坐标/弦数/音符/confidence。
- 不做：裁片、净化、谱号/拍号、音符/弦品、IR/GP5。

## 1. 交付物

```text
include/aiaomr/recognition/api.hpp
src/recognition/
  classify/{prompt,parse,client,cache}.{hpp,cpp}
  layout/{rows,fallback}.{hpp,cpp}
  prompts/{classify.md,suffix.md,versions.toml}
  evidence/dump.{hpp,cpp}
src/recognition/tests/{unit,api,fixtures}/
configs/recognition.toml          # 已有，按 spec 校对
```

CMake target：`aiaomr_recognition`；依赖 `aiaomr_common` + libcurl + nlohmann/json + OpenCV（缩略图）；
不依赖 skeleton/measure/writers。

## 2. 任务分解

### R0 · 骨架与契约

- 建 target/目录/空实现；public 头只暴露 spec 中的类型与函数。
- 校对 `ImageProfile` 字段：`cls/instrument/string_count/rows/confidence/provider/model/prompt_version`。
- `configs/recognition.toml` 与 spec 对齐（无 `min_confidence`）。
- 验收：`cmake --build` 通过；`api.hpp` 可被测试单独编译；无跨层 include。

### R1 · Prompt 资产与注册

- 新建 `classify.md`（稳定前缀）、`suffix.md`（`width/height/page_index`）、`versions.toml`。
- prompt 正文按 [spec/prompt_spec.md](../../spec/prompt_spec.md) 逐字节落地；版本 `recognition-classify-1`。
- 实现 `prompt.cpp`：加载/拼接/渲染；suffix 变量白名单；长度上限。
- 测试：prefix sha 与 versions 一致；无 truth/指标/key/坐标/confidence/弦数要求；示例可解析。
- 验收：`test_prompt_*` 全绿；改 prefix 必测试失败（提示 bump version）。

### R2 · 解析、校验与 stub

- `parse.cpp`：严格 JSON；只取 `class/instrument/rows`；枚举/长度/顺序校验；未知字段忽略。
- `layout/rows.cpp`：相邻重复 kind warning；空 rows 合法；`Unknown` 合法。
- `layout/fallback.cpp`：AI 不可用/超时/schema 错 → `P` + rows 空 + warning。
- `stub`：读 `tests/fixtures/*.json`，禁止网络。
- 测试：正例/缺 class/错误枚举/空 rows/Unknown/越界/重复；无坐标字段也能通过。
- 验收：stub 路径零网络；profile 逐字段符合 spec。

### R3 · Provider 客户端

- libcurl 实现 OpenAI 兼容请求：一张缩略图 + 文本；`response_format=json_object`；
  `temperature=0`/`max_tokens=300`（支持时）。
- key：只读 DSH 注入的 `DEEPSEEK_API_KEY`；无 key 返回 `E_VLM_UNAVAILABLE`。
- 错误映射：网络/5xx/429 重试 ≤1；401/403/schema 不重试。
- 日志/事件脱敏：不打印 key、完整 prompt、完整响应。
- 测试：fake HTTP server 或注入 transport；401/超时/非法 JSON；key 不出现在日志。
- 验收：真实 key 手工 smoke 一张图；失败可回落，不崩。

### R4 · 缓存

- key = `sha256(原图) + prompt_version + schema_version + model + string_count_hint + 缩略图版本`。
- 只缓存成功 profile；损坏当 miss；失败不缓存；缓存命中不调用网络。
- 测试：同图两跑命中；改版本 miss；损坏文件 miss。
- 验收：无网络时第二次运行返回同 profile。

### R5 · Review 输出

- `dump` 只写 `page_XXX.profile.json`（class/乐器/弦数/行序列/confidence/provider/prompt_version）；
  **不输出图片、不写 annotations.json**（没有坐标可画）。
- 路径：`assessment/review/<yyyymmddhhmm>/<class|single>/<song>/`（平铺，无 stage 子目录）。
- 测试：无 `--review` 不写；有 `--review` 文件齐全；不写 `assessment/P|V|S`。
- 验收：review 文件可读、可删、不影响退出码。

### R6 · CLI 接线

- `aiaomr run --review`、`aiaomr assess --review` 调本层；支持 `--class`/`--strings`/`--rows`/`--provider`。
- `--class` 有值时跳过 AI，返回 hint profile；`--strings` 只写 profile，不调 AI。
- 事件：`recognition.started/done/fallback`；字段按 spec；不输出 key/图片。
- 验收：stub 下 `--until recognition` 输出 profile.json；`--review` 生成审核图。

### R7 · 测试与 fixture

- 单测：prompt、parse、rows、cache、fallback。
- API 契约：stub、class_hint、string_count_hint、Unknown、无坐标字段。
- fixture：P/V/S 各至少 1 个小图 + stub 响应；真实图从 assessment 取。
- 零网络守卫：测试进程不允许 socket/HTTP。
- 验收：`ctest -L recognition` 全绿；无真实 API 调用。

### R8 · Assessment 接入

- 对 `assessment/P|V|S` 的 ready 单元跑 recognition；记录 class/行序列。
- 指标：class 准确率、行 kind 序列全对率；不评框 IoU。
- 失败单元/不一致生成 review；不读 truth 调 prompt。
- 验收：4 个 ready 单元有 profile + review；指标写入报告。

## 3. 依赖与顺序

```text
R0 ─► R1 ─► R2 ─► R3 ─► R4 ─► R5 ─► R6 ─► R8
                    └────► R7（可与 R5/R6 并行）
```

- R2 可用 stub 先行，不阻塞 R3/R4。
- R5/R6 依赖 R2 的 profile 结构；R8 依赖 R6。
- 每完成一个任务跑本层测试并报告真实输出。

## 4. 验收清单

- [ ] `aiaomr_recognition` 不依赖其它业务层；public 头自包含。
- [ ] AI 只请求/解析 `class/instrument/rows`；无坐标/弦数/confidence。
- [ ] prompt 前缀 sha 稳定；版本/缓存键正确；无 truth/指标/key。
- [ ] API key 只用 DSH 注入的 `DEEPSEEK_API_KEY`；日志/缓存无泄漏。
- [ ] stub 零网络；无 key 可回落；schema 错不重试。
- [ ] `--review` 输出文字标签图，不画行框；不写 assessment 原始单元。
- [ ] ready assessment 单元 class/行序列指标达标；review 可人工复核。

## 5. 风险

| 风险 | 对策 |
|---|---|
| VLM 行序列不稳 | 只验 kind 顺序；失败/Unknown 交人工；不要求框 |
| 真实 key 不可用 | stub + `--class` 兜底；CI 不依赖真 key |
| prompt 漂移 | versions + sha 测试；改 prefix 必须 bump |
| 缓存误命中 | key 含 prompt/schema/model/缩略图版本；损坏当 miss |
| 成本/延迟 | 1.2 MP 缩略图；缓存；重试上限 1 |

## 6. Manual review

- 入口：`aiaomr assess --review` / `aiaomr run --review`；只由 CLI 参数触发，不带不生成。
- 路径：
  - `assess`：`assessment/review/<yyyymmddhhmm>/<class>/<id>/`
  - `run`：`assessment/review/<yyyymmddhhmm>/single/<song>/`
- 文件：`page_XXX.profile.json`（无图片）。
  - 原图 + 文字标签：class、乐器、行序列；**不画行框**（行框由 skeleton 负责）。
  - `annotations.json` 用 `kind=row_label`；颜色/字体见
    [spec/manual_review_spec.md](../../spec/manual_review_spec.md)。
- 触发规则：
  - `assess --review`：对本次实际运行的 ready 单元生成；失败单元即使没显式 `--review` 也自动生成。
  - dev-only 单元可选；不生成也不影响 incomplete 状态。
- 只给人看：不参与评分、不写 expected/golden、不影响退出码；`assessment/review/` 已进 `.gitignore`。
- 报告可选 `review` 路径；`check_units` 不扫描 review。
- 验收：
  - [ ] 有 `--review` 时生成 `<timestamp>/<class|single>/<song>/page_*.profile.json`（无图片/annotations）；
  - [ ] 无 `--review` 时不产生 review 目录；
  - [ ] review 不写入 `assessment/P|V|S` 原始单元；
  - [ ] 生成失败只 warning，不阻断主流程。


