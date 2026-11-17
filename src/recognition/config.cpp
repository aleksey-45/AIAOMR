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

template <typename T>
T value_of(const common::Json& table, const char* key, T fallback) {
    if (!table.contains(key)) {
        return fallback;
    }
    try {
        return table.at(key).get<T>();
    } catch (const common::Json::exception&) {
        return fallback;
    }
}

}  // namespace

Result<RecognizeOptions> load_options(const common::Json& config) {
    RecognizeOptions options;
    const common::Json* table = section(config);
    if (table == nullptr) {
        return options;
    }
    options.max_side_px = value_of<int>(*table, "max_side_px", options.max_side_px);
    options.max_pixels = value_of<int>(*table, "max_pixels", options.max_pixels);
    options.min_side_px = value_of<int>(*table, "min_side_px", options.min_side_px);
    options.jpeg_quality = value_of<int>(*table, "jpeg_quality", options.jpeg_quality);
    const int configured_strings = value_of<int>(*table, "string_count", 0);
    if (!options.string_count_hint.has_value() && configured_strings >= 4) {
        options.string_count_hint = configured_strings;
    }
    return options;
}

}  // namespace aiaomr::recognition
