#include "aiaomr/measure/api.hpp"

#include "aiaomr/common/api.hpp"
#include "trace_json.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../internal.hpp"
#include "../staff/rest_internal.hpp"

// 休止导出：rests.json + annotations.rests.json（颜色 #00FFFF，只描述字形，不画图）+
// rest_decision_trace.json（B6 只观测；旧 rests.json 字段/字节与 schema_version 不变）。
// to_json(RestData)/to_json_rests 从 rests.cpp 迁出（P2-8 行数上限），语义逐字保持。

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

// B6：rest rescue/override trace 文件（只观测）；cells 按 index 升序，只列非空 trace。
// B6-2：顶层 rule_budgets 声明保留规则的观测预算（enforced=false）。
common::Json rest_trace_json(const MeasureResult& result) {
    std::vector<const RestData*> ordered;
    ordered.reserve(result.cells.size());
    for (const MeasureCell& cell : result.cells) {
        if (cell.rests.has_value()) {
            ordered.push_back(&*cell.rests);
        }
    }
    std::stable_sort(
        ordered.begin(), ordered.end(),
        [](const RestData* left, const RestData* right) { return left->index < right->index; });
    std::vector<int> indexes;
    std::vector<const std::vector<DecisionTrace>*> traces;
    indexes.reserve(ordered.size());
    traces.reserve(ordered.size());
    for (const RestData* data : ordered) {
        indexes.push_back(data->index);
        traces.push_back(&data->decision_trace);
    }
    return detail::decision_trace_file_json("rest", indexes, traces);
}

} // namespace

common::Json to_json(const RestData& data) {
    common::Json json;
    json["index"] = data.index;
    common::Json rests = common::Json::array();
    for (const StaffRest& rest : data.rests) {
        common::Json hooks = common::Json::array();
        for (const common::Rect& hook : rest.hook_boxes) {
            hooks.push_back(common::Json::array({hook.x, hook.y, hook.x1(), hook.y1()}));
        }
        common::Json dot_boxes = common::Json::array();
        for (const common::Rect& dot : rest.dot_boxes) {
            dot_boxes.push_back(common::Json::array({dot.x, dot.y, dot.x1(), dot.y1()}));
        }
        rests.push_back(common::Json{
            {"kind", detail::rest::kind_name(rest.kind)},
            {"box", common::Json::array({rest.box.x, rest.box.y, rest.box.x1(), rest.box.y1()})},
            {"x_ratio", common::json_number(rest.x_ratio)},
            {"line_index", rest.line_index},
            {"anchor_line", rest.anchor_line},
            {"full_bar", rest.full_bar},
            {"hook_boxes", std::move(hooks)},
            {"dotted", rest.dotted},
            {"dot_count", rest.dot_count},
            {"dot_boxes", std::move(dot_boxes)},
            {"confidence", common::json_number(rest.confidence)}});
    }
    json["rests"] = std::move(rests);
    common::Json evidence = common::Json::array();
    for (const Evidence& item : data.evidence) {
        evidence.push_back(common::Json{
            {"kind", item.kind},
            {"box", common::Json::array({item.box.x, item.box.y, item.box.x1(), item.box.y1()})},
            {"label", item.label},
            {"confidence", common::json_number(item.confidence)}});
    }
    json["evidence"] = std::move(evidence);
    if (data.abstain.has_value()) {
        json["abstain"] = common::Json{{"reason", data.abstain->reason}};
    } else {
        json["abstain"] = nullptr;
    }
    common::Json warnings = common::Json::array();
    for (const Warning& warning : data.warnings) {
        warnings.push_back(detail::warning_json(warning));
    }
    json["warnings"] = std::move(warnings);
    return json;
}

common::Json to_json_rests(const MeasureResult& result) {
    common::Json json;
    json["schema_version"] = 1;
    json["layer"] = "measure";
    // 序列化适配：从 cells 里只挑有休止子结果的格子，按旧键 rests 重组。
    // 先按 cells 顺序统计（等价旧 result.rests 的插入顺序），再按各自 index 稳定排序写出。
    int rests_total = 0;
    int abstained = 0;
    int cells = 0;
    std::vector<const RestData*> sorted;
    sorted.reserve(result.cells.size());
    for (const MeasureCell& cell : result.cells) {
        if (!cell.rests.has_value()) {
            continue;
        }
        const RestData& data = *cell.rests;
        ++cells;
        rests_total += static_cast<int>(data.rests.size());
        abstained += data.abstain.has_value() ? 1 : 0;
        sorted.push_back(&data);
    }
    json["summary"] =
        common::Json{{"cells", cells}, {"rests", rests_total}, {"abstained", abstained}};
    std::stable_sort(sorted.begin(), sorted.end(), [](const RestData* left, const RestData* right) {
        return left->index < right->index;
    });
    common::Json cells_json = common::Json::array();
    for (const RestData* data : sorted) {
        cells_json.push_back(to_json(*data));
    }
    json["rests"] = std::move(cells_json);
    return json;
}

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
    if (auto written = common::write_json_file(options.dir / "annotations.rests.json", annotations);
        !written) {
        return written;
    }
    return common::write_json_file(options.dir / "rest_decision_trace.json",
                                   rest_trace_json(result));
}

} // namespace aiaomr::measure
