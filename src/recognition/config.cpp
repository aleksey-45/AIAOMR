#include "aiaomr/recognition/api.hpp"

namespace aiaomr::recognition {
namespace {

const common::Json* section(const common::Json& config) {
    if (!config.is_object() || !config.contains("recognition")) {
        return nullptr;
    }
    const common::Json& table = config["recognition"];
    return table.is_object() ? &table : nullptr;
}

}  // namespace

Result<RecognizeOptions> load_options(const common::Json& config) {
    RecognizeOptions options;
    const common::Json* table = section(config);
    if (table == nullptr) {
        return options;
    }
    options.max_side_px = common::json_value<int>(*table, "max_side_px", options.max_side_px);
    options.max_pixels = common::json_value<int>(*table, "max_pixels", options.max_pixels);
    options.min_side_px = common::json_value<int>(*table, "min_side_px", options.min_side_px);
    options.jpeg_quality = common::json_value<int>(*table, "jpeg_quality", options.jpeg_quality);
    options.timeout_ms = common::json_value<int>(*table, "timeout_ms", options.timeout_ms);
    options.max_retries = common::json_value<int>(*table, "max_retries", options.max_retries);
    const int configured_strings = common::json_value<int>(*table, "string_count", 0);
    if (!options.string_count_hint.has_value() && configured_strings >= 4) {
        options.string_count_hint = configured_strings;
    }
    return options;
}

}  // namespace aiaomr::recognition
