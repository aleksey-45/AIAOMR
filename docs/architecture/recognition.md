# recognition — 图像识别层设计

> 状态：Draft v0.2（2026-11-13）。上级架构见 [outline.md](outline.md) §1.2；
> 实现细节/API/prompt/key 见 [spec/recognition_spec.md](../spec/recognition_spec.md) 与
> [spec/prompt_spec.md](../spec/prompt_spec.md)。

## 0. 范围

- 输入：一张原始图片（`common::Image`）。
- 输出：`ImageProfile`——类别、乐器、行结构、弦数提示、系统置信度、模型/prompt 版本。
- AI **只判三样**：class、instrument、行 kind 顺序；不判坐标、弦数、音符、置信度。
- 非目标：裁片、净化、谱号/调号/拍号识别、音符/弦品识别、Guitar Pro 7 `.gp`/MusicXML 写出。

## 1. 数据契约

```cpp
enum class InputClass { P, V, S, Unknown };
enum class Instrument { Bass, Guitar, Unknown };
enum class RowKind { Staff, Tab, Number };

struct ImageProfile {
    InputClass cls;
    Instrument instrument;
    int string_count;             // 0=unknown；4..12；来自 --strings，不是 AI
    std::vector<RowKind> rows;    // 单个小节的垂直结构，自上而下；顺序即语义
    double confidence;            // 系统置信度：已知=1.0，Unknown=0
    std::string provider;
    std::string model;
    std::string prompt_version;
};
```

约定：

- `rows` 有序、可空；不要求坐标/框。
- `string_count` 不由模型填；缺省 0，由 skeleton 检测或 `--strings` 指定。
- `confidence` 是系统字段，不是模型自评；不要用模型 confidence 做自动判类依据。
- 低置信/判不出：`Unknown`，由 CLI 要求 `--class`，不静默猜。

## 2. 目录与文件

```
include/aiaomr/recognition/
  api.hpp                 # 唯一 public 头
src/recognition/
  api.cpp config.cpp recognize.hpp log.hpp  # 入口/配置/口径
  classify/
    prompt/{prompt.hpp,render.cpp,store.cpp}  # 稳定前缀 + 可变后缀
    parse.hpp/.cpp        # 严格 JSON -> ImageProfile；rows 校验
    client.hpp/.cpp       # VLM HTTP（libcurl）、provider 配置/请求构造；stub/replay
    transport_curl.cpp transport_stub.cpp     # 真实网络 / 离线回放
    cache.hpp/.cpp        # sha256 + 版本 -> 响应缓存
    thumbnail.hpp/.cpp    # 缩略图
  prompts/
    classify.md           # 稳定前缀正文
    suffix.md             # 可变后缀模板
    versions.toml         # prompt_id -> version + sha256
  evidence/
    dump.hpp/.cpp         # review 图：class/instrument/rows 文字标签；profile JSON（原 serialize）
```

测试（`src/recognition/tests/{unit,api,fixtures}`）：

```
src/recognition/tests/test_main.cpp
src/recognition/tests/unit/       # prompt、parse（含 rows 校验）、cache
src/recognition/tests/api/        # config、dump、serialize、class_hint
src/recognition/tests/fixtures/   # stub 响应 JSON（*.json、stub_dir/）
```

## 3. 框架与依赖

- C++20；`common`（`Image`、`Result<T>`、`Error`、`Sha256`）；
- libcurl + nlohmann/json；OpenCV 只用于缩略图/编码；
- 不依赖 skeleton/measure/writers；不把 OpenCV 类型放进 public API。
- 容器按 AGENTS §3.3；像素 buffer 用 `vector<uint8_t>`，`span` 只作调用期视图。

## 4. AI 输入与 Prompt

### 4.1 输入图

- 发送**降采样缩略图**：长边 ≤1600 px、总像素 ≤1.2 MP；不放大；源图更小用原图。
- 固定插值/JPEG 质量 88；同一原图缩略图确定。
- 一次只发一张图 + 一段文本；不把整页原图/整首谱发出去。

### 4.2 Prompt

- 稳定前缀：角色、P/V/S 定义、RowKind 定义、输出 JSON schema、一个最小示例、禁止项。
- 可变后缀：缩略图尺寸、可选 `--class`、语言/显示名；不含 truth/旧读数。
- 版本只进请求元数据；prefix sha256 由测试锁死。

### 4.3 响应 Schema

```json
{"class":"P","instrument":"bass","rows":["staff","tab"]}
```

- 只输出一个 JSON 对象；不要坐标、弦数、逐行置信度、整体 confidence。
- `class` 枚举、`instrument` 枚举、`rows` 为 kind 字符串数组（可空）。
- 未知字段忽略；必填 `class`；缺 `rows` 视为空。

## 5. 解析与校验

1. 严格 `json::parse`；禁止正则抠 JSON。
2. 枚举/范围校验；`rows` 只含已知 kind，长度 0..8。
3. 顺序校验：保留数组顺序；相邻重复 kind 记 warning。
4. `class=Unknown` 不作为默认 P；CLI 要求 `--class` 或人工。
5. `string_count` 不解析响应；只用 options hint。

