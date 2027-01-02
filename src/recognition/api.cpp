#include "aiaomr/recognition/api.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "classify/cache.hpp"
#include "classify/client.hpp"
#include "classify/parse.hpp"
#include "classify/prompt/prompt.hpp"
#include "classify/thumbnail.hpp"
#include "log.hpp"
#include "recognize.hpp"

namespace aiaomr::recognition {
namespace {

using common::ErrorCode;
using common::make_error;

constexpr const char* kProviderClassHint = "class-hint";
constexpr const char* kProviderStub = "stub";
constexpr const char* kProviderDeepSeek = "deepseek";

ImageProfile profile_from_parsed(const internal::ParsedResponse& parsed, int string_count,
                                 std::string provider, std::string model,
                                 std::string prompt_version, std::string schema_version) {
    ImageProfile profile;
    profile.cls = parsed.cls;
    profile.instrument = parsed.instrument;
    profile.string_count = string_count;
    if (parsed.systems.empty()) {
        // 旧响应只有 flat rows：兼容为一个未绑定 pattern（keep/unknown/无显式目标）。
        profile.rows = parsed.rows;
        profile.row_plan = common::row_plan_from_kinds(parsed.rows);
    } else {
        // per-system rows：每个 system 一个未绑定 pattern；旧 rows 取首 pattern 投影。
        for (const std::vector<RowKind>& system : parsed.systems) {
            common::SystemRowPattern pattern;
            for (const RowKind kind : system) {
                common::RowSpec row;
                row.kind = kind;
                pattern.rows.push_back(std::move(row));
            }
            profile.row_plan.patterns.push_back(std::move(pattern));
        }
        profile.rows = common::legacy_rows(profile.row_plan);
    }
    profile.confidence = parsed.cls == InputClass::kUnknown ? 0.0 : 1.0;
    profile.provider = std::move(provider);
    profile.model = std::move(model);
    profile.prompt_version = std::move(prompt_version);
    profile.schema_version = std::move(schema_version);
    return profile;
}

std::string warning_with_code(std::string_view prefix, const common::Error& error) {
    return std::string(prefix) + " (" + std::string(common::error_code_name(error.code)) +
           "): " + error.message;
}

bool class_hint_is_unknown(const RecognizeOptions& options) {
    return options.class_hint.has_value() && *options.class_hint == InputClass::kUnknown;
}

// AI 不可用/超时/schema 错时的保守回落 profile：class=P、rows 空、confidence=0。
ImageProfile fallback_profile(const RecognizeOptions& options) {
    ImageProfile profile;
    profile.cls = InputClass::kP;
    profile.instrument = Instrument::kUnknown;
    profile.string_count = options.string_count_hint.value_or(0);
    profile.rows.clear();
    profile.confidence = 0.0;
    profile.provider = "fallback";
    profile.schema_version = std::string(kProfileSchemaVersion);
    return profile;
}

// recognition 没有坐标可画，review 只输出 profile JSON，不生成标注图片。
std::string format_page_number(int page) {
    char buffer[16] = {};
    std::snprintf(buffer, sizeof(buffer), "%03d", page + 1);
    return buffer;
}

// recognition 审核输出：只写 page_XXX.profile.json（class/乐器/弦数/行序列/confidence/provider），
// 不输出图片、不写 annotations.json。规范见 docs/spec/recognition_spec.md §8。
common::Result<void> write_profile_review(const ImageProfile& profile, int page,
                                          const common::DumpOptions& options) {
    if (options.dir.empty() || !options.json) {
        return {};
    }
    const std::filesystem::path path =
        options.dir / ("page_" + format_page_number(page) + ".profile.json");
    return common::write_json_file(path, to_json(profile));
}

} // namespace

std::string_view input_class_name(InputClass cls) {
    switch (cls) {
    case InputClass::kP:
        return "P";
    case InputClass::kV:
        return "V";
    case InputClass::kS:
        return "S";
    case InputClass::kUnknown:
        return "Unknown";
    }
    return "Unknown";
}

Result<ImageProfile> recognize(const common::Image& image, const RecognizeOptions& options) {
    std::vector<std::string> warnings;
    auto profile =
        internal::recognize_with_transport(image, options, internal::HttpTransport{}, &warnings);
    if (!profile) {
        return profile;
    }
    for (const std::string& warning : warnings) {
        internal::log_warning(warning);
    }
    ImageProfile effective = profile.take();
    // CLI 有效计划无条件覆盖 recognition 观察（不合并、不补齐）；旧 rows_hint 仅在观察为空时填。
    // 缓存只存观察（在 internal 完成），所以 CLI 计划永不固化进缓存，缓存键也不含它。
    if (options.row_plan_hint.has_value()) {
        effective.row_plan = *options.row_plan_hint;
        effective.rows = common::legacy_rows(effective.row_plan);
    } else if (effective.rows.empty() && options.rows_hint.has_value()) {
        effective.row_plan = common::row_plan_from_kinds(*options.rows_hint);
        effective.rows = *options.rows_hint;
    }
    if (auto valid = validate_profile(effective); !valid) {
        return valid.error();
    }
    return effective;
}

Result<void> validate_profile(const ImageProfile& profile) {
    switch (profile.cls) {
    case InputClass::kP:
    case InputClass::kV:
    case InputClass::kS:
    case InputClass::kUnknown:
        break;
    default:
        return make_error(ErrorCode::kVlmSchema, "profile has an invalid class enum");
    }
    if (profile.string_count != 0 && (profile.string_count < 4 || profile.string_count > 12)) {
        return make_error(ErrorCode::kInputError, "string_count must be 0 or 4..12");
    }
    if (profile.rows.size() > common::kMaxRowsPerSystem) {
        return make_error(ErrorCode::kVlmSchema, "rows must contain at most " +
                                                     std::to_string(common::kMaxRowsPerSystem) +
                                                     " entries");
    }
    for (const RowKind kind : profile.rows) {
        switch (kind) {
        case RowKind::kStaff:
        case RowKind::kTab:
        case RowKind::kNumber:
            break;
        default:
            return make_error(ErrorCode::kVlmSchema, "profile has an invalid row kind enum");
        }
    }
    if (auto valid_plan = common::validate_row_plan(profile.row_plan); !valid_plan) {
        return make_error(ErrorCode::kVlmSchema,
                          "profile row_plan invalid: " + valid_plan.error().message);
    }
    if (profile.rows != common::legacy_rows(profile.row_plan)) {
        return make_error(ErrorCode::kVlmSchema,
                          "profile rows must equal the legacy projection of row_plan");
    }
    if (!(profile.confidence >= 0.0 && profile.confidence <= 1.0)) {
        return make_error(ErrorCode::kInputError, "confidence must be within [0, 1]");
    }
    if (profile.schema_version != std::string(kProfileSchemaVersion)) {
        return make_error(ErrorCode::kVlmSchema, "schema_version must be \"" +
                                                     std::string(kProfileSchemaVersion) +
                                                     "\" (got \"" + profile.schema_version + "\")");
    }
    return Result<void>{};
}

common::Json to_json(const ImageProfile& profile) {
    common::Json rows = common::Json::array();
    for (const RowKind row : profile.rows) {
        rows.push_back(std::string(row_kind_name(row)));
    }
    common::Json json;
    json["class"] = std::string(input_class_name(profile.cls));
    json["instrument"] = std::string(instrument_name(profile.instrument));
    json["string_count"] = profile.string_count;
    json["rows"] = std::move(rows);
    json["row_plan"] = common::row_plan_to_json(profile.row_plan);
    json["confidence"] = profile.confidence;
    json["provider"] = profile.provider;
    json["model"] = profile.model;
    json["prompt_version"] = profile.prompt_version;
    json["schema_version"] = profile.schema_version;
    return json;
}

common::Result<void> dump(const ImageProfile& profile, int page,
                          const common::DumpOptions& options) {
    return write_profile_review(profile, page, options);
}

} // namespace aiaomr::recognition

