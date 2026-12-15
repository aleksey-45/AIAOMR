#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::common::detail {

namespace {

// 所有已知 item.kind 的唯一清单（渲染分派 + annotations 校验）：未知 kind 在 write_review
// 直接报错，而不是静默退化成只画 label。新增 kind 必须同时登记在这里。
constexpr std::string_view kKnownKinds[] = {
    // 有专门画法的 kind
    "mask",
    "seam",
    "abstain",
    "failure",
    "dropped_frame",
    "flag",
    "beam",
    "staff_box",
    "staff_ellipse",
    "glyph",
    "rest_hook",
    "staff_line",
    "ink",
    "rest",
    "tab_digit",
    "tab_mute",
    "tie",
    "slide",
    "staff_tie",
    "staff_slur",
    "staff_slide",
    "content",
    "crop",
    "measure",
    "system",
    "signature",
    "signature_clef",
    "signature_key",
    "signature_time",
    "time_signature",
    // 只画标签 / 纯定位的 kind（无框；留作图例与 annotations 语义）
    "row_label",
    "printed_number",
    "excluded_header",
    "head",
    "stem",
    "dot",
    "note_mapping",
};

} // namespace

bool review_item_kind_known(std::string_view kind) {
    for (const std::string_view known : kKnownKinds) {
        if (known == kind) {
            return true;
        }
    }
    return false;
}

