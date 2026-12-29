#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>

#include <opencv2/imgproc.hpp>

namespace aiaomr::common::detail {
namespace {

// 多边形/椭圆 ROI 外扩 2px，覆盖抗锯齿描边；review 渲染机械量，不参与判定。
constexpr int kAabbPad = 2;

// 标签内边距/下划线/省略号：3px/2px 与 2px 下划线沿用旧 draw_text_box 口径。
constexpr int kLabelPadX = 3;
constexpr int kLabelPadY = 2;
constexpr int kLabelUnderline = 2;
constexpr int kLabelMinGap = 4;
constexpr int kLabelThickness = 1;
constexpr double kLabelScaleFactor = 0.9;
constexpr std::string_view kLabelEllipsis = "...";

cv::Size measure_label_text(const std::string& text, double scale) {
    int baseline = 0;
    return cv::getTextSize(text, cv::FONT_HERSHEY_SIMPLEX, scale, kLabelThickness, &baseline);
}

// 超长标签截断：保留尽量长的前缀并追加 "..."。Hershey 字体只支持 ASCII，不用 U+2026。
std::string truncate_label_text(std::string_view label, int max_width, double scale) {
    const std::string full(label);
    if (label.empty() || measure_label_text(full, scale).width <= max_width) {
        return full;
    }
    const std::string ellipsis(kLabelEllipsis);
    for (std::size_t prefix = label.size(); prefix > 0; --prefix) {
        std::string candidate(label.substr(0, prefix));
        candidate += ellipsis;
        if (measure_label_text(candidate, scale).width <= max_width) {
            return candidate;
        }
    }
    return ellipsis;
}

cv::Rect label_background(const cv::Size& text_size, int left, int top) {
    return cv::Rect(left - kLabelPadX, top - kLabelPadY, text_size.width + kLabelPadX * 2,
                    text_size.height + kLabelPadY * 2);
}

int label_overlap_area(const cv::Rect& a, const cv::Rect& b) {
    return (a & b).area();
}

cv::Scalar parse_hex_color_uncached(std::string_view hex) {
    if (!hex.empty() && hex.front() == '#') {
        hex.remove_prefix(1);
    }
    const auto is_hex_digit = [](char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
    };
    if (hex.size() != 6 || !std::all_of(hex.begin(), hex.end(), is_hex_digit)) {
        return cv::Scalar(255, 255, 255);
    }
    const auto channel = [&hex](int offset) {
        return static_cast<double>(std::stoi(std::string(hex.substr(offset, 2)), nullptr, 16));
    };
    const double red = channel(0);
    const double green = channel(2);
    const double blue = channel(4);
    return cv::Scalar(blue, green, red);
}

} // namespace

// 颜色查表：review 项颜色种类很少，避免每 item 都 stoi/substr。
cv::Scalar parse_hex_color(std::string_view hex) {
    static thread_local std::map<std::string, cv::Scalar> cache;
    const std::string key(hex);
    const auto it = cache.find(key);
    if (it != cache.end()) {
        return it->second;
    }
    const cv::Scalar color = parse_hex_color_uncached(hex);
    cache.emplace(key, color);
    return color;
}

double font_scale_for(const cv::Mat& canvas) {
    const double short_side = static_cast<double>(std::min(canvas.cols, canvas.rows));
    // 下限保证短页（如 V 重排页 2438x620）的标签仍有约 14px，而不是随短边缩到 9px。
    return std::clamp(short_side * 0.00025, 0.55, 0.70);
}

void draw_filled_rect(cv::Mat& canvas, const cv::Rect& rect, const cv::Scalar& color,
                      double alpha) {
    const cv::Rect clipped = rect & cv::Rect(0, 0, canvas.cols, canvas.rows);
    if (clipped.empty()) {
        return;
    }
    cv::Mat region = canvas(clipped);
    cv::Mat overlay = region.clone();
    overlay.setTo(color);
    cv::addWeighted(overlay, alpha, region, 1.0 - alpha, 0.0, region);
}

void draw_filled_poly(cv::Mat& canvas, const std::vector<cv::Point>& points,
                      const cv::Scalar& color, double alpha) {
    if (points.size() < 3) {
        return;
    }
    // ROI 只覆盖多边形外接框（+2px 给 AA 边），避免每次 clone 整页。
    int min_x = points.front().x;
    int max_x = points.front().x;
    int min_y = points.front().y;
    int max_y = points.front().y;
    for (const cv::Point& point : points) {
        min_x = std::min(min_x, point.x);
        max_x = std::max(max_x, point.x);
        min_y = std::min(min_y, point.y);
        max_y = std::max(max_y, point.y);
    }
    const cv::Rect roi = cv::Rect(min_x - kAabbPad, min_y - kAabbPad,
                                  (max_x - min_x) + kAabbPad * 2, (max_y - min_y) + kAabbPad * 2) &
                         cv::Rect(0, 0, canvas.cols, canvas.rows);
    if (roi.empty()) {
        return;
    }
    cv::Mat region = canvas(roi);
    cv::Mat overlay = region.clone();
    std::vector<cv::Point> shifted;
    shifted.reserve(points.size());
    for (const cv::Point& point : points) {
        shifted.emplace_back(point.x - roi.x, point.y - roi.y);
    }
    cv::fillConvexPoly(overlay, shifted, color, cv::LINE_AA);
    cv::addWeighted(overlay, alpha, region, 1.0 - alpha, 0.0, region);
}

void draw_filled_ellipse(cv::Mat& canvas, cv::Point center, cv::Size axes, double angle,
                         const cv::Scalar& color, double alpha) {
    // 旋转椭圆外接框：a/b 为半轴，绕中心旋转 angle 后的轴向半宽。
    const double radians = angle * 3.14159265358979323846 / 180.0;
    const double cosine = std::cos(radians);
    const double sine = std::sin(radians);
    const double half_x =
        std::sqrt(std::pow(axes.width * cosine, 2.0) + std::pow(axes.height * sine, 2.0));
    const double half_y =
        std::sqrt(std::pow(axes.width * sine, 2.0) + std::pow(axes.height * cosine, 2.0));
    const int left = static_cast<int>(std::floor(center.x - half_x)) - kAabbPad;
    const int top = static_cast<int>(std::floor(center.y - half_y)) - kAabbPad;
    const int right = static_cast<int>(std::ceil(center.x + half_x)) + kAabbPad;
    const int bottom = static_cast<int>(std::ceil(center.y + half_y)) + kAabbPad;
    const cv::Rect roi =
        cv::Rect(left, top, right - left, bottom - top) & cv::Rect(0, 0, canvas.cols, canvas.rows);
    if (roi.empty()) {
        return;
    }
    cv::Mat region = canvas(roi);
    cv::Mat overlay = region.clone();
    cv::ellipse(overlay, cv::Point(center.x - roi.x, center.y - roi.y), axes, angle, 0.0, 360.0,
                color, cv::FILLED, cv::LINE_AA);
    cv::addWeighted(overlay, alpha, region, 1.0 - alpha, 0.0, region);
}

LabelPlacement layout_label(const cv::Mat& canvas, const cv::Rect& anchor, std::string_view label,
                            const std::vector<cv::Rect>& occupied) {
    const double scale = font_scale_for(canvas) * kLabelScaleFactor;
    const int max_text_width = std::max(0, canvas.cols - kLabelPadX * 2);
    LabelPlacement placement;
    placement.text = truncate_label_text(label, max_text_width, scale);
    placement.text_size = measure_label_text(placement.text, scale);
    const int gap = std::max(kLabelMinGap, placement.text_size.height / 2);
    const int x = anchor.x;
    const int y = anchor.y;
    const int above = y - placement.text_size.height - gap;
    const int below = anchor.y + anchor.height + gap;
    const int right = anchor.x + anchor.width + gap;
    const int left_of_box = x - gap - placement.text_size.width;
    // 候选顺序：上方、下方、右侧、左侧，再按 gap 在四向偏移一档；全部夹紧到画布内。
    const std::vector<cv::Point> candidates{
        {x, above},
        {x, below},
        {right, y},
        {left_of_box, y},
        {x + gap, above},
        {left_of_box, above},
        {x + gap, below},
        {left_of_box, below},
        {right, y + gap},
        {right, y - gap - placement.text_size.height},
        {left_of_box, y + gap},
        {left_of_box, y - gap - placement.text_size.height},
    };
    const int max_left = std::max(kLabelPadX, canvas.cols - placement.text_size.width - kLabelPadX);
    const int max_top = std::max(kLabelPadY, canvas.rows - placement.text_size.height - kLabelPadY);
    int best_overlap = 0;
    bool has_best = false;
    for (const cv::Point& candidate : candidates) {
        LabelPlacement current;
        current.text = placement.text;
        current.text_size = placement.text_size;
        current.left = std::clamp(candidate.x, kLabelPadX, max_left);
        current.top = std::clamp(candidate.y, kLabelPadY, max_top);
        current.background = label_background(current.text_size, current.left, current.top);
        int total_overlap = 0;
        for (const cv::Rect& rect : occupied) {
            total_overlap += label_overlap_area(current.background, rect);
        }
        if (total_overlap == 0) {
            return current;
        }
        if (!has_best || total_overlap < best_overlap) {
            placement = current;
            best_overlap = total_overlap;
            has_best = true;
        }
    }
    // 候选全部冲突时退回重叠面积最小者；occupied 为空时上面已返回首个候选。
    return placement;
}

void draw_text_box(cv::Mat& canvas, const LabelPlacement& placement, const cv::Scalar& color) {
    if (placement.text.empty()) {
        return;
    }
    // 标签压在乐谱/框上时用 65% 黑底 + 白字保证可读；底边 2px 保留对象色，颜色仍是辅助线索。
    draw_filled_rect(canvas, placement.background, cv::Scalar(0, 0, 0), 0.65);
    cv::rectangle(canvas,
                  cv::Rect(placement.background.x,
                           placement.background.y + placement.background.height - kLabelUnderline,
                           placement.background.width, kLabelUnderline),
                  color, cv::FILLED);
    cv::putText(canvas, placement.text,
                cv::Point(placement.left, placement.top + placement.text_size.height),
                cv::FONT_HERSHEY_SIMPLEX, font_scale_for(canvas) * kLabelScaleFactor,
                cv::Scalar(255, 255, 255), kLabelThickness, cv::LINE_AA);
}

void draw_dashed_line(cv::Mat& canvas, cv::Point from, cv::Point to, const cv::Scalar& color,
                      int thickness, int dash) {
    if (from.y == to.y) {
        for (int x = std::min(from.x, to.x); x < std::max(from.x, to.x); x += dash * 2) {
            cv::line(canvas, cv::Point(x, from.y),
                     cv::Point(std::min(x + dash, std::max(from.x, to.x)), from.y), color,
                     thickness, cv::LINE_AA);
        }
        return;
    }
    if (from.x == to.x) {
        for (int y = std::min(from.y, to.y); y < std::max(from.y, to.y); y += dash * 2) {
            cv::line(canvas, cv::Point(from.x, y),
                     cv::Point(from.x, std::min(y + dash, std::max(from.y, to.y))), color,
                     thickness, cv::LINE_AA);
        }
        return;
    }
    cv::line(canvas, from, to, color, thickness, cv::LINE_AA);
}

void draw_dashed_rect(cv::Mat& canvas, const cv::Rect& rect, const cv::Scalar& color,
                      int thickness) {
    if (rect.width <= 0 || rect.height <= 0) {
        return;
    }
    const int left = rect.x;
    const int right = rect.br().x - 1;
    const int top = rect.y;
    const int bottom = rect.br().y - 1;
    draw_dashed_line(canvas, cv::Point(left, top), cv::Point(right, top), color, thickness);
    draw_dashed_line(canvas, cv::Point(left, bottom), cv::Point(right, bottom), color, thickness);
    draw_dashed_line(canvas, cv::Point(left, top), cv::Point(left, bottom), color, thickness);
    draw_dashed_line(canvas, cv::Point(right, top), cv::Point(right, bottom), color, thickness);
}

void draw_low_confidence_border(cv::Mat& canvas, const ReviewItem& item, const cv::Rect& clipped,
                                bool has_box) {
    if (!has_box || !item.confidence.has_value() ||
        *item.confidence >= kReviewLowConfidenceThreshold) {
        return;
    }
    // 黄色与 tie/slur/slide/seam 复用；这里用虚线外框 + confidence 字段区分（仅视觉提示）。
    draw_dashed_rect(canvas, clipped, parse_hex_color("#FFD400"), 2);
}

} // namespace aiaomr::common::detail
