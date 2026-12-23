#include "aiaomr/recognition/api.hpp"

namespace aiaomr::recognition {

common::Json to_json(const ImageProfile& profile) {
    common::Json rows = common::Json::array();
    for (const RowKind row : profile.rows) {
        rows.push_back(std::string(row_kind_name(row)));
    }
    common::Json json;
    json["class"] = std::string(input_class_name(profile.cls));
    json["instrument"] = std::string(instrument_name(profile.instrument));
    json["string_count"] = profile.string_count;
    json["rows"] = std::move(rows);
    json["row_plan"] = common::row_plan_to_json(profile.row_plan);
    json["confidence"] = profile.confidence;
    json["provider"] = profile.provider;
    json["model"] = profile.model;
    json["prompt_version"] = profile.prompt_version;
    json["schema_version"] = profile.schema_version;
    return json;
}

} // namespace aiaomr::recognition
