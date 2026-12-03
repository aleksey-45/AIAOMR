#include "prompt.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"

namespace aiaomr::recognition::internal {
namespace {

using common::ErrorCode;
using common::make_error;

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

bool is_placeholder_kind_char(char ch) { return ch == '#' || ch == '/'; }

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
                              "suffix template has unmatched section close: " +
                                  placeholder.name);
        }
        if (open_sections.back() != placeholder.name) {
            return make_error(ErrorCode::kConfigError,
                              "suffix section mismatch: open " + open_sections.back() +
                                  " close " + placeholder.name);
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

Result<LineRender> render_suffix_line(
    std::string_view line, const std::vector<std::pair<std::string, std::string>>& values) {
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
