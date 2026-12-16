#include "aiaomr/measure/api.hpp"

#include "aiaomr/common/api.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "../internal.hpp"

// measure.json 序列化：单格 MeasureData 与聚合 MeasureResult 的 JSON 形状。
// 聚合版只从 cells 取 measure 子结果、按 index 稳定排序后按旧键 "measures" 写出，
// 因此 cells 内部布局变化不影响 JSON 字节；字段/键序改动必须同步 golden。

namespace aiaomr::measure::detail {

common::Json warning_json(const Warning& warning) {
    common::Json item;
    item["code"] = warning.code;
    item["message"] = warning.message;
    item["where"] =
        warning.where.has_value() ? common::rect_to_json(*warning.where) : common::Json(nullptr);
    return item;
}

} // namespace aiaomr::measure::detail

namespace aiaomr::measure {
namespace {} // namespace

common::Json to_json(const MeasureData& data) {
    common::Json json;
    json["index"] = data.index;
    if (data.time_beats > 0 && data.time_beat_type > 0) {
        json["time"] = common::Json{{"beats", data.time_beats}, {"beat_type", data.time_beat_type}};
    }
    common::Json columns = common::Json::array();
    for (const TabColumn& column : data.columns) {
        common::Json column_json;
        column_json["x_ratio"] = common::json_number(column.x_ratio);
        column_json["confidence"] = common::json_number(column.confidence);
        common::Json notes = common::Json::array();
        for (const TabNote& note : column.notes) {
            common::Json note_json{{"string", note.string},
                                   {"fret", note.fret},
                                   {"tied", note.tied},
                                   {"mute", note.mute}};
            // 滑音可选输出：没有就省略键，保持 schema 稳定、可 diff。
            if (note.slide_in.has_value()) {
                note_json["slide_in"] = std::string(slide_kind_name(*note.slide_in));
            }
            if (note.slide_out.has_value()) {
                note_json["slide_out"] = std::string(slide_kind_name(*note.slide_out));
            }
            notes.push_back(std::move(note_json));
        }
        column_json["notes"] = std::move(notes);
        columns.push_back(std::move(column_json));
    }
    json["columns"] = std::move(columns);
    common::Json evidence = common::Json::array();
    for (const Evidence& item : data.evidence) {
        common::Json evidence_json{{"kind", item.kind},
                                   {"box", common::rect_to_json(item.box)},
                                   {"label", item.label},
                                   {"confidence", common::json_number(item.confidence)}};
        // 折线点只有 tab_slide 等画线证据才非空；空数组省略，普通证据序列化不变。
        if (!item.points.empty()) {
            common::Json points = common::Json::array();
            for (const common::PointF& point : item.points) {
                points.push_back(common::Json::array(
                    {common::json_number(point.x), common::json_number(point.y)}));
            }
            evidence_json["points"] = std::move(points);
        }
        evidence.push_back(std::move(evidence_json));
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

common::Json to_json(const MeasureResult& result) {
    common::Json json;
    json["schema_version"] = 2;
    json["layer"] = "measure";
    // A2 汇总单源：measure.json 与 CLI measure.done 共用 measure::summarize 的 TAB 口径。
    const MeasureSummary summary = summarize(result);
    json["summary"] = common::Json{{"cells", summary.cells},
                                   {"columns", summary.columns},
                                   {"notes", summary.notes},
                                   {"abstained", summary.abstained}};
    // 序列化适配：cells 是唯一真源，这里只挑有 TAB 子结果的格子，按显示格 index 排序，
    // 仍按旧键 measures 写出，保证 measure.json 逐字节不变。
    std::vector<const MeasureData*> sorted;
    sorted.reserve(result.cells.size());
    for (const MeasureCell& cell : result.cells) {
        if (cell.measure.has_value()) {
            sorted.push_back(&*cell.measure);
        }
    }
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const MeasureData* left, const MeasureData* right) {
                         return left->index < right->index;
                     });
    common::Json measures = common::Json::array();
    for (const MeasureData* data : sorted) {
        measures.push_back(to_json(*data));
    }
    json["measures"] = std::move(measures);
    // A2：整格/子步骤失败不静默丢；仅在非空时输出，旧版无失败文件字节不变。
    common::Json failures = cell_failures_json(result);
    if (!failures.empty()) {
        json["cell_failures"] = std::move(failures);
    }
    return json;
}

} // namespace aiaomr::measure
