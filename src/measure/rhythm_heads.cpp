// 符头候选：连通域逐行取"行跨度带"（符头总比符干宽），再用宽度/高度/宽高比/填充率/
// 中心白孔判实心 vs 空心。不依赖模板库（旧版用 NCC 模板；这里用形状统计，判不准不猜）。
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include "internal/rhythm_raster.hpp"
#include "rhythm_internal.hpp"

namespace aiaomr::measure::detail {

namespace rt = rhythm;

namespace {

// 逐行跨度带：一行墨迹的左右跨度落在 [min_span, max_span] 视为"符头行"；相邻符头行
// （允许谱线擦除造成的小间隙）合成一个候选带。
std::vector<Rect> head_row_bands(const rt::Component& component, double deg) {
    std::vector<Rect> bands;
    const int min_span = std::max(2, round_to_int(rt::kHeadRowSpanMinDeg * deg));
    const int max_span = std::max(min_span + 1, round_to_int(rt::kHeadRowSpanMaxDeg * deg));
    const int gap_tolerance = std::max(1, round_to_int(rt::kHeadFragmentGapDeg * deg));
    const int rows = component.height();
    std::vector<int> left_spans(static_cast<std::size_t>(rows), -1);
    std::vector<int> right_spans(static_cast<std::size_t>(rows), -1);
    for (int y = 0; y < rows; ++y) {
        int left = 0;
        int right = 0;
        if (component.row_span(component.y0 + y, left, right)) {
            left_spans[static_cast<std::size_t>(y)] = left;
            right_spans[static_cast<std::size_t>(y)] = right;
        }
    }
    std::vector<std::pair<int, int>> groups;
    int start = -1;
    int last_wide = -1;
    for (int y = 0; y < rows; ++y) {
        if (left_spans[static_cast<std::size_t>(y)] < 0) {
            continue;
        }
        const int span =
            right_spans[static_cast<std::size_t>(y)] - left_spans[static_cast<std::size_t>(y)] + 1;
        if (span < min_span || span > max_span) {
            continue;
        }
        if (start < 0) {
            start = y;
        } else if (y - last_wide - 1 > gap_tolerance) {
            groups.emplace_back(start, last_wide);
            start = y;
        }
        last_wide = y;
    }
    if (start >= 0) {
        groups.emplace_back(start, last_wide);
    }
    for (const auto& group : groups) {
        int x_left = component.x1;
        int x_right = component.x0;
        for (int y = group.first; y <= group.second; ++y) {
            if (left_spans[static_cast<std::size_t>(y)] < 0) {
                continue;
            }
            x_left = std::min(x_left, left_spans[static_cast<std::size_t>(y)]);
            x_right = std::max(x_right, right_spans[static_cast<std::size_t>(y)]);
        }
        bands.emplace_back(x_left, component.y0 + group.first, x_right - x_left + 1,
                           group.second - group.first + 1);
    }
    return bands;
}

// 符头行跨度是单峰平滑的（椭圆：中间最宽、上下渐窄）；休止字形/印刷数字的行跨度
// 会忽宽忽窄。宽容差只吸收抗锯齿与擦线缺口。
bool unimodal_spans(const rt::Component& component, int first_row, int last_row, double deg) {
    const int tolerance = std::max(2, round_to_int(0.06 * deg));
    std::vector<int> spans;
    spans.reserve(static_cast<std::size_t>(last_row - first_row + 1));
    for (int y = first_row; y <= last_row; ++y) {
        int left = 0;
        int right = 0;
        if (!component.row_span(component.y0 + y, left, right)) {
            continue;
        }
        spans.push_back(right - left + 1);
    }
    if (spans.size() < 3) {
        return false;
    }
    std::size_t peak = 0;
    for (std::size_t index = 1; index < spans.size(); ++index) {
        if (spans[index] > spans[peak]) {
            peak = index;
        }
    }
    for (std::size_t index = 0; index < peak; ++index) {
        if (spans[index] > spans[index + 1] + tolerance) {
            return false;
        }
    }
    for (std::size_t index = peak; index + 1 < spans.size(); ++index) {
        if (spans[index + 1] > spans[index] + tolerance) {
            return false;
        }
    }
    return true;
}

}  // namespace

std::vector<HeadCandidate> detect_heads(const rt::BinaryImage& no_lines,
                                        const StaffContext& staff) {
    std::vector<HeadCandidate> heads;
    // 先合并被擦谱线切开的上下碎片：低 deg（视频尺度 deg≈24）时符头坐在线上，擦 5 行会把
    // 一个 18 px 的符头切成 9 px 的两半，单独一半达不到高度下限。
    std::vector<rt::Component> raw = rt::connected_components(no_lines, staff.head_band);
    std::vector<rt::Component> filtered;
    filtered.reserve(raw.size());
    for (rt::Component& component : raw) {
        if (component.area < 4) {
            continue;
        }
        filtered.push_back(std::move(component));
    }
    std::vector<rt::Component> components = merge_fragments(
        std::move(filtered), rt::kHeadFragmentOverlapRatio,
        px_of(rt::kHeadFragmentGapDeg, staff.deg),
        round_to_int(rt::kHeadWidthMaxDeg * staff.deg),
        round_to_int(rt::kHeadHeightMaxDeg * staff.deg));
    const double min_width = rt::kHeadWidthMinDeg * staff.deg;
    const double max_width = rt::kHeadWidthMaxDeg * staff.deg;
    const double min_height = rt::kHeadHeightMinDeg * staff.deg;
    const double max_height = rt::kHeadHeightMaxDeg * staff.deg;
    const double min_area = rt::kHeadMinAreaDeg2 * staff.deg * staff.deg;
    for (const rt::Component& component : components) {
        const std::vector<Rect> bands = head_row_bands(component, staff.deg);
        for (const Rect& box : bands) {
            const int first_row = box.y - component.y0;
            const int last_row = box.y1() - 1 - component.y0;
            if (!unimodal_spans(component, first_row, last_row, staff.deg)) {
                continue;
            }
            const double width = static_cast<double>(box.width);
            const double height = static_cast<double>(box.height);
            const double aspect = width / std::max(height, 1e-6);
            if (width < min_width || width > max_width || height < min_height ||
                height > max_height) {
                continue;
            }
            // 符头是椭圆，总是比高略宽（w/h 1.2-1.8）；纵向长条是符干/符尾/临时记号。
            if (aspect < rt::kHeadAspectMin || aspect > rt::kHeadAspectMax) {
                continue;
            }
            if (static_cast<double>(box.area()) < min_area) {
                continue;
            }
            const double fill = component_fill_in_box(component, box, staff);
            if (fill < rt::kHeadMinFill) {
                continue;
            }
            double center_fill = 1.0;
            bool filled = false;
            if (fill >= rt::kHeadFillMin) {
                filled = true;
            } else {
                center_fill = center_ink_fraction(component, box, rt::kHeadHoleWindowRatio, staff);
                if (center_fill > rt::kHeadHoleFillMax) {
                    continue;
                }
            }
            HeadCandidate head;
            head.box = box;
            head.filled = filled;
            head.confidence = filled ? 0.90 : 0.80;
            if (center_fill < 0.15) {
                head.confidence += 0.05;
            }
            const bool clipped = box.y <= 1 || box.y1() >= staff.height - 1 || box.x <= 1 ||
                                 box.x1() >= staff.width - 1;
            if (clipped) {
                head.confidence = std::min(head.confidence, 0.55);
            }
            heads.push_back(head);
        }
    }
    // 自适应字号：同一裁片里符头尺寸一致，明显偏矮/偏窄的候选是八分休止的钩、横梁
    // 碎片之类（全音符比实心符头宽，但不会更矮，所以只卡下限）。
    if (static_cast<int>(heads.size()) >= rt::kHeadAdaptiveMinCount) {
        std::vector<int> heights;
        std::vector<int> widths;
        heights.reserve(heads.size());
        widths.reserve(heads.size());
        for (const HeadCandidate& head : heads) {
            heights.push_back(head.box.height);
            widths.push_back(head.box.width);
        }
        std::sort(heights.begin(), heights.end());
        std::sort(widths.begin(), widths.end());
        const double median_height = static_cast<double>(heights[heights.size() / 2]);
        const double median_width = static_cast<double>(widths[widths.size() / 2]);
        std::vector<HeadCandidate> kept;
        kept.reserve(heads.size());
        for (const HeadCandidate& head : heads) {
            if (static_cast<double>(head.box.height) < rt::kHeadSizeMinRatio * median_height) {
                continue;
            }
            if (static_cast<double>(head.box.width) < rt::kHeadWidthMinRatio * median_width) {
                continue;
            }
            kept.push_back(head);
        }
        heads = std::move(kept);
    }
    std::sort(heads.begin(), heads.end(),
              [](const HeadCandidate& left, const HeadCandidate& right) {
                  return rect_center_x(left.box) < rect_center_x(right.box);
              });
    return heads;
}

}  // namespace aiaomr::measure::detail
