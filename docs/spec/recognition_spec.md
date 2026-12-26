# recognition 实现规范（recognition spec）

> 状态：Draft v0.3（2026-12-23，schema v3 / per-system row_plan）。上级设计见 [architecture/recognition.md](../architecture/recognition.md)；
> 审核图见 [architecture/manual_review.md](../archive/architecture/manual_review.md) 与
> [manual_review_spec.md](manual_review_spec.md)；prompt 正文/版本规则见 [prompt_spec.md](prompt_spec.md)；
> 实现任务见 [plan/recognition_plan.md](../archive/plan/recognition_plan.md)。

## 0. 范围与 AI 边界

- 输入：一张已解码图片（`common::Image`，RGB 8-bit）。
- 输出：`ImageProfile`：class、乐器、行计划（per-system RowPlan）、旧 flat 行兼容投影、弦数提示、
  系统置信度、版本。
- **AI 只填三样**：`class`、`instrument`、`systems`（每个 system 的有序 kind 列表）；旧响应
  `rows`（单小节 flat 列表）仍兼容。行/乐器/移调公共类型见 [row_plan_spec.md](row_plan_spec.md)。
- AI **不填**：像素坐标/框、逐行置信度、弦数、音符、整体自评置信度、IR。
- 弦数由 `--strings` 或下游 skeleton 检测；本层只透传，不要求模型数弦。
- 非目标：多页聚合、UI 去除、谱线/小节检测、模型训练。

依据：VLM 擅长“这是什么/大概有哪几行”，不擅长精确框、数弦、稳定自评置信度；
把这三样压给模型会降低可靠性，也难验收。

## 1. 数据契约

```cpp
enum class InputClass { P, V, S, Unknown };
using common::Instrument; // 页面级 AI 仍只回 bass/guitar/unknown；RowSpec 可用全部子类型
using common::RowKind;    // Staff, Tab, Number

struct ImageProfile {
    InputClass cls;
    Instrument instrument;
    int string_count;              // 0=unknown；4..12；来自 --strings，不是 AI
    std::vector<RowKind> rows;     // 旧 flat 兼容投影 = row_plan 首个 pattern 的 kind 列表
    common::RowPlan row_plan;      // 有效行计划（CLI --rows 优先；否则 recognition 观察）
    double confidence;             // 系统置信度：已知 class=1.0，Unknown=0
    std::string provider;
    std::string model;
    std::string prompt_version;
    std::string schema_version;    // 当前 "3"（v2→v3 增 per-system row_plan）
};
```

约束：

- `row_plan` 是**有效行计划**：`RowPlan { patterns: [ { rows: [RowSpec], binding? } ] }`；
  每个 pattern 是一个 system 的行结构（1..16 行），`RowSpec{kind,instrument,track,disposition,target}`
  见 [row_plan_spec.md](row_plan_spec.md)。只区分 staff / tab / number 三类，自上而下有序，不要求坐标。
- `rows` 是旧 flat 兼容投影：等于 `row_plan.patterns[0].rows` 的全部 kind（含 `kDrop`），无 pattern
  时为空；`validate_profile` 强制两者一致。
- recognition 观察的 patterns 不带 `binding`（per-system 顺序由 purify T13 按行数/kind 证据匹配）；
  binding 只由 CLI `--rows` 的 `@page.system:` 产生。
- TAB 的弦数是 tab 行**内部属性**（`string_count`），不是行类型。
- `rows` 相邻重复只记 warning，不自动去重。
- `string_count` 允许 0 或 4..12；0 表示未知，不是“4 弦”。
- `confidence` 不由 AI 提供；用于报告/门控提示，不用于自动猜类。
- 页面尺度不再由 recognition 估计：旧的 `min_tab_band_px` 行投影已删除，P 的归一化尺度在
  purify 页内实测（见 purify_spec §7.8.2）。
- `schema_version` 当前为 `"3"`。v2→v3 增 `row_plan` 字段：旧 `"1"`/`"2"` 输入**一律拒绝**
  （profile 校验失败、旧缓存当 miss、旧 prompt 资产加载报 `E_CONFIG_ERROR`），不做就地升级。
  理由：旧 profiles 没有有效行计划，静默补行会掩盖未同步的 prompt/缓存/下游读取方。
