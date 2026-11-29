#include "review_draw.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::common::detail {
namespace {

cv::Scalar parse_hex_color_uncached(std::string_view hex) {
    if (!hex.empty() && hex.front() == '#') {
        hex.remove_prefix(1);
    }
    if (hex.size() != 6) {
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
    return std::clamp(short_side * 0.00025, 0.35, 0.70);
}

int line_width_for(const cv::Mat& canvas) {
    (void)canvas;
    return 1;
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
    constexpr int kAabbPad = 2;
    const cv::Rect roi =
        cv::Rect(min_x - kAabbPad, min_y - kAabbPad, (max_x - min_x) + kAabbPad * 2,
                 (max_y - min_y) + kAabbPad * 2) &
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
    const double half_x = std::sqrt(std::pow(axes.width * cosine, 2.0) +
                                    std::pow(axes.height * sine, 2.0));
    const double half_y = std::sqrt(std::pow(axes.width * sine, 2.0) +
                                    std::pow(axes.height * cosine, 2.0));
    constexpr int kAabbPad = 2;
    const int left = static_cast<int>(std::floor(center.x - half_x)) - kAabbPad;
    const int top = static_cast<int>(std::floor(center.y - half_y)) - kAabbPad;
    const int right = static_cast<int>(std::ceil(center.x + half_x)) + kAabbPad;
    const int bottom = static_cast<int>(std::ceil(center.y + half_y)) + kAabbPad;
    const cv::Rect roi = cv::Rect(left, top, right - left, bottom - top) &
                         cv::Rect(0, 0, canvas.cols, canvas.rows);
    if (roi.empty()) {
        return;
    }
    cv::Mat region = canvas(roi);
    cv::Mat overlay = region.clone();
    cv::ellipse(overlay, cv::Point(center.x - roi.x, center.y - roi.y), axes, angle, 0.0,
                360.0, color, cv::FILLED, cv::LINE_AA);
    cv::addWeighted(overlay, alpha, region, 1.0 - alpha, 0.0, region);
}

// 符尾只能染中心线附近的实际墨迹：既贴住符干根部，又保留符尾真实弯曲/厚度，
// 不能把 bbox 内其它暗像素（谱线、符干、邻音）一起染。
void tint_points(cv::Mat& canvas, const std::vector<cv::Point>& points,
                 const cv::Scalar& color, double alpha) {
    for (const cv::Point& point : points) {
        if (point.x < 0 || point.y < 0 || point.x >= canvas.cols || point.y >= canvas.rows) {
            continue;
        }
        cv::Vec3b& pixel = canvas.at<cv::Vec3b>(point.y, point.x);
        pixel[0] = static_cast<uchar>(pixel[0] * (1.0 - alpha) + color[0] * alpha);
        pixel[1] = static_cast<uchar>(pixel[1] * (1.0 - alpha) + color[1] * alpha);
        pixel[2] = static_cast<uchar>(pixel[2] * (1.0 - alpha) + color[2] * alpha);
    }
}
void tint_ink_near_polyline(cv::Mat& canvas, const cv::Rect& rect,
                            const std::vector<cv::Point>& points, int radius,
                            const cv::Scalar& color, double alpha) {
    if (points.size() < 2 || radius < 1) {
        return;
    }
    const cv::Rect clipped = rect & cv::Rect(0, 0, canvas.cols, canvas.rows);
    if (clipped.empty()) {
        return;
    }
    const int r2 = radius * radius;
    for (int y = clipped.y; y < clipped.br().y; ++y) {
        for (int x = clipped.x; x < clipped.br().x; ++x) {
            cv::Vec3b& pixel = canvas.at<cv::Vec3b>(y, x);
            const int sum = static_cast<int>(pixel[0]) + pixel[1] + pixel[2];
            if (sum >= 3 * 170) {
                continue;
            }
            int best = r2 + 1;
            for (std::size_t i = 1; i < points.size() && best > r2; ++i) {
                const cv::Point& a = points[i - 1];
                const cv::Point& b = points[i];
                const int dx = b.x - a.x;
                const int dy = b.y - a.y;
                const int len2 = dx * dx + dy * dy;
                int t2 = 0;
                if (len2 > 0) {
                    const int px = x - a.x;
                    const int py = y - a.y;
                    const int dot = px * dx + py * dy;
                    if (dot > 0) {
                        const int t = dot / len2;
                        t2 = std::min(1, std::max(0, t)) * len2;
                    }
                }
                const int qx = a.x + (len2 > 0 ? (dx * t2) / len2 : 0);
                const int qy = a.y + (len2 > 0 ? (dy * t2) / len2 : 0);
                const int ex = x - qx;
                const int ey = y - qy;
                best = std::min(best, ex * ex + ey * ey);
            }
            if (best <= r2) {
                pixel[0] = static_cast<uchar>(pixel[0] * (1.0 - alpha) + color[0] * alpha);
                pixel[1] = static_cast<uchar>(pixel[1] * (1.0 - alpha) + color[1] * alpha);
                pixel[2] = static_cast<uchar>(pixel[2] * (1.0 - alpha) + color[2] * alpha);
            }
        }
    }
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
    const int left = std::clamp(x, 0, std::max(0, canvas.cols - size.width));
    const int gap = std::max(4, size.height / 2);
    const int top = std::clamp(y - size.height - gap, 0,
                               std::max(0, canvas.rows - size.height));
    cv::putText(canvas, text, cv::Point(left, top + size.height),
                cv::FONT_HERSHEY_SIMPLEX, scale, color, thickness, cv::LINE_AA);
}

// 只给墨迹像素上色，不覆盖底图背景；用于休止符本体/钩。
void tint_dark_pixels(cv::Mat& canvas, const cv::Rect& rect, const cv::Scalar& color) {
    const cv::Rect clipped = rect & cv::Rect(0, 0, canvas.cols, canvas.rows);
    for (int y = clipped.y; y < clipped.br().y; ++y) {
        for (int x = clipped.x; x < clipped.br().x; ++x) {
            cv::Vec3b& pixel = canvas.at<cv::Vec3b>(y, x);
            const int sum = static_cast<int>(pixel[0]) + pixel[1] + pixel[2];
            if (sum < 3 * 170) {
                pixel = cv::Vec3b(static_cast<uchar>(color[0]),
                                  static_cast<uchar>(color[1]),
                                  static_cast<uchar>(color[2]));
            }
        }
    }
}

// 只染字形墨迹：细横线（谱线）穿过 bbox 的暗像素不上色，避免把谱线染成色条。
void tint_glyph_ink(cv::Mat& canvas, const cv::Rect& rect, const cv::Scalar& color) {
    const cv::Rect clipped = rect & cv::Rect(0, 0, canvas.cols, canvas.rows);
    if (clipped.empty()) {
        return;
    }
    const int max_line_thickness = 3;
    for (int y = clipped.y; y < clipped.br().y; ++y) {
        for (int x = clipped.x; x < clipped.br().x; ++x) {
            cv::Vec3b& pixel = canvas.at<cv::Vec3b>(y, x);
            if (static_cast<int>(pixel[0]) + pixel[1] + pixel[2] >= 3 * 170) {
                continue;
            }
            int run = 1;
            for (int left = x - 1; left >= clipped.x; --left) {
                const cv::Vec3b& other = canvas.at<cv::Vec3b>(y, left);
                if (static_cast<int>(other[0]) + other[1] + other[2] >= 3 * 170) {
                    break;
                }
                ++run;
            }
            for (int right = x + 1; right < clipped.br().x; ++right) {
                const cv::Vec3b& other = canvas.at<cv::Vec3b>(y, right);
                if (static_cast<int>(other[0]) + other[1] + other[2] >= 3 * 170) {
                    break;
                }
                ++run;
            }
            if (run < static_cast<int>(clipped.width * 0.7)) {
                pixel = cv::Vec3b(static_cast<uchar>(color[0]),
                                  static_cast<uchar>(color[1]),
                                  static_cast<uchar>(color[2]));
                continue;
            }
            int vertical = 1;
            for (int top = y - 1; top >= clipped.y; --top) {
                const cv::Vec3b& other = canvas.at<cv::Vec3b>(top, x);
                if (static_cast<int>(other[0]) + other[1] + other[2] >= 3 * 170) {
                    break;
                }
                ++vertical;
            }
            for (int bottom = y + 1; bottom < clipped.br().y; ++bottom) {
                const cv::Vec3b& other = canvas.at<cv::Vec3b>(bottom, x);
                if (static_cast<int>(other[0]) + other[1] + other[2] >= 3 * 170) {
                    break;
                }
                ++vertical;
            }
            if (vertical > max_line_thickness) {
                pixel = cv::Vec3b(static_cast<uchar>(color[0]),
                                  static_cast<uchar>(color[1]),
                                  static_cast<uchar>(color[2]));
            }
        }
    }
}

void draw_dashed_line(cv::Mat& canvas, cv::Point from, cv::Point to, const cv::Scalar& color,
                      int thickness, int dash = 12) {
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
        cv::line(canvas, cv::Point(clipped.br().x, clipped.y),
                 cv::Point(clipped.x, clipped.br().y), color, 1, cv::LINE_AA);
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
            const cv::Rect rect(item.bbox.x, item.bbox.y, item.bbox.width,
                                item.bbox.height);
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
            const cv::Point center(clipped.x + clipped.width / 2,
                                   clipped.y + clipped.height / 2);
            cv::Size axes(std::max(1, clipped.width / 2),
                          std::max(1, clipped.height / 2));
            if (item.ellipse_axes.has_value()) {
                axes = cv::Size(
                    std::max(1, static_cast<int>(std::lround(item.ellipse_axes->x / 2.0f))),
                    std::max(1, static_cast<int>(std::lround(item.ellipse_axes->y / 2.0f))));
            }
            draw_filled_ellipse(canvas, center, axes, item.angle_deg, color, 0.70);
            cv::ellipse(canvas, center, axes, item.angle_deg, 0.0, 360.0, color, 1,
                        cv::LINE_8);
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
    } else if (item.kind == "staff_tie" || item.kind == "staff_slur") {
        // staff tie/slur 弧：颜色由 item.color 决定，沿弧墨迹折线画 2 px；无折线退化 bbox 框。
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
                           item.kind == "signature")) {
        cv::rectangle(canvas, clipped, color, 1, cv::LINE_AA);
    }

