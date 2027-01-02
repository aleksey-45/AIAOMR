#include "prompt.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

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

// suffix 模板占位符解析与渲染。
bool is_allowed_variable(std::string_view name) {
    return name == kSuffixWidth || name == kSuffixHeight || name == kSuffixPageIndex;
}

enum class PlaceholderKind { kPlain, kSectionOpen, kSectionClose };

struct Placeholder {
    std::size_t begin{0};
    std::size_t end{0};
    PlaceholderKind kind{PlaceholderKind::kPlain};
    std::string name;
};

bool is_placeholder_kind_char(char ch) {
    return ch == '#' || ch == '/';
}

Result<std::vector<Placeholder>> parse_placeholders(std::string_view line) {
    std::vector<Placeholder> placeholders;
    std::size_t cursor = 0;
    while (cursor < line.size()) {
        const std::size_t open = line.find("{{", cursor);
        const std::size_t stray_close = line.find("}}", cursor);
        if (stray_close != std::string_view::npos &&
            (open == std::string_view::npos || stray_close < open)) {
            return make_error(ErrorCode::kConfigError, "suffix template has unmatched '}}'");
        }
        if (open == std::string_view::npos) {
            break;
        }
        const std::size_t close = line.find("}}", open + 2);
        if (close == std::string_view::npos) {
            return make_error(ErrorCode::kConfigError, "suffix template has unmatched '{{'");
        }
        std::string name(line.substr(open + 2, close - open - 2));
        PlaceholderKind kind = PlaceholderKind::kPlain;
        if (!name.empty() && is_placeholder_kind_char(name.front())) {
            kind = name.front() == '#' ? PlaceholderKind::kSectionOpen
                                       : PlaceholderKind::kSectionClose;
            name.erase(name.begin());
        }
        if (!is_allowed_variable(name)) {
            return make_error(ErrorCode::kConfigError,
                              "suffix template uses unsupported variable: " + name);
        }
        placeholders.push_back(Placeholder{open, close + 2, kind, std::move(name)});
        cursor = close + 2;
    }
    return placeholders;
}

Result<void> check_section_balance(const std::vector<Placeholder>& placeholders) {
    std::vector<std::string> open_sections;
    for (const auto& placeholder : placeholders) {
        if (placeholder.kind == PlaceholderKind::kSectionOpen) {
            if (!open_sections.empty()) {
                return make_error(ErrorCode::kConfigError,
                                  "nested suffix sections are not supported");
            }
            open_sections.push_back(placeholder.name);
            continue;
        }
        if (placeholder.kind != PlaceholderKind::kSectionClose) {
            continue;
        }
        if (open_sections.empty()) {
            return make_error(ErrorCode::kConfigError,
                              "suffix template has unmatched section close: " + placeholder.name);
        }
        if (open_sections.back() != placeholder.name) {
            return make_error(ErrorCode::kConfigError, "suffix section mismatch: open " +
                                                           open_sections.back() + " close " +
                                                           placeholder.name);
        }
        open_sections.pop_back();
    }
    if (!open_sections.empty()) {
        return make_error(ErrorCode::kConfigError,
                          "suffix template has unclosed section: " + open_sections.back());
    }
    return Result<void>{};
}

std::vector<std::string_view> split_lines(std::string_view text) {
    std::vector<std::string_view> lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        std::string_view line = text.substr(
            start, end == std::string_view::npos ? std::string_view::npos : end - start);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        lines.push_back(line);
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }
    return lines;
}

struct LineRender {
    bool keep{true};
    std::string text;
};

Result<LineRender>
render_suffix_line(std::string_view line,
                   const std::vector<std::pair<std::string, std::string>>& values) {
    auto parsed = parse_placeholders(line);
    if (!parsed) {
        return parsed.error();
    }
    std::vector<Placeholder> placeholders = parsed.take();
    if (auto balanced = check_section_balance(placeholders); !balanced) {
        return balanced.error();
    }
    const auto find_value = [&values](const std::string& name) -> const std::string* {
        for (const auto& [key, value] : values) {
            if (key == name) {
                return &value;
            }
        }
        return nullptr;
    };
    for (const auto& placeholder : placeholders) {
        if (placeholder.kind != PlaceholderKind::kPlain) {
            if (find_value(placeholder.name) == nullptr || find_value(placeholder.name)->empty()) {
                return LineRender{false, {}};
            }
        }
    }

    std::string output;
    output.reserve(line.size());
    std::size_t cursor = 0;
    for (const auto& placeholder : placeholders) {
        output.append(line.substr(cursor, placeholder.begin - cursor));
        if (placeholder.kind == PlaceholderKind::kPlain) {
            const std::string* value = find_value(placeholder.name);
            if (value == nullptr || value->empty()) {
                return LineRender{false, {}};
            }
            output.append(*value);
        }
        cursor = placeholder.end;
    }
    output.append(line.substr(cursor));
    return LineRender{true, std::move(output)};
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

Result<void> validate_suffix_template(std::string_view template_text) {
    for (const std::string_view line : split_lines(template_text)) {
        auto placeholders = parse_placeholders(line);
        if (!placeholders) {
            return placeholders.error();
        }
        if (auto balanced = check_section_balance(placeholders.value()); !balanced) {
            return balanced;
        }
    }
    return Result<void>{};
}

Result<std::string> render_suffix(const std::string& suffix_template, int width, int height,
                                  std::optional<int> page_index) {
    using common::ErrorCode;
    using common::make_error;
    if (width <= 0 || height <= 0) {
        return make_error(ErrorCode::kConfigError, "suffix width/height must be positive");
    }
    if (page_index.has_value() && *page_index <= 0) {
        return make_error(ErrorCode::kConfigError, "page_index must be 1-based");
    }
    std::vector<std::pair<std::string, std::string>> values;
    values.emplace_back(std::string(kSuffixWidth), std::to_string(width));
    values.emplace_back(std::string(kSuffixHeight), std::to_string(height));
    if (page_index.has_value()) {
        values.emplace_back(std::string(kSuffixPageIndex), std::to_string(*page_index));
    }

    std::string output;
    bool first_line = true;
    for (const std::string_view line : split_lines(suffix_template)) {
        if (line.empty()) {
            continue;
        }
        auto rendered = render_suffix_line(line, values);
        if (!rendered) {
            return rendered.error();
        }
        if (!rendered.value().keep) {
            continue;
        }
        if (!first_line) {
            output.push_back('\n');
        }
        first_line = false;
        output.append(rendered.value().text);
    }
    if (output.size() > kSuffixMaxChars) {
        return make_error(ErrorCode::kConfigError,
                          "rendered suffix exceeds " + std::to_string(kSuffixMaxChars) +
                              " chars (actual=" + std::to_string(output.size()) + ")");
    }
    return output;
}

}  // namespace aiaomr::recognition::internal