- `Unknown` 只表示判不出；识别层不把 Unknown 当 P 用（CLI 要求显式 `--class`）。purify 公共 API
  对 Unknown 按 P 兜底（`to_purify_class`），直接调用 purify 的调用方需自行保证已分类。

## 2. API

```cpp
struct RecognizeOptions {
    std::optional<InputClass> class_hint;   // --class 时跳过 AI
    std::optional<int> string_count_hint;   // --strings；4..12
    std::optional<std::vector<RowKind>> rows_hint;  // 旧 rows：仅观察为空时填
    std::optional<common::RowPlan> row_plan_hint;   // CLI --rows 有效计划：覆盖观察、不入缓存
    std::string provider{"deepseek"};       // deepseek | stub
    std::string model;                      // 空=provider 默认
    std::string prompt_path;                // 空=内置
    std::filesystem::path stub_path;        // provider=stub 的回放文件或目录
    int max_side_px{1600};
    int max_pixels{1'200'000};
    int min_side_px{800};
    int jpeg_quality{88};
    int timeout_ms{60'000};
    int max_retries{1};
    std::filesystem::path cache_dir;        // 空=不落缓存
};

Result<ImageProfile> recognize(const Image&, const RecognizeOptions&);
Result<void> validate_profile(const ImageProfile&);
Result<RecognizeOptions> load_options(const common::Json& config);  // 配置键→options
common::Json to_json(const ImageProfile&);                          // dump 与 CLI 事件共用
void dump(const ImageProfile&, int page, const DumpOptions&);       // 只写 profile JSON，见 manual_review
```

- 不抛异常；网络/鉴权/schema 错误映射为 `Error`。
- `validate_profile` 校验字段、`row_plan` 形状、`rows == legacy_rows(row_plan)` 与 `schema_version`；
  非当前版本返回 `E_VLM_SCHEMA`（不升级）。
- `class_hint` 有值：不调用 AI，返回 `{cls=*hint, confidence=1.0}` 并记 warning；行由
  `row_plan_hint`（CLI）或旧 `rows_hint`（仅观察为空时）在 public `recognize` 施加。
- `row_plan_hint` 有值：public `recognize` 在观察（AI/class-hint/fallback/缓存命中）完成后
  **无条件覆盖** `row_plan` 与 `rows`，不合并、不补齐；缓存只存观察（见 §7）。
- 旧 `rows_hint`：保留「观察为空时填」语义；CLI 不再使用（CLI 走 `row_plan_hint`）。
- `string_count_hint` 有值：写入 profile；与 AI 无关，不产生 `strings_override`。
- `provider=stub` 只读本地 fixture，禁止网络；必须配置 `stub_path`（文件=单响应；目录=先按图像指纹找
  `<hash>.json`，再回落 `default.json`）。CLI 参数期校验：缺路径/非法 provider → 参数错误（退出码 3），
  `--class` 不跳过校验；不再静默回落 `P`（P0-12）。
- 配置校验（`src/recognition/config.cpp` 是键清单/类型唯一来源）：缺键回退默认值；未知键、坏类型、
  非 table 的 `[recognition]` 返回 `E_CONFIG_ERROR`，不静默回退。`stub_path` 只接受字符串，缺键
  留空（由 CLI 参数期再判 provider=stub 是否缺路径）；`string_count` 语义不变（0=自动，>=4 显式）。

`recognition.toml` 的键默认值：

| 键 | 默认值 | 说明 |
|---|---|---|
| `string_count` | 0 | optional hint：0=不设 `string_count_hint`；4..12 写入 hint；1..3 忽略（`load_options` 处理） |

- spec 覆盖口径（`tools/check_config_defaults.py`）：`configs/recognition.toml` 的 6 个标量键
  （`max_side_px`/`max_pixels`/`min_side_px`/`jpeg_quality`/`timeout_ms`/`max_retries`）与
  `RecognizeOptions` 默认值、本文件代码块三方校验（6/6）；`string_count` 显式 skip——它映射
  `optional<int> string_count_hint`（缺省/0 不设 hint、>=4 才写入），没有结构体标量默认值可比，
  不是遗漏；上表补齐它的 spec 默认语义，因此 spec 覆盖 53/53，唯一 skip 仍为本键。

