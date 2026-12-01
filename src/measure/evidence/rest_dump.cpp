#include "aiaomr/measure/api.hpp"

#include "aiaomr/common/json_number.hpp"

#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "../staff/rest_internal.hpp"

// 休止导出：rests.json + annotations.rests.json（颜色 #00FFFF，只描述字形，不画图）。

namespace aiaomr::measure {
namespace {

namespace fs = std::filesystem;

std::string label_of(const StaffRest& rest) {
    std::string label = "rest " + detail::rest::kind_name(rest.kind);
    if (rest.line_index >= 0) {
        label += " @L" + std::to_string(rest.line_index);
    }
    if (rest.full_bar) {
        label += " full";
    }
    if (rest.dotted) {
        label += " dotted";
    }
    return label;
}

}  // namespace

common::Result<void> dump_rests(const MeasureResult& result, const common::DumpOptions& options,
                                std::string_view variant) {
    if (!options.json) {
        return {};
    }
    if (auto written =
            common::write_json_file(options.dir / "rests.json", to_json_rests(result));
        !written) {
        return written;
    }

    common::Json annotations;
    annotations["schema_version"] = 1;
    annotations["layer"] = "measure";
    annotations["variant"] = std::string(variant);
    common::Json items = common::Json::array();
    int serial = 0;
    // 序列化适配：annotations 保持旧的 result.rests 插入顺序，因此直接按 cells 顺序遍历，
    // 只取有休止子结果的格子；id 的流水号口径不变。
    for (const MeasureCell& cell : result.cells) {
        if (!cell.rests.has_value()) {
            continue;
        }
        const RestData& data = *cell.rests;
        for (const StaffRest& rest : data.rests) {
            ++serial;
            common::Json hooks = common::Json::array();
            for (const common::Rect& hook : rest.hook_boxes) {
                hooks.push_back(common::rect_to_json(hook));
            }
            common::Json dot_boxes = common::Json::array();
            for (const common::Rect& dot : rest.dot_boxes) {
                dot_boxes.push_back(common::rect_to_json(dot));
            }
            items.push_back(common::Json{{"id", "r" + std::to_string(serial)},
                                         {"kind", "rest"},
                                         {"measure", data.index},
                                         {"bbox", common::rect_to_json(rest.box)},
                                         {"color", "#00FFFF"},
                                         {"label", label_of(rest)},
                                         {"confidence", common::json_number(rest.confidence)},
                                         {"variant", std::string(variant)},
                                         {"hook_bboxes", std::move(hooks)},
                                         {"dot_bboxes", std::move(dot_boxes)},
                                         {"dotted", rest.dotted}});
        }
    }
    annotations["items"] = std::move(items);
    return common::write_json_file(options.dir / "annotations.rests.json", annotations);
}

}  // namespace aiaomr::measure
