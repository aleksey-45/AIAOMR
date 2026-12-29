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

void draw_text_box(cv::Mat& canvas, int x, int y, const std::string& text,
                   const cv::Scalar& color) {
    if (text.empty()) {
        return;
    }
    const double scale = font_scale_for(canvas) * 0.9;
    const int thickness = 1;
    int baseline = 0;
    const cv::Size size =
        cv::getTextSize(text, cv::FONT_HERSHEY_SIMPLEX, scale, thickness, &baseline);
    const int pad_x = 3;
    const int pad_y = 2;
    const int left = std::clamp(x, pad_x, std::max(pad_x, canvas.cols - size.width - pad_x));
    const int gap = std::max(4, size.height / 2);
    const int top = std::clamp(y - size.height - gap, pad_y,
                               std::max(pad_y, canvas.rows - size.height - pad_y));
    // 标签压在乐谱/框上时用 65% 黑底 + 白字保证可读；底边 2px 保留对象色，颜色仍是辅助线索。
    const cv::Rect background(left - pad_x, top - pad_y, size.width + pad_x * 2,
                              size.height + pad_y * 2);
    draw_filled_rect(canvas, background, cv::Scalar(0, 0, 0), 0.65);
    cv::rectangle(canvas,
                  cv::Rect(background.x, background.y + background.height - 2, background.width, 2),
                  color, cv::FILLED);
    cv::putText(canvas, text, cv::Point(left, top + size.height), cv::FONT_HERSHEY_SIMPLEX, scale,
                cv::Scalar(255, 255, 255), thickness, cv::LINE_AA);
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
    cv::line(canvas, from, to, color, thickness, cv::LINE_AA);
}

} // namespace aiaomr::common::detail
