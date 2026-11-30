#include "review_draw.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>

#include <opencv2/imgproc.hpp>

#include "review/internal.hpp"

// review 绘制的公共入口/编排：画布准备、item 缩放、按顺序调用 items/legend/footer。
// 具体图元与 item 分派见 review/ 下的 canvas/tint/items/overlay.cpp。
namespace aiaomr::common::detail {
namespace {

std::atomic<long long> g_review_render_us{0};
std::atomic<long long> g_review_render_calls{0};

} // namespace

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
    cv::Mat rgb(page.image.height, page.image.width, page.image.channels == 3 ? CV_8UC3 : CV_8UC1,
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
            draw_item(canvas, item); // scale==1 不构造缩放副本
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

} // namespace aiaomr::common::detail
