#include "aiaomr/recognition/api.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "classify/cache.hpp"
#include "classify/client.hpp"
#include "classify/parse.hpp"
#include "classify/prompt/prompt.hpp"
#include "classify/thumbnail.hpp"
#include "evidence/dump.hpp"
#include "layout/fallback.hpp"
#include "layout/rows.hpp"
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
    profile.rows = parsed.rows;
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

}  // namespace

std::string_view input_class_name(InputClass cls) {
    switch (cls) {
        case InputClass::kP: return "P";
        case InputClass::kV: return "V";
        case InputClass::kS: return "S";
        case InputClass::kUnknown: return "Unknown";
    }
    return "Unknown";
}

std::string_view instrument_name(Instrument instrument) {
    switch (instrument) {
        case Instrument::kBass: return "bass";
        case Instrument::kGuitar: return "guitar";
        case Instrument::kUnknown: return "unknown";
    }
    return "unknown";
}

Result<ImageProfile> recognize(const common::Image& image, const RecognizeOptions& options) {
    std::vector<std::string> warnings;
    auto profile = internal::recognize_with_transport(image, options, internal::HttpTransport{},
                                                      &warnings);
    if (!profile) {
        return profile;
    }
    for (const std::string& warning : warnings) {
        internal::log_warning(warning);
    }
    // 行结构提示：AI 没给 rows（class-hint / 空 rows）时用调用方给的结构补。
    if (profile.value().rows.empty() && options.rows_hint.has_value()) {
        profile.value().rows = *options.rows_hint;
    }
    return profile;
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
    switch (profile.instrument) {
        case Instrument::kBass:
        case Instrument::kGuitar:
        case Instrument::kUnknown:
            break;
        default:
            return make_error(ErrorCode::kVlmSchema, "profile has an invalid instrument enum");
    }
    if (profile.string_count != 0 &&
        (profile.string_count < 4 || profile.string_count > 12)) {
        return make_error(ErrorCode::kInputError, "string_count must be 0 or 4..12");
    }
    if (profile.rows.size() > internal::kMaxRows) {
        return make_error(ErrorCode::kVlmSchema,
                          "rows must contain at most " + std::to_string(internal::kMaxRows) +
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

common::Result<void> dump(const ImageProfile& profile, int page,
                          const common::DumpOptions& options) {
    return internal::write_profile_review(profile, page, options);
}

}  // namespace aiaomr::recognition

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
        if (options.rows_hint.has_value()) {
            profile.rows = *options.rows_hint;
        } else {
            profile.rows.clear();
        }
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
            sink.push_back(warning_with_code("stub provider failed, fell back to P", parsed.error()));
            return fallback;
        }
        ImageProfile profile =
            profile_from_parsed(parsed.value(), options.string_count_hint.value_or(0),
                                kProviderStub, options.model, prompt.version,
                                prompt.schema_version);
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
            sink.push_back(warning_with_code("stub profile invalid, fell back to P", valid.error()));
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
        sink.push_back(warning_with_code("AI classification failed, fell back to P",
                                         parsed.error()));
        return fallback;
    }

    ImageProfile profile =
        profile_from_parsed(parsed.value(), options.string_count_hint.value_or(0),
                            kProviderDeepSeek, config.model, prompt.version,
                            prompt.schema_version);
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
        sink.push_back(warning_with_code("AI profile failed validation, fell back to P",
                                         valid.error()));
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

}  // namespace aiaomr::recognition::internal
