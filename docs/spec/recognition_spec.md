# recognition 实现规范（recognition spec）

> 状态：Draft v0.2（2026-11-13）。上级设计见 [architecture/recognition.md](../architecture/recognition.md)；
> 审核图见 [architecture/manual_review.md](../archive/architecture/manual_review.md) 与
> [manual_review_spec.md](manual_review_spec.md)；prompt 正文/版本规则见 [prompt_spec.md](prompt_spec.md)；
> 实现任务见 [plan/recognition_plan.md](../archive/plan/recognition_plan.md)。

## 0. 范围与 AI 边界

- 输入：一张已解码图片（`common::Image`，RGB 8-bit）。
- 输出：`ImageProfile`：class、乐器、行结构（有序 kind 列表）、弦数提示、系统置信度、版本。
- **AI 只填三样**：`class`、`instrument`、`rows`（有序的 kind 字符串）。
- AI **不填**：像素坐标/框、逐行置信度、弦数、音符、整体自评置信度、IR。
- 弦数由 `--strings` 或下游 skeleton 检测；本层只透传，不要求模型数弦。
- 非目标：多页聚合、UI 去除、谱线/小节检测、模型训练。

依据：VLM 擅长“这是什么/大概有哪几行”，不擅长精确框、数弦、稳定自评置信度；
把这三样压给模型会降低可靠性，也难验收。

## 1. 数据契约

```cpp
enum class InputClass { P, V, S, Unknown };
enum class Instrument { Bass, Guitar, Unknown };
enum class RowKind { Staff, Tab, Number };

struct ImageProfile {
    InputClass cls;
    Instrument instrument;
    int string_count;              // 0=unknown；4..12；来自 --strings，不是 AI
    std::vector<RowKind> rows;     // 单个小节的垂直结构，自上而下；顺序即语义
    double confidence;             // 系统置信度：已知 class=1.0，Unknown=0
    std::string provider;
    std::string model;
    std::string prompt_version;
    std::string schema_version;    // 当前 "2"（v1→v2 删除 min_tab_band_px）
};
```

约束：

- `rows` 是**单个小节的垂直结构**：只区分 staff / tab / number 三类，自上而下有序，不要求坐标；允许为空（版面无法判断）。
- TAB 的弦数是 tab 行**内部属性**（`string_count`），不是行类型。
- `rows` 相邻重复只记 warning，不自动去重。
- `string_count` 允许 0 或 4..12；0 表示未知，不是“4 弦”。
- `confidence` 不由 AI 提供；用于报告/门控提示，不用于自动猜类。
- 页面尺度不再由 recognition 估计：旧的 `min_tab_band_px` 行投影已删除，P 的归一化尺度在
  purify 页内实测（见 purify_spec §7.8.2）。
- `schema_version` 当前为 `"2"`。v1→v2 删除了 `min_tab_band_px`，属破坏性变更：旧 `"1"` 输入
  **一律拒绝**（profile 校验失败、旧缓存当 miss、旧 prompt 资产加载报 `E_CONFIG_ERROR`），
  不做就地升级。理由：删字段后旧产物的消费语义不再有保证，静默改写版本号会掩盖未同步的
  prompt/缓存/下游读取方；这也符合“不静默失败”的约定。
- `Unknown` 只表示判不出；不能当 P 用。

## 2. API

```cpp
struct RecognizeOptions {
    std::optional<InputClass> class_hint;   // --class 时跳过 AI
    std::optional<int> string_count_hint;   // --strings；4..12
    std::optional<std::vector<RowKind>> rows_hint;  // --rows；AI 未给 rows 时用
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
- `validate_profile` 校验字段与 `schema_version`；非当前版本返回 `E_VLM_SCHEMA`（不升级）。
- `class_hint` 有值：不调用 AI，返回 `{cls=*hint, rows=rows_hint 或空, confidence=1.0}` 并记 warning。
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

- 稳定前缀：角色、P/V/S 定义、RowKind 定义、输出 schema、一个最小示例、禁止项。
- 可变后缀：图片尺寸、页码；有 `--class` 时直接跳过 AI，不把提示塞进 prompt。
- 版本放请求元数据 `prompt_version`，**不嵌进 prefix**；prefix sha256 由测试锁死。

### 5.2 输出 JSON

```json
{"class":"P","instrument":"bass","rows":["staff","tab"]}
```

- 只输出一个 JSON 对象；不要 markdown/解释。
- `class ∈ {P,V,S,Unknown}`；`instrument ∈ {bass,guitar,unknown}`；
  `rows` 是 `RowKind` 字符串数组（可空）。
- **不要**输出坐标、弦数、逐行置信度、整体 confidence。
- 提示词中不得出现 truth、指标或旧读数。

## 6. 解析与校验

1. 严格 `json::parse`；禁止正则抠 JSON。
2. 必填 `class`；`instrument`/`rows` 可缺省为 unknown/空；未知字段忽略。
3. 枚举合法；`rows` 只能由已知 `RowKind` 组成，长度 0..8。
4. 顺序校验：不做几何重叠检查（没有框），只保留数组顺序；重复相邻 kind 记 warning。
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
- 每次真实请求计入调用数/成本；stub 不产生费用。

## 8. 日志、事件与审核

- 事件：`recognition.done`（每页一条，信封 `{"event","schema_version":1,"data"}`，见
  [event_schema_spec.md](event_schema_spec.md)）；`data` 含 page/class/rows/provider/confidence/duration_ms，
  不含图片/key/完整 prompt。
- 日志：stderr；不打印完整 prompt/响应；只打长度/错误摘要。
- `--review`：
  `assessment/review/<class|single>/<song>/`（平铺目录，不建时间戳/stage 子目录）：
  `page_XXX.profile.json`（class/乐器/弦数/行序列/confidence/provider/prompt_version）。
  **不输出图片、不写 annotations.json**；实际谱行/小节框由 skeleton 输出。
- 不写 review 时无任何标注图。

## 9. 测试与验收

- 单测：prompt 前缀稳定；schema 正例/缺字段/错误枚举/空 rows；`schema_version` 只接受当前值
  （旧 `"1"` 的 profile/缓存被拒、缓存键随版本变化、store 拒收旧版本）；class_hint 跳过；
  string_count_hint 透传；缓存（改 suffix 内容→miss、Unknown 不落盘、tmp 原子、损坏当 miss，P0-12）。
- 契约：stub 返回完整 profile；`--provider stub` 缺路径/非法 provider 退出 3；`--class` 不跳过
  provider 校验（P0-12）；无 key 回落；class=Unknown 行为；无坐标字段。
- 真图/回放：每类至少 1 fixture；记录 `class/instrument/rows` 期望。
- 验收：
  - P/V/S 分类准确率（默认 1.0）；
  - **行序列准确率**（kind 顺序全对）默认 ≥0.95，不要求框 IoU；
  - stub 零网络；同输入两跑 profile 逐字段一致（时间除外）。

## 10. 开放问题

1. 如果将来确实需要行框，单独加“可选 grounding”任务/模型，不塞进本 schema。
2. 1.2 MP 起点需 assessment 校准；不行再升 1.6 MP。
3. 多页输入由 CLI 循环调用，本层不聚合。
4. 乐器只承诺 bass；guitar 只识别，不承诺后续读谱。
