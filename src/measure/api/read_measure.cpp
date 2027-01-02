#include "../internal.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../tab/tab_digits.hpp"
#include "../tab/tab_slides.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

// M3-TAB：TAB 线位校验 → 数字块扫描/分类（tab_digits + common/glyph_match）→ 滑音斜线检测
// （tab_slides）→ 按 x 分组为 TabColumn → 证据。节奏/时值/对齐不在本层；判不准给
// Abstain/原因码，不猜品位。
// 本 TU 做 read_measure 编排与 TAB 单格装配（滑音绑定、列分组）；裁片输入见 crop_input.cpp、
// JSON 见 json.cpp。

namespace aiaomr::measure::detail {

// 一个数字块左右两侧的滑音（同侧最多一条）。mark_* 是 TabSlideBinding::slides 的下标，
// -1 = 该侧没有滑音；group_columns 填进对应 TabNote 并 push 证据。
struct TabBlockSlides {
    std::optional<SlideKind> in;
    std::optional<SlideKind> out;
    int mark_in{-1};
    int mark_out{-1};
};

// 一个 cell 的滑音结果：slides 是已接受的斜线，block_slides 按数字块下标对齐。
// 用下标而不是指针，避免 slides 容器回填后悬空。
struct TabSlideBinding {
    std::vector<TabSlide> slides;
    std::vector<TabBlockSlides> block_slides;
};

namespace {

// 同一列内同弦出现两个品数：不猜哪个是弹响，丢弃后出现者并留原因码。
constexpr const char* kDuplicateString = "duplicate_string";

int block_center_x2(const TabBlock& block) {
    return block.box.x * 2 + block.box.width;
}

std::string slide_value(const TabBlock& block) {
    return block.mute ? "X" : std::to_string(block.value);
}

// M-79：把 cell 的 TAB 图与左右邻域条横向拼接，只给 slide 检测用（跨小节线斜线）。
// 返回拼接图；left_width 为左侧条宽度（无邻域时为 0，调用方仍用原图）。
common::Image extended_slide_image(const common::Image& image, const common::Image& left,
                                   const common::Image& right, int* left_width) {
    *left_width = left.empty() ? 0 : left.width;
    const int right_width = right.empty() ? 0 : right.width;
    if (*left_width <= 0 && right_width <= 0) {
        return {};
    }
    common::Image extended;
    extended.width = image.width + *left_width + right_width;
    extended.height = image.height;
    extended.channels = image.channels;
    extended.pixels.assign(static_cast<std::size_t>(extended.width) *
                               static_cast<std::size_t>(extended.height) *
                               static_cast<std::size_t>(extended.channels),
                           255);
    const auto row_bytes = [](const common::Image& img) {
        return static_cast<std::size_t>(img.width) * static_cast<std::size_t>(img.channels);
    };
    const std::size_t out_stride = row_bytes(extended);
    const std::size_t img_stride = row_bytes(image);
    const std::size_t left_stride = left.empty() ? 0 : row_bytes(left);
    const std::size_t right_stride = right.empty() ? 0 : row_bytes(right);
    for (int y = 0; y < image.height; ++y) {
        uint8_t* dst = extended.pixels.data() + static_cast<std::size_t>(y) * out_stride;
        if (!left.empty() && y < left.height) {
            std::memcpy(dst, left.pixels.data() + static_cast<std::size_t>(y) * left_stride,
                        left_stride);
        }
        std::memcpy(dst + static_cast<std::size_t>(*left_width) * image.channels,
                    image.pixels.data() + static_cast<std::size_t>(y) * img_stride, img_stride);
        if (!right.empty() && y < right.height) {
            std::memcpy(
                dst + (static_cast<std::size_t>(*left_width) + image.width) * image.channels,
                right.pixels.data() + static_cast<std::size_t>(y) * right_stride, right_stride);
        }
    }
    return extended;
}

// M-79：把“本格 + 左右邻域”扩展图的检测结果并回本格结果。落在邻域条里的只接受仍贴着
// 本格左/右缘的斜线（截断斜线），避免邻格内部滑线被误绑到本格 block（bar20 回归防护）。
void merge_margin_slides(const skeleton::MeasureInput& crop, const common::Image& image,
                         const TabScan& scan, const ReadOptions& options,
                         std::vector<TabSlide>& slides) {
    int left_width = 0;
    const common::Image extended =
        extended_slide_image(image, crop.slide_margin_left, crop.slide_margin_right, &left_width);
    if (extended.empty()) {
        return;
    }
    // 扩展图坐标 = 左侧邻域宽 + 本格坐标；线位/块框先整体右移，检测后再映射回来。
    std::vector<float> lines = crop.tab_lines;
    for (float& line : lines) {
        line += static_cast<float>(left_width);
    }
    std::vector<TabBlock> shifted_blocks = scan.blocks;
    for (TabBlock& block : shifted_blocks) {
        block.box.x += left_width;
        for (common::Rect& glyph : block.glyph_boxes) {
            glyph.x += left_width;
        }
    }
    std::vector<TabSlide> extra =
        detect_tab_slides(extended, lines, shifted_blocks, scan.spacing, options.thresholds);
    for (TabSlide& slide : extra) {
        slide.box.x -= left_width;
        for (common::PointF& point : slide.ink) {
            point.x -= static_cast<float>(left_width);
        }
        // 扩展图检出的斜线分两类：
        // - 映射回本格后完全落在本格图内：墨迹属于本格，base 图漏检是 HoughLinesP 概率采样
        //   的随机性（同像素、不同图宽会得到不同线段），直接接受；
        // - 落在左/右邻域条里：只接受仍与本格边界带相交的截断斜线；完全在邻域且离边界
        //   >2px 的邻格内部滑线不接受（M-79 行为，防 bar20 类误绑）。
        if (!margin_slide_accepted(slide.box, image.width)) {
            continue;
        }
        bool replaced = false;
        for (TabSlide& existing : slides) {
            if (existing.block_index == slide.block_index &&
                existing.side_left == slide.side_left) {
                if (slide.length_deg > existing.length_deg) {
                    existing = slide;
                }
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            slides.push_back(std::move(slide));
        }
    }
}

} // namespace

std::string string_letter(int number) {
    // 4 弦贝斯按用户约定：4=G, 3=D, 2=A, 1=E。
    switch (number) {
    case 4:
        return "G";
    case 3:
        return "D";
    case 2:
        return "A";
    case 1:
        return "E";
    default:
        return "s" + std::to_string(number);
    }
}

std::vector<TabColumn> group_columns(const std::vector<TabBlock>& blocks, double spacing,
                                     int image_width, const MeasureThresholds& thresholds,
                                     const TabSlideBinding& binding,
                                     std::vector<Evidence>& evidence) {
    std::vector<std::size_t> readable;
    readable.reserve(blocks.size());
    for (std::size_t index = 0; index < blocks.size(); ++index) {
        if (blocks[index].readable) {
            readable.push_back(index);
        }
    }
    std::sort(readable.begin(), readable.end(), [&blocks](std::size_t left, std::size_t right) {
        const TabBlock& left_block = blocks[left];
        const TabBlock& right_block = blocks[right];
        if (block_center_x2(left_block) != block_center_x2(right_block)) {
            return block_center_x2(left_block) < block_center_x2(right_block);
        }
        return left_block.string < right_block.string;
    });

    struct Group {
        double center_sum{0.0};
        int count{0};
        std::vector<TabNote> notes;
        double confidence{1.0};
    };
    const double max_gap = std::max(0.0, thresholds.columns.chord_gap_deg) * spacing;
    std::vector<Group> groups;
    for (const std::size_t index : readable) {
        const TabBlock& block = blocks[index];
        const double center_x = block.box.x + block.box.width / 2.0;
        const bool same_column =
            !groups.empty() && center_x - groups.back().center_sum / groups.back().count <= max_gap;
        if (!same_column) {
            groups.push_back(Group{});
        }
        Group& group = groups.back();
        const bool duplicate =
            std::any_of(group.notes.begin(), group.notes.end(),
                        [&block](const TabNote& note) { return note.string == block.string; });
        if (duplicate) {
            evidence.push_back(
                {kDuplicateString, block.box, 0.0, "abstain " + std::string(kDuplicateString)});
            continue;
        }
        const TabBlockSlides& sides = binding.block_slides[index];
        TabNote note{block.string, block.value, block.tied, block.mute};
        note.slide_in = sides.in;
        note.slide_out = sides.out;
        group.notes.push_back(std::move(note));
        group.center_sum += center_x;
        ++group.count;
        group.confidence = std::min(group.confidence, block.confidence);
        // 同块左/右各最多一条；label 形如 "slide intoFromBelow A:2"（弦字母 + 品数）。
        const auto push_slide = [&](const std::optional<SlideKind>& kind, int mark_index) {
            if (!kind.has_value() || mark_index < 0 ||
                mark_index >= static_cast<int>(binding.slides.size())) {
                return;
            }
            const TabSlide& mark = binding.slides[static_cast<std::size_t>(mark_index)];
            evidence.push_back({"tab_slide", mark.box, 0.0,
                                "slide " + std::string(slide_kind_name(*kind)) + " " +
                                    string_letter(block.string) + ":" + slide_value(block),
                                mark.ink});
        };
        push_slide(sides.in, sides.mark_in);
        push_slide(sides.out, sides.mark_out);
    }

    std::vector<TabColumn> columns;
    columns.reserve(groups.size());
    for (Group& group : groups) {
        if (group.notes.empty()) {
            continue;
        }
        std::sort(
            group.notes.begin(), group.notes.end(),
            [](const TabNote& left, const TabNote& right) { return left.string < right.string; });
        TabColumn column;
        const double center_x = group.center_sum / group.count;
        column.x_ratio = image_width > 0
                             ? static_cast<float>(std::clamp(center_x / image_width, 0.0, 1.0))
                             : 0.0f;
        column.notes = std::move(group.notes);
        column.confidence = group.confidence;
        columns.push_back(std::move(column));
    }
    std::stable_sort(
        columns.begin(), columns.end(),
        [](const TabColumn& left, const TabColumn& right) { return left.x_ratio < right.x_ratio; });
    return columns;
}

// 滑音检测 + 绑定（M-79）：纯几何，必须在数字块确定之后、分组之前跑；先跑本格原图，
// 再用“本格 + 左右邻域条”扩展图补跨 cell 边界的斜线，映射回本格后只接受贴边的截断斜线。
// 返回按 scan.blocks 下标对齐的绑定（同块同侧最多一条，检测器已保证）。
TabSlideBinding detect_block_slides(const skeleton::MeasureInput& crop, const common::Image& image,
                                    const TabScan& scan, const ReadOptions& options) {
    TabSlideBinding binding;
    // 先跑本格原图（保持既有输出/行为），再用邻域扩展图补“跨 cell 边界”的滑线。
    // base 检测直接复用 scan_tab_digits 已算好的同口径 band ink（同一 (min+max)/2 阈值与
    // TAB 带），跳过 detect_tab_slides 里的整图 min/max 扫描与 band ink 重建；band 缺失时
    // （手工构造的 TabScan/测试）退回旧路径。
    const bool band_reusable =
        !scan.band_ink.empty() && scan.band_height > 2 &&
        scan.band_ink.size() ==
            static_cast<std::size_t>(image.width) * static_cast<std::size_t>(scan.band_height);
    if (band_reusable) {
        binding.slides =
            detect_slides_in_ink(scan.band_ink, image.width, scan.band_height, scan.band_top,
                                 scan.blocks, scan.spacing, options.thresholds.tab_slides);
    } else {
        binding.slides =
            detect_tab_slides(image, crop.tab_lines, scan.blocks, scan.spacing, options.thresholds);
    }
    merge_margin_slides(crop, image, scan, options, binding.slides);

    binding.block_slides.resize(scan.blocks.size());
    for (std::size_t index = 0; index < binding.slides.size(); ++index) {
        const TabSlide& slide = binding.slides[index];
        if (slide.block_index < 0 ||
            slide.block_index >= static_cast<int>(binding.block_slides.size())) {
            continue;
        }
        const std::optional<SlideKind> kind = slide_kind_for(slide.side_left, slide.up);
        if (!kind.has_value()) {
            continue;
        }
        // 括号连音块 `(3)` 的括号本身是斜弧，会被 Hough 当滑线：括号块上的“斜线”不算滑音。
        if (scan.blocks[static_cast<std::size_t>(slide.block_index)].tied) {
            continue;
        }
        TabBlockSlides& sides = binding.block_slides[static_cast<std::size_t>(slide.block_index)];
        if (slide.side_left) {
            if (!sides.in.has_value()) {
                sides.in = kind;
                sides.mark_in = static_cast<int>(index);
            }
        } else if (!sides.out.has_value()) {
            sides.out = kind;
            sides.mark_out = static_cast<int>(index);
        }
    }
    return binding;
}

} // namespace aiaomr::measure::detail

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

Result<MeasureData> read_measure(const skeleton::MeasureInput& crop, const MeasureContext& context,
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

    // TAB 数字块扫描 + 0-9 分类（tab_digits → blocks 调 common/glyph_match）。
    const detail::TabScan scan = detail::scan_tab_digits(image, crop.tab_lines, context, options);
    if (!scan.reason.empty()) {
        // 整格不可扫（空白/弦距非法/带太小等）-> abstain，原因码透传。
        data.abstain = Abstain{scan.reason};
        data.warnings.push_back(
            {"tab_scan_unavailable", "tab_digits: " + scan.reason, std::nullopt});
        return data;
    }

    // TAB 滑音斜线检测 + 按数字块左右侧绑定：纯几何，必须在数字块确定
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
