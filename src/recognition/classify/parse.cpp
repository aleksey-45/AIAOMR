#include "parse.hpp"

#include <string>

#include "aiaomr/common/api.hpp"
#include "../layout/rows.hpp"

namespace aiaomr::recognition::internal {
namespace {

using common::Error;
using common::ErrorCode;
using common::Json;
using common::make_error;

constexpr const char* kClassKey = "class";
constexpr const char* kInstrumentKey = "instrument";
constexpr const char* kRowsKey = "rows";

Error schema_error(std::string message) {
    return make_error(ErrorCode::kVlmSchema, "vlm response schema: " + std::move(message));
}

}  // namespace

std::optional<InputClass> parse_input_class(std::string_view name) {
    if (name == "P") {
        return InputClass::kP;
    }
    if (name == "V") {
        return InputClass::kV;
    }
    if (name == "S") {
        return InputClass::kS;
    }
    if (name == "Unknown") {
        return InputClass::kUnknown;
    }
    return std::nullopt;
}

std::optional<Instrument> parse_instrument(std::string_view name) {
    if (name == "bass") {
        return Instrument::kBass;
    }
    if (name == "guitar") {
        return Instrument::kGuitar;
    }
    if (name == "unknown") {
        return Instrument::kUnknown;
    }
    return std::nullopt;
}

std::optional<RowKind> parse_row_kind(std::string_view name) {
    if (name == "staff") {
        return RowKind::kStaff;
    }
    if (name == "tab") {
        return RowKind::kTab;
    }
    if (name == "staff_tab") {
        return RowKind::kStaffTab;
    }
    if (name == "jianpu") {
        return RowKind::kJianpu;
    }
    if (name == "text") {
        return RowKind::kText;
    }
    if (name == "unknown") {
        return RowKind::kUnknown;
    }
    return std::nullopt;
}

Result<ParsedResponse> parse_response(std::string_view json_text) {
    if (json_text.empty()) {
        return schema_error("empty response");
    }
    Json root;
    try {
        root = Json::parse(json_text);
    } catch (const Json::exception& exception) {
        return schema_error(std::string("not valid JSON: ") + exception.what());
    }
    if (!root.is_object()) {
        return schema_error("response must be a JSON object");
    }
    if (!root.contains(kClassKey)) {
        return schema_error("missing field 'class'");
    }
    if (!root[kClassKey].is_string()) {
        return schema_error("field 'class' must be a string");
    }
    const auto cls = parse_input_class(root[kClassKey].get<std::string>());
    if (!cls.has_value()) {
        return schema_error("field 'class' must be one of P, V, S, Unknown");
    }

    ParsedResponse parsed;
    parsed.cls = *cls;

    if (root.contains(kInstrumentKey)) {
        if (!root[kInstrumentKey].is_string()) {
            return schema_error("field 'instrument' must be a string");
        }
        const auto instrument = parse_instrument(root[kInstrumentKey].get<std::string>());
        if (!instrument.has_value()) {
            return schema_error("field 'instrument' must be one of bass, guitar, unknown");
        }
        parsed.instrument = *instrument;
    }

    if (root.contains(kRowsKey)) {
        if (!root[kRowsKey].is_array()) {
            return schema_error("field 'rows' must be an array");
        }
        parsed.rows.reserve(root[kRowsKey].size());
        for (const Json& entry : root[kRowsKey]) {
            if (!entry.is_string()) {
                return schema_error("field 'rows' must contain strings only");
            }
            const auto kind = parse_row_kind(entry.get<std::string>());
            if (!kind.has_value()) {
                return schema_error("field 'rows' contains an unknown row kind");
            }
            parsed.rows.push_back(*kind);
        }
    }

    auto rows_check = validate_rows(parsed.rows);
    if (!rows_check) {
        return rows_check.error();
    }
    parsed.warnings = rows_check.take();
    return parsed;
}

}  // namespace aiaomr::recognition::internal