    if (!item.label.empty()) {
        draw_text_box(canvas, item.bbox.x, item.bbox.y, item.label, color);
    }
}

void draw_legend(cv::Mat& canvas, const std::vector<ReviewItem>& items) {
    std::vector<const ReviewItem*> shown;
    for (const auto& item : items) {
        if (item.label.empty()) {
            continue;
        }
        const bool duplicate = std::any_of(
            shown.begin(), shown.end(),
            [&item](const ReviewItem* other) { return other->label == item.label; });
        if (!duplicate) {
            shown.push_back(&item);
        }
        if (shown.size() >= 6) {
            break;
        }
    }
    if (shown.empty()) {
        return;
    }
    const double scale = font_scale_for(canvas) * 0.9;
    const int thickness = 1;
    int baseline = 0;
    const cv::Size sample =
        cv::getTextSize("Ag", cv::FONT_HERSHEY_SIMPLEX, scale, thickness, &baseline);
    const int row_h = sample.height + baseline + 8;
    const int pad = 6;
    int max_w = 0;
    for (const auto* item : shown) {
        const cv::Size size =
            cv::getTextSize(item->label, cv::FONT_HERSHEY_SIMPLEX, scale, thickness, &baseline);
        max_w = std::max(max_w, size.width);
    }
    const int box_w = max_w + row_h + pad * 3;
    const int box_h = static_cast<int>(shown.size()) * row_h + pad * 2;
    cv::rectangle(canvas, cv::Rect(pad, pad, box_w, box_h), cv::Scalar(0, 0, 0), cv::FILLED);
    for (std::size_t index = 0; index < shown.size(); ++index) {
        const int top = pad + pad + static_cast<int>(index) * row_h;
        cv::rectangle(canvas, cv::Rect(pad + pad, top + 2, row_h - 8, row_h - 8),
                      parse_hex_color(shown[index]->color), cv::FILLED);
        cv::putText(canvas, shown[index]->label,
                    cv::Point(pad + pad + row_h, top + row_h - baseline - 2),
                    cv::FONT_HERSHEY_SIMPLEX, scale, cv::Scalar(255, 255, 255), thickness,
                    cv::LINE_AA);
    }
}

