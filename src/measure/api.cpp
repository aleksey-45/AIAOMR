#include "aiaomr/measure/api.hpp"

#include <algorithm>
#include <utility>
#include <vector>

#include "internal.hpp"

// M3a：契约与兜底。合法裁片显式弃权（not_implemented），不造假 beats；
// 数字/节奏检测在 M3b–M3e 落地后替换这里的弃权分支。

namespace aiaomr::measure {
namespace {

common::Error measure_failed(std::string message) {
    return common::make_error(common::ErrorCode::kMeasureFailed, "measure: " + std::move(message));
}

common::Json rect_json(const common::Rect& rect) {
    return common::Json::array({rect.x, rect.y, rect.x1(), rect.y1()});
}

common::Json warning_json(const skeleton::SkeletonWarning& warning) {
    common::Json item;
    item["code"] = warning.code;
    item["message"] = warning.message;
    if (warning.where.has_value()) {
        item["where"] = rect_json(*warning.where);
    } else {
        item["where"] = nullptr;
    }
    return item;
}

}  // namespace

Result<MeasureData> read_measure(const skeleton::MeasureCrop& crop,
                                 const MeasureContext& context, const ReadOptions& options) {
    if (crop.image.empty()) {
        return measure_failed("empty crop image");
    }
    if (const auto valid = common::validate_image(crop.image); !valid) {
        return measure_failed("invalid crop image: " + valid.error().message);
    }
    // !(x > 0) 同时抓住 0、负数和 NaN。
    if (!(crop.deg > 0.0f) || !(context.deg > 0.0f)) {
        return measure_failed("invalid deg: crop=" + std::to_string(crop.deg) +
                              " context=" + std::to_string(context.deg));
    }
    if (context.strings <= 0) {
        return measure_failed("invalid context: strings=" + std::to_string(context.strings));
    }
    if (context.ticks_per_beat <= 0) {
        return measure_failed(
            "invalid context: ticks_per_beat=" + std::to_string(context.ticks_per_beat));
    }
    if (context.beats_per_measure <= 0) {
        return measure_failed(
            "invalid context: beats_per_measure=" + std::to_string(context.beats_per_measure));
    }

    MeasureData data;
    data.index = crop.index;
    // M3 不做多小节休止展开，expanded_index 与显示格 index 相同（展开归 M4）。
    data.expanded_index = crop.index;
    if (options.enable_ai_review) {
        // AI 审核不在 measure 层接线（M3 恒 false）；显式记录而不是静默忽略。
        data.warnings.push_back(
            {"ai_review_unsupported", "AI review is not wired in M3", std::nullopt});
    }

    const detail::LineGeometry geometry = detail::check_line_geometry(crop, context);
    if (geometry.status == detail::LineCheck::kFatal) {
        return measure_failed(geometry.reason);
    }
    if (geometry.status == detail::LineCheck::kAbstain) {
        data.abstain = Abstain{geometry.reason};
        return data;
    }

    // M3a：合法裁片但检测未实现 —— 显式弃权，不补音、不猜时值。
    data.abstain = Abstain{"not_implemented"};
    return data;
}

common::Json to_json(const MeasureData& data) {
    common::Json json;
    json["index"] = data.index;
    json["expanded_index"] = data.expanded_index;
    common::Json beats = common::Json::array();
    for (const Beat& beat : data.beats) {
        common::Json beat_json;
        beat_json["tick"] = beat.tick;
        beat_json["duration_ticks"] = beat.duration_ticks;
        beat_json["rest"] = beat.rest;
        common::Json notes = common::Json::array();
        for (const Note& note : beat.notes) {
            notes.push_back(common::Json{{"tick", note.tick},
                                         {"duration_ticks", note.duration_ticks},
                                         {"string", note.string},
                                         {"fret", note.fret},
                                         {"tie_in", note.tie_in},
                                         {"tie_out", note.tie_out}});
        }
        beat_json["notes"] = std::move(notes);
        beats.push_back(std::move(beat_json));
    }
    json["beats"] = std::move(beats);
    common::Json evidence = common::Json::array();
    for (const Evidence& item : data.evidence) {
        evidence.push_back(common::Json{{"kind", item.kind},
                                        {"box", rect_json(item.box)},
                                        {"confidence", item.confidence}});
    }
    json["evidence"] = std::move(evidence);
    if (data.abstain.has_value()) {
        json["abstain"] = common::Json{{"reason", data.abstain->reason}};
    } else {
        json["abstain"] = nullptr;
    }
    common::Json warnings = common::Json::array();
    for (const skeleton::SkeletonWarning& warning : data.warnings) {
        warnings.push_back(warning_json(warning));
    }
    json["warnings"] = std::move(warnings);
    return json;
}

common::Json to_json(const MeasureResult& result) {
    common::Json json;
    json["schema_version"] = 1;
    json["layer"] = "measure";
    const detail::ResultSummary summary = detail::summarize(result);
    json["summary"] = common::Json{{"measures", summary.measures},
                                   {"beats", summary.beats},
                                   {"notes", summary.notes},
                                   {"abstained", summary.abstained}};
    // 按显示格 index 排序：聚合顺序与输入顺序无关，保证 JSON 可排序、两跑一致。
    std::vector<const MeasureData*> sorted;
    sorted.reserve(result.measures.size());
    for (const MeasureData& data : result.measures) {
        sorted.push_back(&data);
    }
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const MeasureData* left, const MeasureData* right) {
                         if (left->index != right->index) {
                             return left->index < right->index;
                         }
                         return left->expanded_index < right->expanded_index;
                     });
    common::Json measures = common::Json::array();
    for (const MeasureData* data : sorted) {
        measures.push_back(to_json(*data));
    }
    json["measures"] = std::move(measures);
    return json;
}

}  // namespace aiaomr::measure
