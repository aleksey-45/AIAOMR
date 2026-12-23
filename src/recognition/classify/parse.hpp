#pragma once

// VLM 响应解析：严格 nlohmann::json::parse，只接受 class/instrument/rows/systems。
// 规范见 docs/spec/recognition_spec.md §6 与 docs/spec/prompt_spec.md §5。

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "aiaomr/recognition/api.hpp"

namespace aiaomr::recognition::internal {

struct ParsedResponse {
    InputClass cls{InputClass::kUnknown};
    Instrument instrument{Instrument::kUnknown};
    std::vector<RowKind> rows;                 // 旧 flat rows（≤8）
    std::vector<std::vector<RowKind>> systems; // per-system rows（每 system ≤16）
    std::vector<std::string> warnings;
};

// 解析模型输出的 JSON 对象；非 JSON/字段类型错误/未知枚举 → E_VLM_SCHEMA。
Result<ParsedResponse> parse_response(std::string_view json_text);

// 枚举名与枚举值互转（内部使用；public 只有 enum -> name）。
std::optional<InputClass> parse_input_class(std::string_view name);
std::optional<Instrument> parse_instrument(std::string_view name);
std::optional<RowKind> parse_row_kind(std::string_view name);

} // namespace aiaomr::recognition::internal
