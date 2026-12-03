#include "prompt.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>

#include "aiaomr/common/api.hpp"
#include "../../log.hpp"

namespace aiaomr::recognition::internal {
namespace {

using common::ErrorCode;
using common::make_error;

constexpr std::string_view kClassifyFile = "classify.md";
constexpr std::string_view kSuffixFile = "suffix.md";
constexpr std::string_view kVersionsFile = "versions.toml";

Result<std::string> read_text_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return make_error(ErrorCode::kConfigError, "cannot read prompt file: " + path.string());
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

std::string lower_ascii(std::string_view text) {
    std::string lowered(text);
    std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return lowered;
}

}  // namespace

std::string sha256_hex_of_text(std::string_view text) { return common::sha256_hex(text); }

std::filesystem::path default_prompts_dir() {
    static constexpr std::array<const char*, 6> kCandidates = {
        "src/recognition/prompts",
        "../src/recognition/prompts",
        "../../src/recognition/prompts",
        "../../../src/recognition/prompts",
        "../../../../src/recognition/prompts",
        "prompts",
    };
    for (const char* candidate : kCandidates) {
        std::error_code error;
        if (std::filesystem::is_regular_file(
                std::filesystem::path(candidate) / kClassifyFile, error)) {
            return std::filesystem::path(candidate);
        }
    }
    return std::filesystem::path(kCandidates.front());
}

Result<PromptAssets> load_prompt_assets(const std::filesystem::path& prompts_dir) {
    auto prefix = read_text_file(prompts_dir / kClassifyFile);
    if (!prefix) {
        return prefix.error();
    }
    auto suffix = read_text_file(prompts_dir / kSuffixFile);
    if (!suffix) {
        return suffix.error();
    }
    auto versions = common::load_config(prompts_dir / kVersionsFile);
    if (!versions) {
        return make_error(ErrorCode::kConfigError,
                          "cannot load prompt versions: " + prompts_dir.string() + ": " +
                              versions.error().message);
    }
    const common::Json& root = versions.value();
    if (!root.contains("recognition") || !root["recognition"].is_object() ||
        !root["recognition"].contains("classify") ||
        !root["recognition"]["classify"].is_object()) {
        return make_error(ErrorCode::kConfigError,
                          "versions.toml is missing [recognition.classify]");
    }
    const common::Json& table = root["recognition"]["classify"];
    const auto required_string = [&table](const char* key) -> Result<std::string> {
        if (!table.contains(key) || !table[key].is_string()) {
            return make_error(ErrorCode::kConfigError,
                              std::string("versions.toml missing string key: ") + key);
        }
        return table[key].get<std::string>();
    };

    auto version = required_string("version");
    if (!version) {
        return version.error();
    }
    auto expected_sha = required_string("prefix_sha256");
    if (!expected_sha) {
        return expected_sha.error();
    }
    auto schema_version = required_string("schema_version");
    if (!schema_version) {
        return schema_version.error();
    }
    // 旧 schema 的 prompt 资产不再兼容：拒绝而非静默升级，避免用旧 profile 契约继续跑。
    if (schema_version.value() != std::string(kProfileSchemaVersion)) {
        return make_error(ErrorCode::kConfigError, "versions.toml schema_version must be \"" +
                                                       std::string(kProfileSchemaVersion) +
                                                       "\" (got \"" + schema_version.value() +
                                                       "\"); regenerate prompt assets");
    }

    const std::string actual_sha = sha256_hex_of_text(prefix.value());
    if (lower_ascii(actual_sha) != lower_ascii(expected_sha.value())) {
        return make_error(
            ErrorCode::kConfigError,
            "classify.md prefix sha256 mismatch: versions.toml=" + expected_sha.value() +
                " actual=" + actual_sha +
                " (bump version and prefix_sha256 when editing the prefix)");
    }
    if (prefix.value().find("{{") != std::string::npos) {
        return make_error(ErrorCode::kConfigError,
                          "classify.md must be a stable prefix without template placeholders");
    }
    if (auto valid_suffix = validate_suffix_template(suffix.value()); !valid_suffix) {
        return valid_suffix.error();
    }

    PromptAssets assets;
    assets.prefix = prefix.take();
    assets.suffix_template = suffix.take();
    assets.version = version.take();
    assets.schema_version = schema_version.take();
    assets.prefix_sha256 = actual_sha;
    return assets;
}

Result<PromptAssets> load_prompt_assets(const RecognizeOptions& options) {
    std::filesystem::path prompts_dir = options.prompt_path;
    if (prompts_dir.empty()) {
        prompts_dir = default_prompts_dir();
    } else {
        std::error_code error;
        if (std::filesystem::is_regular_file(prompts_dir, error)) {
            prompts_dir = prompts_dir.parent_path();
        }
    }
    return load_prompt_assets(prompts_dir);
}

}  // namespace aiaomr::recognition::internal