## 3. Provider、鉴权与请求

### 3.1 API key

- 开发/测试使用 **DSH 已记录的 `DEEPSEEK_API_KEY`**（环境注入），不复制到仓库/配置。
- CI 用 secret 注入；本地没有 key 时用 `--provider stub --stub-path <file|dir>`（或 config
  `[recognition] stub_path`）或 `--class`，不得伪造 key。CLI 默认 `--provider deepseek`，无 key 时
  回落 `P` + warning。
- key 只在 provider 客户端内存中；日志/事件/缓存/报错一律脱敏。

### 3.2 endpoint/model

- OpenAI 兼容：`POST <base_url>/chat/completions`；`base_url`/`model` 走
  `configs/providers/deepseek.toml`（后续创建），本 spec 不写死厂商字面量。
- 请求：**一张**缩略图 + 一段文本；`response_format={"type":"json_object"}`（若支持）。
- `max_tokens` 固定小值（如 300）；`temperature` 若支持则 0；非流式。
- 重试：网络/5xx/429 最多 `max_retries` 次；401/403/schema 错不重试。

### 3.3 错误映射

| 情况 | 错误 | 行为 |
|---|---|---|
| 空图/尺寸异常 | `E_IMAGE_INVALID` | 阻断该图 |
| 网络/超时/鉴权 | `E_VLM_UNAVAILABLE` | 回落 `P` + warning |
| 非 JSON | `E_VLM_SCHEMA` | 回落 `P` + warning |
| JSON 字段/枚举非法 | `E_VLM_SCHEMA` | 回落 `P` + warning |
| class=Unknown | `E_LOW_CONFIDENCE`（warning） | 要求 `--class` 或人工 |

## 4. 缩略图与分辨率

- 长边 ≤1600 px、总像素 ≤1.2 MP；源图更小用原图；**不放大**。
- 等比缩放，固定插值（建议 `INTER_AREA`）；JPEG 质量 88；同一原图输出逐字节确定。
- 低于 0.35 MP 或长边 <800：记 `low_resolution` warning，仍可尝试。
- 依据：旧版 P0 的 1.6 MP 是“读音符”预算；recognition 只判分类/行结构，1.2 MP 起步，
  assessment 行序列准确率不足再升 1.6 MP，稳定可降到 0.8 MP。
- review 不输出缩略图以外的原图副本；原图只读。

## 5. Prompt

### 5.1 结构

- 稳定前缀：角色、P/V/S 定义、per-system RowKind 定义、输出 schema、一个最小示例、禁止项；
  当前 `recognition-classify-3`（schema `"3"`，要求 `systems`）。
- 可变后缀：图片尺寸、页码；有 `--class` 时直接跳过 AI，不把提示塞进 prompt。
- 版本放请求元数据 `prompt_version`，**不嵌进 prefix**；prefix sha256 由测试锁死。

### 5.2 输出 JSON

```json
{"class":"P","instrument":"bass","systems":[["staff","tab"],["staff","tab"]]}
```

- 只输出一个 JSON 对象；不要 markdown/解释。
- `class ∈ {P,V,S,Unknown}`；`instrument ∈ {bass,guitar,unknown}`；
  `systems` 是 per-system 行 kind 的数组：每个 system 是非空 `RowKind` 字符串数组（1..16 行），
  自上而下；页面可有不同行结构的不同 system。可空（`systems: []`）表示版面无法判断。
- 旧响应 `rows: ["staff","tab"]` 仍接受（单 pattern、≤8 行）；两者并存时优先非空 `systems`。
- **不要**输出坐标、弦数、逐行置信度、整体 confidence。
- 提示词中不得出现 truth、指标或旧读数。

## 6. 解析与校验

1. 严格 `json::parse`；禁止正则抠 JSON。
2. 必填 `class`；`instrument`/`systems`/`rows` 可缺省为 unknown/空；未知字段忽略。
3. 枚举合法；`rows` 只能由已知 `RowKind` 组成，长度 0..8（旧字段）；`systems` 每项 1..16 行，
   非数组/空数组/未知 kind → schema 错。总 system 数不设新阈值。
