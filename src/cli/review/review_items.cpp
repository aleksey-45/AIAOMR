#include "review_internal.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::cli::review_detail {

std::string label_for_rest(const measure::StaffRest& rest) {
    // review 标签只写时值：r1/r2/r4/r8/r16/r32/r64（分母=时值）；线位/整小节由框与
    // 底图表达，不把内部 line_index/full_bar 塞进标签。附点保留 `.`，因为它是时值的一部分。
    const char* name = "?";
    switch (rest.kind) {
    case measure::RestKind::kWhole:
        name = "1";
        break;
    case measure::RestKind::kHalf:
        name = "2";
        break;
    case measure::RestKind::kQuarter:
        name = "4";
        break;
    case measure::RestKind::kEighth:
        name = "8";
        break;
    case measure::RestKind::kSixteenth:
        name = "16";
        break;
    case measure::RestKind::kThirtySecond:
        name = "32";
        break;
    case measure::RestKind::kSixtyFourth:
        name = "64";
        break;
    case measure::RestKind::kUnknown:
        name = "?";
        break;
    }
    std::string label = "r" + std::string(name);
    const int dots = rest.dot_count > 0 ? rest.dot_count : (rest.dotted ? 1 : 0);
    label.append(static_cast<std::string::size_type>(dots), '.');
    return label;
}

namespace {

// 证据标签来自 measure 层（"slide intoFromBelow G:3"）；review 用短方向词，
// 避免把内部枚举名画到图上。
std::string compact_slide_label(std::string_view label) {
    struct Replacement {
        std::string_view from;
        std::string_view to;
    };
    static constexpr Replacement kReplacements[] = {
        {"intoFromBelow", "up"},  {"intoFromAbove", "down"}, {"outUpwards", "up"},
        {"outDownwards", "down"}, {"shiftSlideTo", "shift"}, {"legatoSlideTo", "legato"},
    };
    std::string out(label);
    for (const Replacement& replacement : kReplacements) {
        const std::size_t pos = out.find(replacement.from);
        if (pos != std::string::npos) {
            out.replace(pos, replacement.from.size(), replacement.to);
            break;
        }
    }
    return out;
}

} // namespace

common::Rect offset_rect(const common::Rect& box, const common::Rect& frame) {
    return common::Rect{box.x + frame.x, box.y + frame.y, box.width, box.height};
}

namespace {

common::Rect head_review_box(const measure::NoteHead& head, int dx, int dy) {
    return offset_rect(head.box, common::Rect{dx, dy, 0, 0});
}

const char* flag_color(int hook_index) {
    static constexpr const char* kColors[] = {"#F48FB1", "#E91E63", "#AB47BC"};
    const int index = std::clamp(hook_index - 1, 0, 2);
    return kColors[index];
}

} // namespace

// 多 staff 行（如钢琴双谱表）的符号在 measure 层已换算回整格裁片坐标。
// 行可读 = staff 行、>=2 条线且行框可用（local_box 非空；像素在窗口 MeasureCropImages 里）。
int count_staff_rows(const skeleton::MeasureCrop& crop) {
    int count = 0;
    for (const skeleton::MeasureRow& row : crop.rows) {
        if (row.kind == skeleton::RowKind::kStaff && !row.local_box.empty() &&
            row.lines.size() >= 2) {
            ++count;
        }
    }
    return count;
}

common::ReviewItem head_review_item(const measure::NoteHead& head, double deg, int dx, int dy) {
    common::ReviewItem item;
    item.kind = "staff_ellipse";
    item.color = "#FF00FF";
    item.label = "";
    item.bbox = head_review_box(head, dx, dy);
    item.confidence = head.confidence;
    if (deg > 0.0 && head.ellipse_width_deg > 0.0f && head.ellipse_height_deg > 0.0f) {
        // 直接画匹配模板的椭圆（全轴长），不再用 head.box 反解；box 只用于定位/标注。
        item.ellipse_axes = common::PointF{static_cast<float>(head.ellipse_width_deg * deg),
                                           static_cast<float>(head.ellipse_height_deg * deg)};
        item.angle_deg = head.ellipse_angle_deg;
    } else {
        item.ellipse_axes =
            common::PointF{static_cast<float>(head.box.width), static_cast<float>(head.box.height)};
        item.angle_deg = head.angle_deg;
    }
    return item;
}

