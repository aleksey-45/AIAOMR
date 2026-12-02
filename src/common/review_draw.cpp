#include "review_draw.hpp"

#include <atomic>
#include <chrono>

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

cv::Mat render_review_page(const ReviewPage& page) {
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
    for (const auto& item : page.items) {
        draw_item(canvas, item);
    }
    if (page.draw_legend) {
        draw_legend(canvas, page.items);
    }
    draw_footer(canvas, page.footer);
    return canvas;
}

} // namespace aiaomr::common::detail