4. 顺序校验：不做几何重叠检查（没有框），只保留数组顺序；每 system 内相邻重复 kind 记 warning。
5. `class=Unknown` 不作为默认 P；CLI 要求 `--class` 或进入人工。
6. `string_count` 不由响应解析；只用 options hint，缺省 0。

## 7. 缓存与成本

- 缓存键 = `sha256(原图) + prompt_version + schema_version + model + string_count_hint + 缩略图版本 +
  suffix.md 内容 hash`（改 suffix 模板即 miss；P0-12）。
- `schema_version` 进缓存键：升版后旧缓存文件不再被查找（自然 miss）；即使被读到，文件内
  `schema_version` 非当前值也按 miss 拒读，不就地升级旧缓存。
- prompt 资产的 `versions.toml` 里 `schema_version` 必须等于代码常量（`kProfileSchemaVersion`），
  否则加载报 `E_CONFIG_ERROR`，不静默回落。
- 只缓存成功、校验通过且非 `Unknown` 的 profile；临时文件写完后原子改名；损坏当 miss；失败/`Unknown`
  不缓存；缓存命中不计费（P0-12）。
- **观察与有效计划分离**：缓存只存 raw observation（AI 的 class/instrument/systems|rows），
  在 public `recognize` 施加 `row_plan_hint` 之前落盘；缓存文件不含 CLI 行计划，缓存键也不含
  `row_plan_hint`/`rows_hint`。命中后仍先取观察，再由 public `recognize` 覆盖为 CLI 计划；
  缓存里的 AI rows 永不覆盖 CLI。CLI `--rows` 给出时，AI 行只作观察（可缓存），不进入有效计划。
- 每次真实请求计入调用数/成本；stub 不产生费用。

## 8. 日志、事件与审核

- 事件：`recognition.done`（每页一条，信封 `{"event","schema_version":1,"data"}`，见
  [event_schema_spec.md](event_schema_spec.md)）；`data` 含 page/class/rows/row_plan/provider/confidence/duration_ms，
  不含图片/key/完整 prompt。
- 日志：stderr；不打印完整 prompt/响应；只打长度/错误摘要。
- `--review`：
  `assessment/review/<class|single>/<song>/`（平铺目录，不建时间戳/stage 子目录）：
  `page_XXX.profile.json`（schema v3：class/乐器/弦数/rows/row_plan/confidence/provider/
  prompt_version；见 [profile.schema.json](../../schemas/recognition/profile.schema.json)）。
  **不输出图片、不写 annotations.json**；实际谱行/小节框由 skeleton 输出。
- 不写 review 时无任何标注图。

## 9. 测试与验收

- 单测：prompt 前缀稳定；schema 正例/缺字段/错误枚举/空 systems、旧 rows 兼容；`schema_version`
  只接受当前 `"3"`（旧 `"1"`/`"2"` 的 profile/缓存被拒、缓存键随版本变化、store 拒收旧版本）；
  class_hint 跳过；string_count_hint 透传；缓存（改 suffix 内容→miss、Unknown 不落盘、tmp 原子、
  损坏当 miss，P0-12）；RowPlan 校验、instrument 移调表、默认分轨与歧义；
  CLI hint 覆盖 stub AI、class_hint+CLI 跳过 AI、缓存观察不被 CLI 污染/键不变。
- 契约：stub 返回完整 profile；`--provider stub` 缺路径/非法 provider 退出 3；`--class` 不跳过
  provider 校验（P0-12）；无 key 回落；class=Unknown 行为；无坐标字段。
- 真图/回放：每类至少 1 fixture；记录 `class/instrument/systems|rows` 期望。
- 验收：
  - P/V/S 分类准确率（默认 1.0）；
  - **行序列准确率**（kind 顺序全对）默认 ≥0.95，不要求框 IoU；
  - stub 零网络；同输入两跑 profile 逐字段一致（时间除外）。

## 10. 开放问题

1. 如果将来确实需要行框，单独加“可选 grounding”任务/模型，不塞进本 schema。
2. 1.2 MP 起点需 assessment 校准；不行再升 1.6 MP。
3. 多页输入由 CLI 循环调用，本层不聚合。
4. 乐器只承诺 bass；guitar 只识别，不承诺后续读谱。
