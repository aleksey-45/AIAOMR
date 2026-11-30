#pragma once

// recognition 层公共 API：图片到 ImageProfile 的类别/乐器/行结构判定。
// AI 只填 class/instrument/rows；坐标、弦数、置信度由系统字段给出。
// 规范见 docs/spec/recognition_spec.md。

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "aiaomr/common/api.hpp"

namespace aiaomr::recognition {

using common::Result;

// ImageProfile 中间 JSON 的 schema 版本；字段删除/改名/语义变化必须 +1。
// 当前 "2"：相对 "1" 删除了 min_tab_band_px。旧版本输入一律拒绝，不做就地升级。
inline constexpr std::string_view kProfileSchemaVersion = "2";

enum class InputClass { kP, kV, kS, kUnknown };
enum class Instrument { kBass, kGuitar, kUnknown };

// 行类型来自 common（recognition 只声明顺序，purify/skeleton 共用同一套枚举）。
using common::RowKind;

std::string_view input_class_name(InputClass cls);
std::string_view instrument_name(Instrument instrument);
using common::row_kind_name;

struct ImageProfile {
    InputClass cls{InputClass::kUnknown};
    Instrument instrument{Instrument::kUnknown};
    int string_count{0};             // 0=未知；4..12；来自 --strings，不由 AI 填
    std::vector<RowKind> rows;       // 单个小节的垂直结构；可为空；顺序即自上而下
    double confidence{0.0};          // 系统字段：已知类=1.0，Unknown/回落=0
    std::string provider;            // stub | deepseek | class-hint | fallback
    std::string model;
    std::string prompt_version;
    std::string schema_version{std::string(kProfileSchemaVersion)};
};

struct RecognizeOptions {
    std::optional<InputClass> class_hint;     // 有值时不调 AI
    std::optional<int> string_count_hint;     // 4..12
    std::optional<std::vector<RowKind>> rows_hint;  // 已知版面行结构；AI 未给 rows 时用它填
    std::string provider{"deepseek"};         // deepseek | stub
    std::string model;
    std::filesystem::path prompt_path;        // 空=内置 prompts 目录
    std::filesystem::path stub_path;          // provider=stub 的 fixture 目录或响应文件
    std::filesystem::path cache_dir;          // 空=不落缓存
    int max_side_px{1600};
    int max_pixels{1200000};
    int min_side_px{800};
    int jpeg_quality{88};
    int timeout_ms{60000};
    int max_retries{1};
    bool operator==(const RecognizeOptions&) const = default;
};

Result<ImageProfile> recognize(const common::Image& image, const RecognizeOptions& options);

Result<void> validate_profile(const ImageProfile& profile);

// 从合并后的 config JSON 读取本层参数（缺键/坏类型回退默认值）。
Result<RecognizeOptions> load_options(const common::Json& config);

// 结果序列化：dump 与 CLI 事件共用，字段见 docs/spec/recognition_spec.md §8。
common::Json to_json(const ImageProfile& profile);

// 只写 page_XXX.profile.json（不输出图片/annotations）；page 从 0 开始。
common::Result<void> dump(const ImageProfile& profile, int page, const common::DumpOptions& options);

}  // namespace aiaomr::recognition
