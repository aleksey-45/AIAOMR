#include "cache.hpp"

#include <fstream>
#include <string>
#include <utility>

#include "aiaomr/common/api.hpp"
#include "parse.hpp"
#include "thumbnail.hpp"

namespace aiaomr::recognition::internal {
namespace {

using common::ErrorCode;
using common::Json;
using common::make_error;

constexpr const char* kCacheSuffix = ".json";

void append_uint32(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>(value & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 24) & 0xFF));
}

std::filesystem::path cache_file(const std::filesystem::path& cache_dir, const std::string& key) {
    return cache_dir / (key + kCacheSuffix);
}

}  // namespace

std::string image_fingerprint(const common::Image& image) {
    std::vector<uint8_t> material;
    material.reserve(12 + image.pixels.size());
    append_uint32(material, static_cast<uint32_t>(image.width));
    append_uint32(material, static_cast<uint32_t>(image.height));
    append_uint32(material, static_cast<uint32_t>(image.channels));
    material.insert(material.end(), image.pixels.begin(), image.pixels.end());
    return common::sha256_hex(std::span<const uint8_t>(material.data(), material.size()));
}

std::string compute_cache_key(const common::Image& image, const PromptAssets& assets,
                              const RecognizeOptions& options, const std::string& model) {
    std::string material;
    material.reserve(256);
    material.append(image_fingerprint(image));
    material.push_back('\n');
    material.append(assets.version);
    material.push_back('\n');
    material.append(assets.schema_version);
    material.push_back('\n');
    material.append(model);
    material.push_back('\n');
    material.append(std::to_string(options.string_count_hint.value_or(0)));
    material.push_back('\n');
    material.append(thumbnail_version(options));
    return common::sha256_hex(material);
}

Json profile_to_json(const ImageProfile& profile) {
    Json rows = Json::array();
    for (const RowKind row : profile.rows) {
        rows.push_back(std::string(row_kind_name(row)));
    }
    Json json;
    json["schema_version"] = profile.schema_version;
    json["class"] = std::string(input_class_name(profile.cls));
    json["instrument"] = std::string(instrument_name(profile.instrument));
    json["string_count"] = profile.string_count;
    json["rows"] = std::move(rows);
    json["confidence"] = profile.confidence;
    json["provider"] = profile.provider;
    json["model"] = profile.model;
    json["prompt_version"] = profile.prompt_version;
    return json;
}

Result<ImageProfile> profile_from_json(const Json& json) {
    if (!json.is_object()) {
        return make_error(ErrorCode::kVlmSchema, "cached profile is not a JSON object");
    }
    const auto required_string = [&json](const char* key) -> Result<std::string> {
        if (!json.contains(key) || !json[key].is_string()) {
            return make_error(ErrorCode::kVlmSchema,
                              std::string("cached profile missing string field: ") + key);
        }
        return json[key].get<std::string>();
    };
    auto cls_name = required_string("class");
    if (!cls_name) {
        return cls_name.error();
    }
    auto instrument_name_value = required_string("instrument");
    if (!instrument_name_value) {
        return instrument_name_value.error();
    }
    auto schema_version = required_string("schema_version");
    if (!schema_version) {
        return schema_version.error();
    }
    auto provider = required_string("provider");
    if (!provider) {
        return provider.error();
    }

    const auto cls = parse_input_class(cls_name.value());
    if (!cls.has_value()) {
        return make_error(ErrorCode::kVlmSchema, "cached profile has unknown class");
    }
    const auto instrument = parse_instrument(instrument_name_value.value());
    if (!instrument.has_value()) {
        return make_error(ErrorCode::kVlmSchema, "cached profile has unknown instrument");
    }
    if (!json.contains("string_count") || !json["string_count"].is_number_integer()) {
        return make_error(ErrorCode::kVlmSchema, "cached profile missing integer string_count");
    }
    if (!json.contains("confidence") || !json["confidence"].is_number()) {
        return make_error(ErrorCode::kVlmSchema, "cached profile missing numeric confidence");
    }
    if (!json.contains("rows") || !json["rows"].is_array()) {
        return make_error(ErrorCode::kVlmSchema, "cached profile missing rows array");
    }

    ImageProfile profile;
    profile.cls = *cls;
    profile.instrument = *instrument;
    profile.string_count = json["string_count"].get<int>();
    profile.confidence = json["confidence"].get<double>();
    profile.provider = provider.take();
    profile.schema_version = schema_version.take();
    if (json.contains("model") && json["model"].is_string()) {
        profile.model = json["model"].get<std::string>();
    }
    if (json.contains("prompt_version") && json["prompt_version"].is_string()) {
        profile.prompt_version = json["prompt_version"].get<std::string>();
    }
    profile.rows.reserve(json["rows"].size());
    for (const Json& entry : json["rows"]) {
        if (!entry.is_string()) {
            return make_error(ErrorCode::kVlmSchema, "cached profile rows must be strings");
        }
        const auto kind = parse_row_kind(entry.get<std::string>());
        if (!kind.has_value()) {
            return make_error(ErrorCode::kVlmSchema, "cached profile has unknown row kind");
        }
        profile.rows.push_back(*kind);
    }
    if (auto valid = validate_profile(profile); !valid) {
        return make_error(ErrorCode::kVlmSchema,
                          "cached profile failed validation: " + valid.error().message);
    }
    return profile;
}

Result<std::optional<ImageProfile>> load_cached_profile(const std::filesystem::path& cache_dir,
                                                        const std::string& key) {
    if (cache_dir.empty() || key.empty()) {
        return std::optional<ImageProfile>{};
    }
    const std::filesystem::path file = cache_file(cache_dir, key);
    std::error_code fs_error;
    if (!std::filesystem::is_regular_file(file, fs_error)) {
        return std::optional<ImageProfile>{};
    }
    auto parsed = common::parse_json_file(file);
    if (!parsed) {
        return std::optional<ImageProfile>{};  // 损坏当 miss
    }
    auto profile = profile_from_json(parsed.value());
    if (!profile) {
        return std::optional<ImageProfile>{};  // 损坏/旧 schema 当 miss
    }
    return std::optional<ImageProfile>{profile.take()};
}

Result<void> store_cached_profile(const std::filesystem::path& cache_dir, const std::string& key,
                                  const ImageProfile& profile) {
    if (cache_dir.empty() || key.empty()) {
        return Result<void>{};
    }
    if (auto valid = validate_profile(profile); !valid) {
        return valid;
    }
    std::error_code fs_error;
    std::filesystem::create_directories(cache_dir, fs_error);
    if (fs_error) {
        return make_error(ErrorCode::kToolError,
                          "cannot create cache dir: " + cache_dir.string());
    }
    const Json json = profile_to_json(profile);
    const std::string text = common::write_json_string(json, false) + "\n";
    const std::filesystem::path file = cache_file(cache_dir, key);
    const std::filesystem::path temp = cache_file(cache_dir, key + ".tmp");
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) {
            return make_error(ErrorCode::kToolError, "cannot write cache file: " + temp.string());
        }
        out << text;
        if (!out) {
            return make_error(ErrorCode::kToolError, "cache write failed: " + temp.string());
        }
    }
    std::filesystem::remove(file, fs_error);
    std::filesystem::rename(temp, file, fs_error);
    if (fs_error) {
        std::filesystem::remove(temp, fs_error);
        return make_error(ErrorCode::kToolError, "cannot finalize cache file: " + file.string());
    }
    return Result<void>{};
}

}  // namespace aiaomr::recognition::internal
