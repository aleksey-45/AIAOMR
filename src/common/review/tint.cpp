#include "internal.hpp"

#include <algorithm>

namespace aiaomr::common::detail {

// 符尾只能染中心线附近的实际墨迹：既贴住符干根部，又保留符尾真实弯曲/厚度，
// 不能把 bbox 内其它暗像素（谱线、符干、邻音）一起染。
void tint_points(cv::Mat& canvas, const std::vector<cv::Point>& points, const cv::Scalar& color,
                 double alpha) {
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

// 只给墨迹像素上色，不覆盖底图背景；用于休止符本体/钩。
void tint_dark_pixels(cv::Mat& canvas, const cv::Rect& rect, const cv::Scalar& color) {
    const cv::Rect clipped = rect & cv::Rect(0, 0, canvas.cols, canvas.rows);
    for (int y = clipped.y; y < clipped.br().y; ++y) {
        for (int x = clipped.x; x < clipped.br().x; ++x) {
            cv::Vec3b& pixel = canvas.at<cv::Vec3b>(y, x);
            const int sum = static_cast<int>(pixel[0]) + pixel[1] + pixel[2];
            if (sum < 3 * 170) {
                pixel = cv::Vec3b(static_cast<uchar>(color[0]), static_cast<uchar>(color[1]),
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
                pixel = cv::Vec3b(static_cast<uchar>(color[0]), static_cast<uchar>(color[1]),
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
                pixel = cv::Vec3b(static_cast<uchar>(color[0]), static_cast<uchar>(color[1]),
                                  static_cast<uchar>(color[2]));
            }
        }
    }
}

} // namespace aiaomr::common::detail
