# Prompt 实现规范（prompt spec）

> 状态：Draft v0.1（2026-11-13）。适用：recognition 的 VLM prompt（当前唯一 AI 读图入口）。
> 数据/API 见 [recognition_spec.md](recognition_spec.md)；架构见
> [architecture/recognition.md](../architecture/recognition.md)。后续 skeleton/measure 的预留审核 prompt
> 也按本文的“前缀/后缀/版本/校验”规则实现。

## 0. 目标

- prompt 是**代码资产**，不是随手字符串：可版本化、可 diff、可测试、可缓存。
- 稳定前缀逐字节不变（缓存命中）；可变信息只放后缀。
- 只要求模型输出 3 个字段：`class`、`instrument`、`systems`（per-system 行 kind 列表）。
- 不要求坐标、弦数、逐行置信度、整体 confidence、音符。
- 前缀中不出现 truth、指标、旧读数、API key。

## 1. 文件与版本

```text
src/recognition/prompts/
  classify.md          # 稳定前缀正文
  suffix.md            # 可变后缀模板（只含占位符）
  versions.toml        # prompt_id -> version + sha256
```

`versions.toml`：

```toml
[recognition.classify]
version = "recognition-classify-3"
prefix_sha256 = "<构建时校验>"
schema_version = "3"   # 必须等于 kProfileSchemaVersion，否则加载失败
```

规则：

- `classify.md` 只存**稳定前缀**；不含版本号、时间、页码、用户参数。
- `suffix.md` 只含可变占位符；由代码渲染，不拼进 prefix。
- 版本号只进请求元数据（`prompt_version`）与缓存键，不嵌进 prefix。
- 修改 prefix 必须 bump version + 更新 sha + 重跑 prompt 测试；不得只改正文。

## 2. 请求结构

一次 recognition 请求：

```text
messages[0] = system: <classify.md 前缀>
messages[1] = user:   [image thumbnail] + "\n" + <渲染后的 suffix>
response_format = {"type":"json_object"}   # 若 provider 支持
temperature = 0（若支持）
max_tokens = 300
```

- 只发一张缩略图（长边 ≤1600、≤1.2 MP），不发原图整页、不发多图。
- `suffix` 不含 `--strings`（弦数不由模型填），也不含 `--class`（有 `--class` 时直接跳过 AI）；
  只含图片尺寸与可选页码。
- 不用 few-shot 多图；最多一个最小 JSON 示例（在 prefix 内）。

## 3. 稳定前缀（classify.md）

以下为规范文本，实现时应逐字节保持（可改排版但必须重新版本化）：

```text
You are a strict image classifier for bass/guitar sheet-music images.
Return exactly one JSON object and nothing else. Do not use markdown.

Classify the input image into one of:
P = clean page (scanned or exported, no video UI)
V = video screenshot or video long-image (player UI, frames)
S = scrolling screenshot or scroll long-image (scrollbar, stitched strips)
Unknown = cannot decide

Also report the vertical structure of every score system on the page, top to bottom.
A system is one horizontal group of rows read together. Each system is a list of row kinds, top to bottom:
staff = five-line staff row
tab = TAB row (its string count is an internal property, not a row kind)
number = numbered notation row

Rules:
1. "systems" is an array of systems ordered top to bottom; each system is a non-empty array of row kinds ordered top to bottom.
2. Do not merge different systems and do not repeat a system. Do not invent rows and do not include title/author/lyric text.
3. Do not output coordinates, bounding boxes, string counts, note names, or confidence numbers.
4. Do not output explanations. If unsure, use "Unknown" for class and/or leave "systems" empty.
5. "class" must be one of P, V, S, Unknown.
6. "instrument" must be one of bass, guitar, unknown.
7. A page may have different row structures in different systems; list each system separately. Each system has at most 16 rows.

Output schema:
{"class":"P|V|S|Unknown","instrument":"bass|guitar|unknown","systems":[["staff","tab"],["staff","tab"]]}

Example:
{"class":"P","instrument":"bass","systems":[["staff","tab"],["staff","tab"]]}
```

## 4. 可变后缀（suffix.md）

```text
Image: {{width}}x{{height}} px.
{{#page_index}}Page index: {{page_index}}.{{/page_index}}
```

渲染规则：

- 占位符为空时整行删除；不留空行。
- 只允许白名单变量：`width`、`height`、`page_index`。
- 禁止放入：truth、expected、旧读数、文件名中的真实曲名、API key、路径。
- `page_index` 从 1 开始。
- 渲染后 suffix 长度上限 500 字符；超限报配置错误。

## 5. 解析与校验（与 recognition_spec 一致）

1. 严格 `json::parse`；禁止正则抠 JSON。
2. 只接受 `class`、`instrument`、`systems`（及旧 `rows`）；其他字段忽略。
3. `class` 枚举；`instrument` 枚举；`systems` 为数组的数组，每个 system 非空且长度 1..16
   （元素为 `RowKind` 字符串）；旧 `rows` 为 `RowKind` 字符串数组，长度 0..8。
4. `systems` 顺序即 system 自上而下、内层顺序即行自上而下；每 system 内重复相邻 kind 记 warning，
   不自动去重；`systems` 非空时忽略同响应里的旧 `rows`。
5. 空 `systems`/空 `rows` 合法；`class=Unknown` 合法，但进入人工/`--class`。
6. 不接受坐标/字符串数字/confidence；出现也不使用。
7. schema 错不重试；按 recognition_spec 回落 P + warning。

## 6. 版本、缓存与可复现

- 缓存键包含 `prompt_version`、`schema_version`、`model`、缩略图版本；
  同图不同 prompt 版本不得命中同一缓存。
- 每次调用把 `prompt_version` 写入 `calls/*.req.json` 与 review `annotations.json` 元数据。
- 同版本 prefix 的 sha256 由测试锁死；suffix 不参与前缀 sha。
- 更换模型必须重跑 assessment，不自动沿用旧分数。

## 7. 测试

- `test_prompt_prefix_stable`：prefix sha256 与 `versions.toml` 一致。
- `test_prompt_no_forbidden`：不出现 truth/指标/key/坐标/置信度/弦数要求。
- `test_prompt_schema_example`：示例能被 `parse_response` 解析。
- `test_suffix_render`：空占位符、page_index、长度上限。
- `test_cache_key_includes_prompt_version`：改版本必 miss。
- `test_unknown_allowed`：`class=Unknown`、空 `systems`/旧空 `rows` 均合法。

## 8. 禁止项

- 不把整页原图/多图发给模型；只发缩略图。
- 不要求模型输出坐标、弦数、逐行/整体 confidence、音符、IR。
- 不把模型回复拼接回 prompt 做“自我修复”；schema 错直接回落。
- 不在 prompt 中放真值、expected、评测指标、旧读数。
- 不在 prefix 中放版本号、时间戳、页码、用户输入。
- 不把 prompt 正文硬编码在多个文件；单一来源 `src/recognition/prompts/`。

## 9. 开放问题

1. 后续 skeleton/measure 预留审核 prompt 的 ID/版本命名，沿用 `recognition-classify-1` 风格。
2. 是否把 prompt 编译进二进制（避免运行期路径）；当前先运行时读取 + 测试校验。
3. provider 不支持 `response_format` 时的降级策略（仍要求纯 JSON，解析失败即回落）。
