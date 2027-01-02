#include "review_draw.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <utility>

#include <opencv2/imgproc.hpp>

#include "review/internal.hpp"

// review 绘制的公共入口/编排：画布准备、item 缩放、按顺序调用 items/legend/footer。
// 具体图元与 item 分派见 review/ 下的 canvas/tint/items/overlay.cpp。
namespace aiaomr::common::detail {
namespace {

void draw_review_overlays(cv::Mat& canvas, const ReviewPage& page) {
    for (const auto& item : page.items) {
        draw_item(canvas, item);
    }
    // 标签仍全部在几何之后绘制；已占用标签矩形只在本页内累积，用于互叠避让。
    std::vector<cv::Rect> occupied_labels;
    for (const auto& item : page.items) {
        draw_label(canvas, item, occupied_labels);
    }
    if (page.draw_legend) {
        draw_legend(canvas, page.items);
    }
    draw_footer(canvas, page.footer);
}

} // namespace

cv::Mat render_review_page(const ReviewPage& page, double* draw_ms) {
    const auto render_start = std::chrono::steady_clock::now();
    cv::Mat rgb(page.image.height, page.image.width, page.image.channels == 3 ? CV_8UC3 : CV_8UC1,
                const_cast<uint8_t*>(page.image.pixels.data()));
    cv::Mat canvas;
    if (page.image.channels == 3) {
        cv::cvtColor(rgb, canvas, cv::COLOR_RGB2BGR);
    } else {
        cv::cvtColor(rgb, canvas, cv::COLOR_GRAY2BGR);
    }
    draw_review_overlays(canvas, page);
    if (draw_ms != nullptr) {
        *draw_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                             render_start)
                       .count();
    }
    return canvas;
}

cv::Mat render_review_page_in_place(ReviewPage& page, double* draw_ms) {
    const auto render_start = std::chrono::steady_clock::now();
    cv::Mat canvas;
    if (page.image.channels == 3) {
        // RGB→BGR 与 cvtColor(COLOR_RGB2BGR) 逐字节相同：只交换每像素 R/B，不分配新画布。
        for (int y = 0; y < page.image.height; ++y) {
            uint8_t* row =
                page.image.pixels.data() + static_cast<std::size_t>(y) * page.image.stride();
            for (int x = 0; x < page.image.width; ++x) {
                std::swap(row[static_cast<std::size_t>(x) * 3],
                          row[static_cast<std::size_t>(x) * 3 + 2]);
            }
        }
        canvas = cv::Mat(page.image.height, page.image.width, CV_8UC3, page.image.pixels.data());
    } else {
        cv::Mat gray(page.image.height, page.image.width, CV_8UC1,
                     const_cast<uint8_t*>(page.image.pixels.data()));
        cv::cvtColor(gray, canvas, cv::COLOR_GRAY2BGR);
    }
    draw_review_overlays(canvas, page);
    if (draw_ms != nullptr) {
        *draw_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                             render_start)
                       .count();
    }
    return canvas;
}

} // namespace aiaomr::common::detail