common::ReviewItem flag_review_item(const measure::FlagMark& flag, int dx, int dy,
                                    std::optional<double> confidence) {
    common::ReviewItem item;
    item.kind = "flag";
    item.color = flag_color(flag.hook_index);
    item.confidence = confidence;
    item.polyline = flag.centerline;
    for (common::PointF& point : *item.polyline) {
        point.x += static_cast<float>(dx);
        point.y += static_cast<float>(dy);
    }
    if (!flag.ink.empty()) {
        item.points = flag.ink;
        for (common::PointF& point : *item.points) {
            point.x += static_cast<float>(dx);
            point.y += static_cast<float>(dy);
        }
    }
    // bbox 必须由平移后的几何算（flag.box 是 staff_image 坐标，不能直接当页面坐标）；
    // 优先用墨迹点，其次中心线，最后才用平移后的 box 兜底。
    std::vector<common::PointF> extents;
    if (item.points.has_value()) {
        extents = *item.points;
    } else if (!item.polyline->empty()) {
        extents = *item.polyline;
    }
    common::Rect bbox = offset_rect(flag.box, common::Rect{dx, dy, 0, 0});
    if (!extents.empty()) {
        float min_x = extents.front().x;
        float max_x = min_x;
        float min_y = extents.front().y;
        float max_y = min_y;
        for (const common::PointF& point : extents) {
            min_x = std::min(min_x, point.x);
            max_x = std::max(max_x, point.x);
            min_y = std::min(min_y, point.y);
            max_y = std::max(max_y, point.y);
        }
        bbox =
            common::Rect{static_cast<int>(std::lround(min_x)), static_cast<int>(std::lround(min_y)),
                         std::max(1, static_cast<int>(std::lround(max_x - min_x))),
                         std::max(1, static_cast<int>(std::lround(max_y - min_y)))};
    }
    item.bbox = bbox;
    return item;
}
common::ReviewItem beam_review_item(const measure::BeamMark& beam, int dx, int dy,
                                    std::optional<double> confidence) {
    common::ReviewItem item;
    item.kind = "beam";
    item.color = "#C77DFF";
    item.confidence = confidence;
    item.quad = beam.quad;
    float min_x = beam.quad[0].x + static_cast<float>(dx);
    float max_x = min_x;
    float min_y = beam.quad[0].y + static_cast<float>(dy);
    float max_y = min_y;
    for (common::PointF& point : *item.quad) {
        point.x += static_cast<float>(dx);
        point.y += static_cast<float>(dy);
        min_x = std::min(min_x, point.x);
        max_x = std::max(max_x, point.x);
        min_y = std::min(min_y, point.y);
        max_y = std::max(max_y, point.y);
    }
    item.bbox =
        common::Rect{static_cast<int>(std::lround(min_x)), static_cast<int>(std::lround(min_y)),
                     std::max(1, static_cast<int>(std::lround(max_x - min_x))),
                     std::max(1, static_cast<int>(std::lround(max_y - min_y)))};
    return item;
}
common::Rect padded_rect(const common::Rect& box, const common::Rect& frame, float deg) {
    const int pad = std::max(1, static_cast<int>(std::lround(0.1 * static_cast<double>(deg))));
    return common::Rect{box.x + frame.x - pad, box.y + frame.y - pad, box.width + pad * 2,
                        box.height + pad * 2};
}

