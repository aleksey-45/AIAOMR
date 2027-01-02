#include "dump.hpp"

#include <cstdio>
#include <string>

#include "aiaomr/common/api.hpp"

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

namespace aiaomr::recognition::internal {
namespace {

// recognition 没有坐标可画，review 只输出 profile JSON，不生成标注图片。
std::string format_page_number(int page) {
    char buffer[16] = {};
    std::snprintf(buffer, sizeof(buffer), "%03d", page + 1);
    return buffer;
}

}  // namespace

common::Result<void> write_profile_review(const ImageProfile& profile, int page,
                                          const common::DumpOptions& options) {
    if (options.dir.empty() || !options.json) {
        return {};
    }
    const std::filesystem::path path =
        options.dir / ("page_" + format_page_number(page) + ".profile.json");
    return common::write_json_file(path, to_json(profile));
}

}  // namespace aiaomr::recognition::internal