void draw_footer(cv::Mat& canvas, const std::string& footer) {
    if (footer.empty()) {
        return;
    }
    const double scale = font_scale_for(canvas) * 0.8;
    const int thickness = 1;
    int baseline = 0;
    const cv::Size size =
        cv::getTextSize(footer, cv::FONT_HERSHEY_SIMPLEX, scale, thickness, &baseline);
    const int pad = 4;
    const int strip_h = size.height + baseline + pad * 2;
    const int top = canvas.rows - strip_h;
    cv::rectangle(canvas, cv::Rect(0, top, size.width + pad * 2, strip_h), cv::Scalar(0, 0, 0),
                  cv::FILLED);
    cv::putText(canvas, footer, cv::Point(pad, canvas.rows - baseline - pad),
                cv::FONT_HERSHEY_SIMPLEX, scale, cv::Scalar(255, 255, 255), thickness,
                cv::LINE_AA);
}

}  // namespace

namespace {
std::atomic<long long> g_review_render_us{0};
std::atomic<long long> g_review_render_calls{0};
}  // namespace

double review_render_total_ms() {
    return static_cast<double>(g_review_render_us.load()) / 1000.0;
}

long long review_render_calls() {
    return g_review_render_calls.load();
}

cv::Mat render_review_page(const ReviewPage& page, double scale) {
    const auto render_start = std::chrono::steady_clock::now();
    struct RenderTimer {
        std::chrono::steady_clock::time_point start;
        ~RenderTimer() {
            const auto elapsed = std::chrono::steady_clock::now() - start;
            g_review_render_us.fetch_add(
                std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count());
            g_review_render_calls.fetch_add(1);
        }
    } render_timer{render_start};
    cv::Mat rgb(page.image.height, page.image.width,
                page.image.channels == 3 ? CV_8UC3 : CV_8UC1,
                const_cast<uint8_t*>(page.image.pixels.data()));
    cv::Mat canvas;
    if (page.image.channels == 3) {
        cv::cvtColor(rgb, canvas, cv::COLOR_RGB2BGR);
    } else {
        cv::cvtColor(rgb, canvas, cv::COLOR_GRAY2BGR);
    }
    if (scale < 1.0) {
        cv::resize(canvas, canvas,
                   cv::Size(std::max(1, static_cast<int>(canvas.cols * scale)),
                            std::max(1, static_cast<int>(canvas.rows * scale))),
                   0.0, 0.0, cv::INTER_AREA);
    }
    const auto scaled_item = [scale](const ReviewItem& item) {
        ReviewItem out = item;
        out.bbox = Rect{static_cast<int>(std::lround(item.bbox.x * scale)),
                        static_cast<int>(std::lround(item.bbox.y * scale)),
                        static_cast<int>(std::lround(item.bbox.width * scale)),
                        static_cast<int>(std::lround(item.bbox.height * scale))};
        if (out.quad.has_value()) {
            for (common::PointF& point : *out.quad) {
                point.x = static_cast<float>(point.x * scale);
                point.y = static_cast<float>(point.y * scale);
            }
        }
        // 折线/墨迹点也是页面坐标，必须与 bbox 一起缩放，否则大图缩存时画到图外。
        if (out.polyline.has_value()) {
            for (common::PointF& point : *out.polyline) {
                point.x = static_cast<float>(point.x * scale);
                point.y = static_cast<float>(point.y * scale);
            }
        }
        if (out.points.has_value()) {
            for (common::PointF& point : *out.points) {
                point.x = static_cast<float>(point.x * scale);
                point.y = static_cast<float>(point.y * scale);
            }
        }
        return out;
    };
    for (const auto& item : page.items) {
        if (scale >= 1.0) {
            draw_item(canvas, item);  // scale==1 不构造缩放副本
        } else {
            draw_item(canvas, scaled_item(item));
        }
    }
    if (page.draw_legend) {
        draw_legend(canvas, page.items);
    }
    draw_footer(canvas, page.footer);
    return canvas;
}

}  // namespace aiaomr::common::detail
