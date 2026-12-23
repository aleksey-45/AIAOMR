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
constexpr const char* kSystemsKey = "systems";

Error schema_error(std::string message) {
    return make_error(ErrorCode::kVlmSchema, "vlm response schema: " + std::move(message));
}

} // namespace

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
    // AI 页面级 instrument 仍只接受旧三值；子类型用于 RowSpec/CLI/其它轨。
    const auto instrument = common::parse_instrument(name);
    if (!instrument.has_value()) {
        return std::nullopt;
    }
    switch (*instrument) {
    case Instrument::kBass:
    case Instrument::kGuitar:
    case Instrument::kUnknown:
        return instrument;
    default:
        return std::nullopt;
    }
}

std::optional<RowKind> parse_row_kind(std::string_view name) {
    if (name == "staff") {
        return RowKind::kStaff;
    }
    if (name == "tab") {
        return RowKind::kTab;
    }
    if (name == "number") {
        return RowKind::kNumber;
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

    if (root.contains(kSystemsKey)) {
        if (!root[kSystemsKey].is_array()) {
            return schema_error("field 'systems' must be an array");
        }
        for (const Json& entry : root[kSystemsKey]) {
            if (!entry.is_array()) {
                return schema_error("field 'systems' must contain arrays of row kinds");
            }
            if (entry.empty()) {
                return schema_error("field 'systems' entries must contain at least one row");
            }
            std::vector<RowKind> system;
            system.reserve(entry.size());
            for (const Json& kind_json : entry) {
                if (!kind_json.is_string()) {
                    return schema_error("field 'systems' must contain row kind strings only");
                }
                const auto kind = parse_row_kind(kind_json.get<std::string>());
                if (!kind.has_value()) {
                    return schema_error("field 'systems' contains an unknown row kind");
                }
                system.push_back(*kind);
            }
            auto system_check = validate_system_rows(system);
            if (!system_check) {
                return system_check.error();
            }
            for (std::string& warning : system_check.take()) {
                parsed.warnings.push_back(std::move(warning));
            }
            parsed.systems.push_back(std::move(system));
        }
    }

    auto rows_check = validate_rows(parsed.rows);
    if (!rows_check) {
        return rows_check.error();
    }
    for (std::string& warning : rows_check.take()) {
        parsed.warnings.push_back(std::move(warning));
    }
    return parsed;
}

} // namespace aiaomr::recognition::internal