// tab_slide 证据：box/points 都是 TAB 裁片坐标，按 measure 阶段 tab_box 偏移平移到页面坐标；
// 折线点少于 2 个时只留 bbox（review_annotations 退化为框）。
common::ReviewItem slide_review_item(const measure::Evidence& evidence, const common::Rect& frame) {
    common::ReviewItem item;
    item.kind = "slide";
    item.color = "#FFD400"; // 滑音/斜线统一黄色，便于和紫色横梁区分
    item.label = compact_slide_label(evidence.label);
    item.bbox = offset_rect(evidence.box, frame);
    if (evidence.points.size() >= 2) {
        std::vector<common::PointF> points;
        points.reserve(evidence.points.size());
        for (const common::PointF& point : evidence.points) {
            points.push_back(common::PointF{point.x + static_cast<float>(frame.x),
                                            point.y + static_cast<float>(frame.y)});
        }
        item.polyline = std::move(points);
    }
    return item;
}
// tie/slur 弧：staff.json connectors 的 box/points 都是裁片坐标，按 staff 阶段偏移平移；
// 折线点少于 2 个时只留 bbox（review_annotations 退化为框）。颜色按弧类型固定，label 为空。
common::ReviewItem connector_review_item(const measure::ConnectorMark& connector, int dx, int dy) {
    const bool slur = connector.kind == "slur";
    common::ReviewItem item;
    item.kind = slur ? "staff_slur" : "staff_tie";
    item.color = "#FFD400"; // tie/slur 弧统一黄色
    item.label = "";
    item.bbox = offset_rect(connector.box, common::Rect{dx, dy, 0, 0});
    if (connector.points.size() >= 2) {
        std::vector<common::PointF> points;
        points.reserve(connector.points.size());
        for (const common::PointF& point : connector.points) {
            points.push_back(
                common::PointF{point.x + static_cast<float>(dx), point.y + static_cast<float>(dy)});
        }
        item.polyline = std::move(points);
    }
    return item;
}
common::ReviewItem staff_slide_review_item(const measure::StaffSlide& slide, int dx, int dy) {
    common::ReviewItem item;
    // 与 TAB 旁的 `slide`（kind=slide）区分：staff 侧滑线是五线谱墨迹符号。
    item.kind = "staff_slide";
    item.color = "#FFD400";
    item.label = "";
    item.bbox = offset_rect(slide.box, common::Rect{dx, dy, 0, 0});
    if (slide.points.size() >= 2) {
        std::vector<common::PointF> points;
        points.reserve(slide.points.size());
        for (const common::PointF& point : slide.points) {
            points.push_back(
                common::PointF{point.x + static_cast<float>(dx), point.y + static_cast<float>(dy)});
        }
        item.polyline = std::move(points);
    }
    return item;
}

// 行重排后的坐标平移：bbox 与全部几何折线/多边形一起平移。
void translate_review_item(common::ReviewItem& item, int dx, int dy) {
    item.bbox.x += dx;
    item.bbox.y += dy;
    const auto shift_points = [dx, dy](std::vector<common::PointF>& points) {
        for (common::PointF& point : points) {
            point.x += static_cast<float>(dx);
            point.y += static_cast<float>(dy);
        }
    };
    if (item.quad.has_value()) {
        for (common::PointF& point : *item.quad) {
            point.x += static_cast<float>(dx);
            point.y += static_cast<float>(dy);
        }
    }
    if (item.polyline.has_value()) {
        shift_points(*item.polyline);
    }
    if (item.points.has_value()) {
        shift_points(*item.points);
    }
}

// 页级标注 / 接缝线夹到目标行矩形内再平移（接缝线宽=页宽，按行裁到行宽），
// 保证 item 数量 1:1 不变、又不会在图外画出巨大的框。
void clamp_item_to_band(common::ReviewItem& item, const common::Rect& band) {
    const int right = band.x + band.width;
    const int bottom = band.y + band.height;
    const int x0 = std::clamp(item.bbox.x, band.x, std::max(band.x, right - 1));
    const int x1 = std::max(std::min(item.bbox.x + item.bbox.width, right), x0 + 1);
    const int y0 = std::clamp(item.bbox.y, band.y, std::max(band.y, bottom - 1));
    const int y1 = std::max(std::min(item.bbox.y + item.bbox.height, bottom), y0 + 1);
    item.bbox = common::Rect{x0, y0, x1 - x0, y1 - y0};
}

} // namespace aiaomr::cli::review_detail
