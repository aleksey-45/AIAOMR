#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify {
namespace {

common::Json content_rect_json(const common::Rect& rect) {
    return common::Json::parse(common::rect_to_json_string(rect));
}

}  // namespace

common::Json to_json(const PurifiedSet& set) {
    common::Json pages = common::Json::array();
    for (const PurifiedPage& page : set.pages) {
        common::Json entry;
        entry["index"] = page.index;
        entry["source_id"] = page.source_id;
        entry["width"] = page.image.width;
        entry["height"] = page.image.height;
        entry["content"] = content_rect_json(page.content);
        std::size_t marked = 0;
        for (const uint8_t bit : page.mask.bits) {
            if (bit != 0) {
                ++marked;
            }
        }
        const double coverage =
            page.mask.bits.empty()
                ? 0.0
                : static_cast<double>(marked) / static_cast<double>(page.mask.bits.size());
        entry["mask"] = common::Json{{"width", page.mask.width},
                                     {"height", page.mask.height},
                                     {"coverage", coverage}};
        entry["seams"] = page.seams;
        pages.push_back(std::move(entry));
    }

    common::Json warnings = common::Json::array();
    for (const PurifyWarning& warning : set.report.warnings) {
        common::Json entry;
        entry["code"] = warning.code;
        entry["message"] = warning.message;
        if (warning.where.has_value()) {
            entry["where"] = content_rect_json(*warning.where);
        }
        warnings.push_back(std::move(entry));
    }

    common::Json json;
    json["schema_version"] = 1;
    json["layer"] = "purify";
    json["class"] = std::string(purify_class_name(set.report.cls));
    json["input_frames"] = set.report.input_frames;
    json["dropped_frames"] = set.report.dropped_frames;
    json["output_pages"] = set.report.output_pages;
    json["duration_ms"] = set.report.duration_ms;
    json["pages"] = std::move(pages);
    json["warnings"] = std::move(warnings);
    return json;
}

}  // namespace aiaomr::purify