namespace aiaomr::recognition::internal {

Result<ImageProfile> recognize_with_transport(const common::Image& image,
                                              const RecognizeOptions& options,
                                              const HttpTransport& transport,
                                              std::vector<std::string>* warnings) {
    std::vector<std::string> collected;
    std::vector<std::string>& sink = warnings != nullptr ? *warnings : collected;

    if (auto valid = common::validate_image(image); !valid) {
        return valid.error();
    }

    // --class：直接跳过 AI；不加载 prompt、不联网。
    if (options.class_hint.has_value()) {
        ImageProfile profile;
        profile.cls = *options.class_hint;
        profile.instrument = Instrument::kUnknown;
        profile.string_count = options.string_count_hint.value_or(0);
        // rows/CLI 计划由 public recognize 在观察完成后统一施加（缓存/观察不含它们）。
        profile.confidence = profile.cls == InputClass::kUnknown ? 0.0 : 1.0;
        profile.provider = kProviderClassHint;
        profile.schema_version = std::string(kProfileSchemaVersion);
        sink.push_back("class hint provided; AI classification skipped");
        if (class_hint_is_unknown(options)) {
            sink.push_back("class hint is Unknown; automatic pipeline needs P|V|S");
        }
        if (auto valid = validate_profile(profile); !valid) {
            return valid.error();
        }
        return profile;
    }

    auto assets = load_prompt_assets(options);
    if (!assets) {
        return assets.error();
    }
    const PromptAssets& prompt = assets.value();

    if (options.provider == kProviderStub) {
        auto parsed = load_stub_response(image, options.stub_path);
        if (!parsed) {
            ImageProfile fallback = fallback_profile(options);
            fallback.model = options.model;
            fallback.prompt_version = prompt.version;
            fallback.schema_version = prompt.schema_version;
            sink.push_back(
                warning_with_code("stub provider failed, fell back to P", parsed.error()));
            return fallback;
        }
        ImageProfile profile = profile_from_parsed(
            parsed.value(), options.string_count_hint.value_or(0), kProviderStub, options.model,
            prompt.version, prompt.schema_version);
        for (const std::string& warning : parsed.value().warnings) {
            sink.push_back(warning);
        }
        if (profile.cls == InputClass::kUnknown) {
            sink.push_back(
                "provider returned class Unknown; pass --class P|V|S for automatic flow");
        }
        if (auto valid = validate_profile(profile); !valid) {
            ImageProfile fallback = fallback_profile(options);
            fallback.model = options.model;
            fallback.prompt_version = prompt.version;
            fallback.schema_version = prompt.schema_version;
            sink.push_back(
                warning_with_code("stub profile invalid, fell back to P", valid.error()));
            return fallback;
        }
        return profile;
    }

    if (options.provider != kProviderDeepSeek) {
        return common::make_error(ErrorCode::kInputError,
                                  "unknown recognition provider: " + options.provider +
                                      " (expected deepseek|stub)");
    }

    const DeepSeekConfig config = resolve_deepseek_config(options);
    const std::string cache_key = compute_cache_key(image, prompt, options, config.model);
    if (!options.cache_dir.empty()) {
        auto cached = load_cached_profile(options.cache_dir, cache_key);
        if (cached && cached.value().has_value()) {
            return cached.value().value();
        }
    }

    const bool low_resolution =
        std::max(image.width, image.height) < std::max(1, options.min_side_px) ||
        static_cast<long long>(image.width) * image.height < kLowResolutionPixels;
    if (low_resolution) {
        sink.push_back("low_resolution image; classification may be unreliable");
    }

    auto parsed = request_classification_with_config(image, options, prompt, config, transport);
    if (!parsed) {
        ImageProfile fallback = fallback_profile(options);
        fallback.model = config.model;
        fallback.prompt_version = prompt.version;
        fallback.schema_version = prompt.schema_version;
        sink.push_back(
            warning_with_code("AI classification failed, fell back to P", parsed.error()));
        return fallback;
    }

    ImageProfile profile =
        profile_from_parsed(parsed.value(), options.string_count_hint.value_or(0),
                            kProviderDeepSeek, config.model, prompt.version, prompt.schema_version);
    for (const std::string& warning : parsed.value().warnings) {
        sink.push_back(warning);
    }
    if (profile.cls == InputClass::kUnknown) {
        sink.push_back("provider returned class Unknown; pass --class P|V|S for automatic flow");
    }
    if (auto valid = validate_profile(profile); !valid) {
        ImageProfile fallback = fallback_profile(options);
        fallback.model = config.model;
        fallback.prompt_version = prompt.version;
        fallback.schema_version = prompt.schema_version;
        sink.push_back(
            warning_with_code("AI profile failed validation, fell back to P", valid.error()));
        return fallback;
    }
    // Unknown 是待人工确认状态，不算成功结果：不写缓存，避免后续被当成真分类命中。
    if (!options.cache_dir.empty() && profile.cls != InputClass::kUnknown) {
        auto stored = store_cached_profile(options.cache_dir, cache_key, profile);
        if (!stored) {
            sink.push_back("cache store skipped: " + stored.error().message);
        }
    }
    return profile;
}

} // namespace aiaomr::recognition::internal
