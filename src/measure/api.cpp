#include "aiaomr/measure/api.hpp"

#include <algorithm>
#include <utility>
#include <vector>

#include "internal.hpp"
#include "tab/tab_digits.hpp"

// M3-TAB：TAB 线位校验 → 数字块扫描/分类（tab_digits + tab_glyphs）→ 按 x 分组为 TabColumn
// → 证据。节奏/时值/对齐不在本层；判不准给 Abstain/原因码，不猜品位。

namespace aiaomr::measure {
namespace {

// 同一列内同弦出现两个品数：不猜哪个是弹响，丢弃后出现者并留原因码。
constexpr const char* kDuplicateString = "duplicate_string";

std::string string_letter(int number) {
    // 4 弦贝斯按用户约定：4=G, 3=D, 2=A, 1=E。
    switch (number) {
        case 4: return "G";
        case 3: return "D";
        case 2: return "A";
        case 1: return "E";
        default: return "s" + std::to_string(number);
    }
}

common::Error measure_failed(std::string message) {
    return common::make_error(common::ErrorCode::kMeasureFailed, "measure: " + std::move(message));
}

common::Json rect_json(const common::Rect& rect) {
    return common::Json::array({rect.x, rect.y, rect.x1(), rect.y1()});
}

common::Json warning_json(const Warning& warning) {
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

int block_center_x2(const detail::TabBlock& block) {
    return block.box.x * 2 + block.box.width;
}

// 可读块 → TabColumn 分组：按块中心 x 升序，中心差 <= columns.chord_gap_deg x 弦距视为同列；
// 列内按弦号升序（GP5 和弦顺序）；同列同弦重复丢后出现者并进 evidence（原因码，不猜）。
// x_ratio = 列中心 x / 裁片宽（0..1，见 api.hpp 归一化口径）。
std::vector<TabColumn> group_columns(const std::vector<detail::TabBlock>& blocks, double spacing,
                                     int image_width, const MeasureThresholds& thresholds,
                                     std::vector<Evidence>& evidence) {
    std::vector<const detail::TabBlock*> readable;
    readable.reserve(blocks.size());
    for (const detail::TabBlock& block : blocks) {
        if (block.readable) {
            readable.push_back(&block);
        }
    }
    std::sort(readable.begin(), readable.end(),
              [](const detail::TabBlock* left, const detail::TabBlock* right) {
                  if (block_center_x2(*left) != block_center_x2(*right)) {
                      return block_center_x2(*left) < block_center_x2(*right);
                  }
                  return left->string < right->string;
              });

    struct Group {
        double center_sum{0.0};
        int count{0};
        std::vector<TabNote> notes;
        double confidence{1.0};
    };
    const double max_gap = std::max(0.0, thresholds.columns.chord_gap_deg) * spacing;
    std::vector<Group> groups;
    for (const detail::TabBlock* block : readable) {
        const double center_x = block->box.x + block->box.width / 2.0;
        const bool same_column =
            !groups.empty() && center_x - groups.back().center_sum / groups.back().count <= max_gap;
        if (!same_column) {
            groups.push_back(Group{});
        }
        Group& group = groups.back();
        const bool duplicate = std::any_of(
            group.notes.begin(), group.notes.end(),
            [block](const TabNote& note) { return note.string == block->string; });
        if (duplicate) {
            evidence.push_back({kDuplicateString, block->box, 0.0,
                                "abstain " + std::string(kDuplicateString)});
            continue;
        }
        group.notes.push_back(TabNote{block->string, block->value, block->tied, block->mute});
        group.center_sum += center_x;
        ++group.count;
        group.confidence = std::min(group.confidence, block->confidence);
    }

    std::vector<TabColumn> columns;
    columns.reserve(groups.size());
    for (Group& group : groups) {
        if (group.notes.empty()) {
            continue;
        }
        std::sort(group.notes.begin(), group.notes.end(),
                  [](const TabNote& left, const TabNote& right) {
                      return left.string < right.string;
                  });
        TabColumn column;
        const double center_x = group.center_sum / group.count;
        column.x_ratio = image_width > 0
                             ? static_cast<float>(std::clamp(center_x / image_width, 0.0, 1.0))
                             : 0.0f;
        column.notes = std::move(group.notes);
        column.confidence = group.confidence;
        columns.push_back(std::move(column));
    }
    std::stable_sort(columns.begin(), columns.end(),
                     [](const TabColumn& left, const TabColumn& right) {
                         return left.x_ratio < right.x_ratio;
                     });
    return columns;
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
    // !(x > 0) 同时抓住 0、负数和 NaN。deg 是裁片附加信息，context 不重复带。
    if (!(crop.deg > 0.0f)) {
        return measure_failed("invalid deg: " + std::to_string(crop.deg));
    }
    if (context.strings <= 0) {
        return measure_failed("invalid context: strings=" + std::to_string(context.strings));
    }

    MeasureData data;
    data.index = crop.index;
    if (options.enable_ai_review) {
        // AI 审核不在 measure 层接线（M3 恒 false）；显式记录而不是静默忽略。
        data.warnings.push_back(
            {"ai_review_unsupported", "AI review is not wired in M3", std::nullopt});
    }

    const detail::LineGeometry geometry =
        detail::check_line_geometry(crop.image, crop.tab_lines, context);
    if (geometry.status == detail::LineCheck::kFatal) {
        return measure_failed(geometry.reason);
    }
    if (geometry.status == detail::LineCheck::kAbstain) {
        data.abstain = Abstain{geometry.reason};
        return data;
    }

    // TAB 数字块扫描 + 0-9 分类（tab_digits 内部调用 tab_glyphs）。
    const detail::TabScan scan =
        detail::scan_tab_digits(crop.image, crop.tab_lines, context, options);
    if (!scan.reason.empty()) {
        // 整格不可扫（空白/弦距非法/带太小等）-> abstain，原因码透传。
        data.abstain = Abstain{scan.reason};
        data.warnings.push_back(
            {"tab_scan_unavailable", "tab_digits: " + scan.reason, std::nullopt});
        return data;
    }

    // 证据：每个数字块都留框（可读的带弦号/品数标签，不可读的带原因码），dump/review 直接复用。
    data.evidence.reserve(scan.blocks.size());
    for (const detail::TabBlock& block : scan.blocks) {
        if (block.readable) {
            if (block.mute) {
                data.evidence.push_back({"tab_mute", block.box, block.confidence, "X"});
                continue;
            }
            std::string label = block.tied ? "tie " : "";
            label += string_letter(block.string) + ":" + std::to_string(block.value);
            data.evidence.push_back(
                {block.tied ? "tab_tie" : "tab_digit", block.box, block.confidence, std::move(label)});
        } else if (!block.reason.empty()) {
            data.evidence.push_back({block.reason, block.box, 0.0, "abstain " + block.reason});
        }
    }

    // 空列（休止/多小节格）不是弃权：扫描可用但本格没有数字时 columns 为空、abstain 为空。
    data.columns = group_columns(scan.blocks, scan.spacing, crop.image.width, options.thresholds,
                                 data.evidence);
    return data;
}

common::Json to_json(const MeasureData& data) {
    common::Json json;
    json["index"] = data.index;
    common::Json columns = common::Json::array();
    for (const TabColumn& column : data.columns) {
        common::Json column_json;
        column_json["x_ratio"] = column.x_ratio;
        column_json["confidence"] = column.confidence;
        common::Json notes = common::Json::array();
        for (const TabNote& note : column.notes) {
            notes.push_back(common::Json{{"string", note.string},
                                         {"fret", note.fret},
                                         {"tied", note.tied},
                                         {"mute", note.mute}});
        }
        column_json["notes"] = std::move(notes);
        columns.push_back(std::move(column_json));
    }
    json["columns"] = std::move(columns);
    common::Json evidence = common::Json::array();
    for (const Evidence& item : data.evidence) {
        evidence.push_back(common::Json{{"kind", item.kind},
                                        {"box", rect_json(item.box)},
                                        {"label", item.label},
                                        {"confidence", item.confidence}});
    }
    json["evidence"] = std::move(evidence);
    if (data.abstain.has_value()) {
        json["abstain"] = common::Json{{"reason", data.abstain->reason}};
    } else {
        json["abstain"] = nullptr;
    }
    common::Json warnings = common::Json::array();
    for (const Warning& warning : data.warnings) {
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
    json["summary"] = common::Json{{"cells", summary.cells},
                                   {"columns", summary.columns},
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
                         return left->index < right->index;
                     });
    common::Json measures = common::Json::array();
    for (const MeasureData* data : sorted) {
        measures.push_back(to_json(*data));
    }
    json["measures"] = std::move(measures);
    return json;
}

}  // namespace aiaomr::measure
