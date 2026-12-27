#include "serialize.hpp"

#include <string>
#include <utility>
#include <vector>

namespace aiaomr::purify {
namespace {

common::Json row_kind_names(const std::vector<common::RowKind>& kinds) {
    common::Json names = common::Json::array();
    for (const common::RowKind kind : kinds) {
        names.push_back(std::string(common::row_kind_name(kind)));
    }
    return names;
}

common::Json rows_json(const std::vector<RowLine>& rows) {
    common::Json array = common::Json::array();
    for (const RowLine& row : rows) {
        array.push_back(common::Json{{"kind", std::string(common::row_kind_name(row.kind))},
                                     {"lines", row.lines}});
    }
    return array;
}

common::Json merged_from_json(const std::vector<MergePart>& parts) {
    common::Json array = common::Json::array();
    for (const MergePart& part : parts) {
        array.push_back(
            common::Json{{"frame", part.frame}, {"y0", part.y0}, {"y1", part.y1}});
    }
    return array;
}

// 行声明是整页属性：有系统时取第一条（同页系统由同一份 profile.rows 产出）。
bool page_layout_inferred(const PurifiedPage& page) {
    return !page.systems.empty() && page.systems.front().layout_inferred;
}

}  // namespace

common::Json to_json(const PurifiedSet& set) {
    common::Json pages = common::Json::array();
    for (const PurifiedPage& page : set.pages) {
        const int page_width = page.image.empty() ? page.image_width : page.image.width;
        const int page_height = page.image.empty() ? page.image_height : page.image.height;
        common::Json entry;
        entry["index"] = page.index;
        entry["source_id"] = page.source_id;
        entry["source_frames"] = page.source_frames;
        entry["width"] = page_width;
        entry["height"] = page_height;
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
            entry["where"] = common::rect_to_json(*warning.where);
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
    common::Json scale_events = common::Json::array();
    for (const PurifyScaleEvent& event : set.report.input_scale_events) {
        scale_events.push_back({{"frame", event.frame},
                                {"estimated_deg", event.estimated_deg},
                                {"target_deg", event.target_deg},
                                {"scale", event.scale},
                                {"code", event.code}});
    }
    json["input_scale_events"] = std::move(scale_events);
    json["warnings"] = std::move(warnings);
    return json;
}

namespace detail {

bool has_systems(const PurifiedSet& set) {
    for (const PurifiedPage& page : set.pages) {
        if (!page.systems.empty()) {
            return true;
        }
    }
    return false;
}

common::Json to_systems_json(const PurifiedSet& set) {
    common::Json pages = common::Json::array();
    for (const PurifiedPage& page : set.pages) {
        const int page_width = page.image.empty() ? page.image_width : page.image.width;
        const int page_height = page.image.empty() ? page.image_height : page.image.height;
        common::Json entry;
        entry["page"] = page.index;
        entry["image"] = common::Json{{"width", page_width}, {"height", page_height}};
        entry["restacked"] = page.restacked;
        entry["layout"] = row_kind_names(page.layout);
        entry["layout_inferred"] = page_layout_inferred(page);
        common::Json systems = common::Json::array();
        for (const ScoreSystem& system : page.systems) {
            common::Json item;
            item["index"] = system.index;
            item["band"] = common::rect_to_json(system.band);
            item["core"] = common::rect_to_json(system.core);
            item["deg"] = system.deg;
            item["deg_estimated"] = system.deg_estimated;
            item["missing_rows"] = row_kind_names(system.missing_rows);
            item["rows"] = rows_json(system.rows);
            item["source_page"] = system.source_page;
            item["merged_from"] = merged_from_json(system.merged_from);
            item["merge_confidence"] = system.merge_confidence;
            systems.push_back(std::move(item));
        }
        entry["systems"] = std::move(systems);
        pages.push_back(std::move(entry));
    }
    common::Json json;
    json["schema_version"] = 1;
    json["pages"] = std::move(pages);
    common::Json scale_events = common::Json::array();
    for (const PurifyScaleEvent& event : set.report.input_scale_events) {
        scale_events.push_back({{"frame", event.frame},
                                {"estimated_deg", event.estimated_deg},
                                {"target_deg", event.target_deg},
                                {"scale", event.scale},
                                {"code", event.code}});
    }
    json["input_scale_events"] = std::move(scale_events);
    return json;
}

}  // namespace detail

}  // namespace aiaomr::purify
