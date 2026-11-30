#include "internal.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "../tab/tab_digits.hpp"
#include "aiaomr/measure/api.hpp"

// M3-TAB：TAB 线位校验 → 数字块扫描/分类（tab_digits + tab_glyphs）→ 滑音斜线检测
// （tab_slides）→ 按 x 分组为 TabColumn → 证据。节奏/时值/对齐不在本层；判不准给
// Abstain/原因码，不猜品位。
// 本 TU 只做 read_measure 编排；裁片输入见 crop_input.cpp、滑音绑定见 tab_slide_binding.cpp、
// 列分组见 tab_columns.cpp、JSON 见 json.cpp。

namespace aiaomr::measure {
namespace {

common::Error measure_failed(std::string message) {
    return common::make_error(common::ErrorCode::kMeasureFailed, "measure: " + std::move(message));
}

} // namespace

std::string_view slide_kind_name(SlideKind kind) {
    switch (kind) {
    case SlideKind::kIntoFromAbove:
        return "intoFromAbove";
    case SlideKind::kIntoFromBelow:
        return "intoFromBelow";
    case SlideKind::kOutUpwards:
        return "outUpwards";
    case SlideKind::kOutDownwards:
        return "outDownwards";
    case SlideKind::kShiftSlideTo:
        return "shiftSlideTo";
    case SlideKind::kLegatoSlideTo:
        return "legatoSlideTo";
    }
    return {};
}

Result<MeasureData> read_measure(const skeleton::MeasureCrop& crop, const MeasureContext& context,
                                 const ReadOptions& options) {
    common::Image tab_scratch;
    const common::Image& image = detail::tab_input(crop, tab_scratch);
    if (image.empty()) {
        return measure_failed("empty crop image");
    }
    if (const auto valid = common::validate_image(image); !valid) {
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
    data.time_beats = context.time_beats;
    data.time_beat_type = context.time_beat_type;
    if (options.enable_ai_review) {
        // AI 审核不在 measure 层接线（M3 恒 false）；显式记录而不是静默忽略。
        data.warnings.push_back(
            {"ai_review_unsupported", "AI review is not wired in M3", std::nullopt});
    }

    const detail::LineGeometry geometry =
        detail::check_line_geometry(image, crop.tab_lines, context);
    if (geometry.status == detail::LineCheck::kFatal) {
        return measure_failed(geometry.reason);
    }
    if (geometry.status == detail::LineCheck::kAbstain) {
        // 弦数不一致（裁片 tab_lines vs skeleton meta）：保持 abstain 语义，同时显式告警，
        // 便于在 dump 里区分“真读不出”和“上游弦数不对”。
        data.warnings.push_back({"tab_strings_mismatch",
                                 "crop.tab_lines=" + std::to_string(crop.tab_lines.size()) +
                                     " context.strings=" + std::to_string(context.strings),
                                 std::nullopt});
        data.abstain = Abstain{geometry.reason};
        return data;
    }

    // TAB 数字块扫描 + 0-9 分类（tab_digits 内部调用 tab_glyphs）。
    const detail::TabScan scan = detail::scan_tab_digits(image, crop.tab_lines, context, options);
    if (!scan.reason.empty()) {
        // 整格不可扫（空白/弦距非法/带太小等）-> abstain，原因码透传。
        data.abstain = Abstain{scan.reason};
        data.warnings.push_back(
            {"tab_scan_unavailable", "tab_digits: " + scan.reason, std::nullopt});
        return data;
    }

    // TAB 滑音斜线检测 + 按数字块左右侧绑定（tab_slide_binding）：纯几何，必须在数字块确定
    // 之后、分组之前跑；同块同侧最多一条。
    const detail::TabSlideBinding binding = detail::detect_block_slides(crop, image, scan, options);

    // 证据：每个数字块都留框（可读的带弦号/品数标签，不可读的带原因码），dump/review 直接复用。
    data.evidence.reserve(scan.blocks.size());
    for (const detail::TabBlock& block : scan.blocks) {
        if (block.readable) {
            if (block.mute) {
                data.evidence.push_back({"tab_mute", block.box, block.confidence, "X"});
                continue;
            }
            std::string label = detail::string_letter(block.string);
            if (block.tied) {
                label += ":(" + std::to_string(block.value) + ")";
            } else {
                label += ":" + std::to_string(block.value);
            }
            data.evidence.push_back({block.tied ? "tab_tie" : "tab_digit", block.box,
                                     block.confidence, std::move(label)});
        } else if (!block.reason.empty()) {
            data.evidence.push_back({block.reason, block.box, 0.0, "abstain " + block.reason});
        }
    }

    // 空列（休止/多小节格）不是弃权：扫描可用但本格没有数字时 columns 为空、abstain 为空。
    data.columns = detail::group_columns(scan.blocks, scan.spacing, image.width, options.thresholds,
                                         binding, data.evidence);
    return data;
}

} // namespace aiaomr::measure
