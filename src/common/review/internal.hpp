#pragma once

// review 绘制内部头：只给 src/common/review/*.cpp 与 review_draw.cpp 共享画布/图元
// helper，不进入 public API，也不跨层暴露。绘图行为（颜色/线宽/坐标/顺序）由这些
// helper 的唯一实现保证，review PNG 不因 TU 划分变化。
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/core/utility.hpp>

#include "aiaomr/common/api.hpp"

namespace aiaomr::common::detail {

// 输出并行（review 页/dump 裁片）期间把 OpenCV 池收到 1：外层已按页/文件并行，worker 内
// 再开 OpenCV 线程只会互相抢核；join 后恢复进程预算（与 measure 的 Scoped 口径一致）。
class ScopedOpenCvSingleThread {
  public:
    ScopedOpenCvSingleThread() : previous_(cv::getNumThreads()) {
        if (previous_ != 1) {
            cv::setNumThreads(1);
        }
    }
    ~ScopedOpenCvSingleThread() {
        if (previous_ != 1) {
            cv::setNumThreads(previous_);
        }
    }
    ScopedOpenCvSingleThread(const ScopedOpenCvSingleThread&) = delete;
    ScopedOpenCvSingleThread& operator=(const ScopedOpenCvSingleThread&) = delete;

  private:
    int previous_{1};
};

// 颜色/文字尺度：review 项颜色种类很少，同一页所有 item 共用一个尺度。
cv::Scalar parse_hex_color(std::string_view hex);
double font_scale_for(const cv::Mat& canvas);

// 画布图元：填充类先 clone ROI 再 addWeighted，保留与原实现一致的半透明叠色。
void draw_filled_rect(cv::Mat& canvas, const cv::Rect& rect, const cv::Scalar& color, double alpha);
void draw_filled_poly(cv::Mat& canvas, const std::vector<cv::Point>& points,
                      const cv::Scalar& color, double alpha);
void draw_filled_ellipse(cv::Mat& canvas, cv::Point center, cv::Size axes, double angle,
                         const cv::Scalar& color, double alpha);

// 标签布局结果：text 为可能截断后的文字；left/top 为文字原点；background 为含内边距与
// 2px 下划线的标签矩形（也是避让时登记/检查的占用矩形）。
struct LabelPlacement {
    std::string text;
    int left{0};
    int top{0};
    cv::Size text_size;
    cv::Rect background;
};

// 为 label 选位：优先 bbox 上方，冲突时依次尝试下方/右侧/左侧与四向偏移，贴边夹紧到画布；
// 全部候选都冲突时取与已占用矩形重叠面积最小者（并列取候选顺序最早）。超长标签按画布
// 宽度截断为最长前缀 + "..."（完整 label 仍在 JSON）；不修改画布。
LabelPlacement layout_label(const cv::Mat& canvas, const cv::Rect& anchor, std::string_view label,
                            const std::vector<cv::Rect>& occupied);
void draw_text_box(cv::Mat& canvas, const LabelPlacement& placement, const cv::Scalar& color);
void draw_dashed_line(cv::Mat& canvas, cv::Point from, cv::Point to, const cv::Scalar& color,
                      int thickness, int dash = 12);

// 低置信视觉提示阈值（仅审核图样式，不参与识别/评分/写出判定）：item 带 confidence 且低于
// 此值时在几何外叠加黄色虚线框。0.60 低于 dev 实测已接受项的最低置信（rest/stem 0.80、
// head 0.854、accidental 0.871、tab_digit >0.90），只提示异常/回退路径，不刷屏正常项。
inline constexpr double kReviewLowConfidenceThreshold = 0.60;
void draw_dashed_rect(cv::Mat& canvas, const cv::Rect& rect, const cv::Scalar& color,
                      int thickness);
// 低置信样式：仅当 item 带 confidence 且 < kReviewLowConfidenceThreshold 时画虚线框。
void draw_low_confidence_border(cv::Mat& canvas, const ReviewItem& item, const cv::Rect& clipped,
                                bool has_box);

// 墨迹染色：只改暗像素/中心线附近的实际墨迹，不把谱线等背景一起染色。
void tint_points(cv::Mat& canvas, const std::vector<cv::Point>& points, const cv::Scalar& color,
                 double alpha);
void tint_ink_near_polyline(cv::Mat& canvas, const cv::Rect& rect,
                            const std::vector<cv::Point>& points, int radius,
                            const cv::Scalar& color, double alpha);
void tint_dark_pixels(cv::Mat& canvas, const cv::Rect& rect, const cv::Scalar& color);
void tint_glyph_ink(cv::Mat& canvas, const cv::Rect& rect, const cv::Scalar& color);

// 按 item.kind 分派绘制几何；标签在全部几何之后单独画（labels → legend → footer），
// 避免后绘的染色/框盖住先绘的标签。
void draw_item(cv::Mat& canvas, const ReviewItem& item);
// 标签占用的矩形登记到 occupied，供后续标签避让；空 label 不绘制也不占位。
void draw_label(cv::Mat& canvas, const ReviewItem& item, std::vector<cv::Rect>& occupied);
void draw_legend(cv::Mat& canvas, const std::vector<ReviewItem>& items);
void draw_footer(cv::Mat& canvas, const std::string& footer);

// ---- 输出并行（review/dump 的逐页 PNG 渲染+编码）----

// 线程预算与 measure 单元格并行同口径：AIAOMR_THREADS 显式给定时取 min(n, hw)；默认
// min(hw, 8)；不超过任务数。调用线程参与取任务（少建一个线程、不空等）。
inline unsigned output_thread_count(std::size_t tasks) {
    const unsigned hardware = std::max(1u, std::thread::hardware_concurrency());
    unsigned threads = std::min(hardware, 8u);
    if (const char* env = std::getenv("AIAOMR_THREADS")) {
        char* end = nullptr;
        const long value = std::strtol(env, &end, 10);
        if (end != env && *end == '\0' && value > 0) {
            threads = std::min(static_cast<unsigned>(value), hardware);
        }
    }
    return static_cast<unsigned>(std::min<std::size_t>(threads, std::max<std::size_t>(1, tasks)));
}

// 并发执行 tasks 个互不依赖的输出任务（body(index) 把结果写回调用方按 index 分配的槽位）；
// 全部 join 后返回。顺序/统计/错误由调用方按原顺序归并，不在此处做任何共享写入。
template <typename Body> void parallel_for_outputs(std::size_t tasks, Body&& body) {
    if (tasks == 0) {
        return;
    }
    const unsigned threads = output_thread_count(tasks);
    if (threads <= 1) {
        for (std::size_t index = 0; index < tasks; ++index) {
            body(index);
        }
        return;
    }
    const ScopedOpenCvSingleThread opencv_scope;
    std::atomic<std::size_t> next{0};
    const auto worker = [&]() {
        for (;;) {
            const std::size_t index = next.fetch_add(1, std::memory_order_relaxed);
            if (index >= tasks) {
                return;
            }
            body(index);
        }
    };
    std::vector<std::thread> pool;
    pool.reserve(threads - 1);
    for (unsigned worker_index = 1; worker_index < threads; ++worker_index) {
        pool.emplace_back(worker);
    }
    worker();
    for (std::thread& thread : pool) {
        thread.join();
    }
}

} // namespace aiaomr::common::detail