void draw_item(cv::Mat& canvas, const ReviewItem& item) {
    const cv::Scalar color = parse_hex_color(item.color);
    const int thickness = line_width_for(canvas);
    const cv::Rect box(item.bbox.x, item.bbox.y, item.bbox.width, item.bbox.height);
    const cv::Rect clipped = box & cv::Rect(0, 0, canvas.cols, canvas.rows);
    const bool has_box = !clipped.empty();

    if (item.kind == "mask") {
        if (has_box) {
            draw_filled_rect(canvas, clipped, color, 0.30);
            cv::rectangle(canvas, clipped, color, 1, cv::LINE_AA);
        }
    } else if (item.kind == "seam") {
        draw_dashed_line(canvas, cv::Point(clipped.x, clipped.y),
                         cv::Point(clipped.br().x, clipped.y), color, std::max(2, thickness));
    } else if (item.kind == "abstain" || item.kind == "failure") {
        cv::rectangle(canvas, clipped, color, 1, cv::LINE_AA);
        cv::line(canvas, clipped.tl(), clipped.br(), color, 1, cv::LINE_AA);
        cv::line(canvas, cv::Point(clipped.br().x, clipped.y), cv::Point(clipped.x, clipped.br().y),
                 color, 1, cv::LINE_AA);
        draw_text_box(canvas, clipped.x, clipped.y, item.label, color);
    } else if (item.kind == "dropped_frame") {
        cv::rectangle(canvas, clipped, color, 1, cv::LINE_AA);
    } else if (item.kind == "flag" && item.points.has_value()) {
        std::vector<cv::Point> points;
        points.reserve(item.points->size());
        for (const common::PointF& point : *item.points) {
            points.emplace_back(static_cast<int>(std::lround(point.x)),
                                static_cast<int>(std::lround(point.y)));
        }
        tint_points(canvas, points, color, 0.70);
    } else if (item.kind == "flag" && item.polyline.has_value()) {
        std::vector<cv::Point> points;
        points.reserve(item.polyline->size());
        for (const common::PointF& point : *item.polyline) {
            points.emplace_back(static_cast<int>(std::lround(point.x)),
                                static_cast<int>(std::lround(point.y)));
        }
        if (points.size() >= 2) {
            const int radius = std::max(2, std::min(6, item.bbox.width / 3));
            const cv::Rect rect(item.bbox.x, item.bbox.y, item.bbox.width, item.bbox.height);
            tint_ink_near_polyline(canvas, rect, points, radius, color, 0.70);
        }
    } else if (item.kind == "beam" && item.quad.has_value()) {
        std::vector<cv::Point> points;
        points.reserve(item.quad->size());
        for (const common::PointF& point : *item.quad) {
            points.emplace_back(static_cast<int>(std::lround(point.x)),
                                static_cast<int>(std::lround(point.y)));
        }
        if (points.size() >= 2) {
            draw_filled_poly(canvas, points, color, 0.70);
            cv::polylines(canvas, points, true, color, 1, cv::LINE_AA);
        }
    } else if (item.kind == "staff_box") {
        if (has_box) {
            cv::rectangle(canvas, clipped, color, 1, cv::LINE_8);
        }
    } else if (item.kind == "staff_ellipse") {
        if (has_box) {
            const cv::Point center(clipped.x + clipped.width / 2, clipped.y + clipped.height / 2);
            cv::Size axes(std::max(1, clipped.width / 2), std::max(1, clipped.height / 2));
            if (item.ellipse_axes.has_value()) {
                axes = cv::Size(
                    std::max(1, static_cast<int>(std::lround(item.ellipse_axes->x / 2.0f))),
                    std::max(1, static_cast<int>(std::lround(item.ellipse_axes->y / 2.0f))));
            }
            draw_filled_ellipse(canvas, center, axes, item.angle_deg, color, 0.70);
            cv::ellipse(canvas, center, axes, item.angle_deg, 0.0, 360.0, color, 1, cv::LINE_8);
        }
    } else if (item.kind == "glyph" || item.kind == "rest_hook") {
        if (has_box) {
            tint_glyph_ink(canvas, clipped, color);
        }
    } else if (item.kind == "staff_line") {
        // 符干：1 px 细线（中心 x 贯穿 bbox 的 y 范围），不是外接框。
        if (has_box) {
            const int x = clipped.x + clipped.width / 2;
            cv::line(canvas, cv::Point(x, clipped.y), cv::Point(x, clipped.br().y - 1), color, 1,
                     cv::LINE_8);
        }
    } else if (item.kind == "ink") {
        if (has_box) {
            tint_dark_pixels(canvas, clipped, color);
        }
    } else if (item.kind == "rest") {
        if (has_box) {
            tint_glyph_ink(canvas, clipped, color);
            cv::rectangle(canvas, clipped, color, 2, cv::LINE_AA);
            draw_text_box(canvas, clipped.x, clipped.y, item.label, color);
        }
    } else if (item.kind == "tab_digit" || item.kind == "tab_mute") {
        if (has_box) {
            cv::rectangle(canvas, clipped, color, 2, cv::LINE_AA);
            draw_text_box(canvas, clipped.x, clipped.y, item.label, color);
        }
    } else if (item.kind == "tie") {
        // 连音线：2 px 青线，沿 bbox 水平中心贯穿。
        if (has_box) {
            const int y = clipped.y + clipped.height / 2;
            cv::line(canvas, cv::Point(clipped.x, y), cv::Point(clipped.br().x - 1, y), color, 2,
                     cv::LINE_AA);
        }
    } else if (item.kind == "slide") {
        // 滑音斜线：沿检测到的墨迹折线画 2 px 橙线；折线缺失时退化为 bbox 框。
        if (item.polyline.has_value() && item.polyline->size() >= 2) {
            std::vector<cv::Point> points;
            points.reserve(item.polyline->size());
            for (const common::PointF& point : *item.polyline) {
                points.emplace_back(static_cast<int>(std::lround(point.x)),
                                    static_cast<int>(std::lround(point.y)));
            }
            cv::polylines(canvas, points, false, color, 2, cv::LINE_AA);
        } else if (has_box) {
            cv::rectangle(canvas, clipped, color, 2, cv::LINE_AA);
        }
    } else if (item.kind == "staff_tie" || item.kind == "staff_slur" ||
               item.kind == "staff_slide") {
        // staff tie/slur 弧与滑线：颜色由 item.color 决定，沿墨迹折线画 2 px；无折线退化 bbox 框。
        if (item.polyline.has_value() && item.polyline->size() >= 2) {
            std::vector<cv::Point> points;
            points.reserve(item.polyline->size());
            for (const common::PointF& point : *item.polyline) {
                points.emplace_back(static_cast<int>(std::lround(point.x)),
                                    static_cast<int>(std::lround(point.y)));
            }
            cv::polylines(canvas, points, false, color, 2, cv::LINE_AA);
        } else if (has_box) {
            cv::rectangle(canvas, clipped, color, 2, cv::LINE_AA);
        }
    } else if (has_box && (item.kind == "content" || item.kind == "crop" ||
                           item.kind == "measure" || item.kind == "system" ||
                           item.kind == "signature" || item.kind == "signature_clef" ||
                           item.kind == "signature_key" || item.kind == "signature_time")) {
        // 签名字形（谱号/调号/拍号）：1 px 实线框 + 标签（manual_review_spec §1.4）。
        cv::rectangle(canvas, clipped, color, 1, cv::LINE_AA);
    } else if (has_box && item.kind == "time_signature") {
        // 行末 courtesy 拍号：2 px 实线框 + 标签（manual_review_spec §1.4）。
        cv::rectangle(canvas, clipped, color, 2, cv::LINE_AA);
    }

    if (!item.label.empty()) {
        draw_text_box(canvas, item.bbox.x, item.bbox.y, item.label, color);
    }
}

} // namespace aiaomr::common::detail