## 6. 函数与 API

public：

```cpp
struct RecognizeOptions {
    std::optional<InputClass> class_hint;   // --class 时跳过 AI
    std::optional<int> string_count_hint;   // --strings；4..12
    std::optional<std::vector<RowKind>> rows_hint;  // --rows；AI 未给 rows 时用
    std::string provider{"deepseek"};       // deepseek | stub
    std::string model;
    int max_side_px{1600};
    int max_pixels{1'200'000};
    int min_side_px{800};
    int jpeg_quality{88};
    int timeout_ms{60'000};
    int max_retries{1};
    std::filesystem::path cache_dir;
    std::filesystem::path prompt_path;      // 测试可覆盖
    std::filesystem::path stub_path;        // provider=stub 的 fixture 目录或响应文件
};

Result<ImageProfile> recognize(const Image&, const RecognizeOptions&);
Result<void> validate_profile(const ImageProfile&);
void dump(const ImageProfile&, int page, const DumpOptions&);
```

内部：

```cpp
Result<std::string> build_prompt(const RecognizeOptions&);
Result<ImageProfile> parse_response(std::string_view json);
Result<ImageProfile> classify_with_ai(const Image&, const RecognizeOptions&);
ImageProfile fallback_profile(const Image&, const RecognizeOptions&);
Result<void> check_rows(const std::vector<RowKind>&);
std::string cache_key(const Image&, const RecognizeOptions&);
```

行为：

- `class_hint` 有值：跳过 AI，返回 `{cls=*hint, rows=rows_hint 或空, confidence=1.0}` + warning；
- `string_count_hint` 有值：写入 profile；与 AI 无关；
- AI 成功：返回 profile；缓存命中直接返回；
- AI 不可用/超时/schema 错：返回 `fallback_profile`（`P`，rows 空，confidence 0）+ warning；
- `Unknown`：要求人工 `--class`，不进入自动流程；
- CLI 默认 `--provider deepseek`；无 `DEEPSEEK_API_KEY` 时客户端返回错误，按“AI 不可用”回落 `P` +
  warning；
- `provider=stub` 必须提供 `stub_path`：文件=直接回放该响应；目录=先找 `<图像指纹前 16 位>.json`、
  再找 `default.json`。缺路径/路径不存在由 CLI 在参数期拒绝（退出码 3）；`--class` 不跳过
  provider/stub 校验，不再静默回落 `P`（P0-12）。
- 所有路径写入 `provider/model/prompt_version`。

## 7. 失败、缓存与成本

- 错误码：`E_IMAGE_INVALID`、`E_VLM_UNAVAILABLE`、`E_VLM_SCHEMA`、`E_LOW_CONFIDENCE`（warning）。
- 重试：网络/5xx/429 最多 1 次；401/403/schema 错不重试。
- 缓存键 = `sha256(原图) + prompt_version + schema_version + model + string_count_hint + 缩略图版本 +
  suffix.md 内容 hash`；只缓存成功且非 `Unknown`；损坏当 miss；失败/`Unknown` 不缓存；缓存先写
  临时文件再原子改名（P0-12）。
- `--provider stub` 只读 `--stub-path`（或 config `[recognition] stub_path`）指定的文件/回放目录，
  禁止网络；缺路径是参数错误（3），不回落 `P`。
- 每次真实调用计入成本账本；recognition 不自行打印成本。

## 8. 测试

- 单测：prompt 前缀稳定；schema 正例/缺字段/错误枚举/空 rows；缓存命中。
- API 契约：stub 返回完整 profile；`--provider stub` 缺路径/非法 provider 退出 3；`--class` 不跳过
  provider 校验；class_hint 跳过；string_count_hint 透传；Unknown 行为。
- 缓存：改 `suffix.md` 内容→miss；`Unknown` 不落盘；临时文件写完后原子改名；损坏/旧 schema 当
  miss（P0-12）。
- 真图/回放：每类至少 1 fixture；记录 `class/instrument/rows` 期望。
- review：`dump` 只输出 `page_XXX.profile.json`（class/乐器/行序列等），不输出图片、不画行框。
- 验收：P/V/S 分类准确率；行序列准确率（kind 顺序全对）≥0.95；stub 零网络。

## 9. 边界与不变量

- 不输出坐标/音符/弦品/时值/谱号/调号/拍号；这些属于 skeleton/measure。
- 不写 IR/`.gp`/MusicXML；不直接调用 writers。
- 不把 Unknown 解释成 P。
- 不为凑行结构改检测结果；行序列只作提示，skeleton 仍按图定位。
- 不把模型自评 confidence 当唯一依据；系统 confidence 只用于报告/人工门控。

## 10. 开放问题

1. 若将来需要行框，单独加可选 grounding，不塞进本 schema。
2. 1.2 MP 起点需 assessment 校准；不够再升 1.6 MP。
3. 多页输入由 CLI 循环调用，本层不聚合。
4. 乐器只承诺 bass；guitar 只识别，不承诺后续读谱。
