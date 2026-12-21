#pragma once

// 五线谱记号（connector/slide）共用的裁片几何 helper：坐标一律是裁片像素。
// clamp_rect 把右/下开区间 [x0,x1)×[y0,y1) 夹到图像内；expanded/beam_box 都经它换算成
// 裁片内矩形，再交给 blank_rect 抹墨。空 rect 与退化区间的返回值由本文件钉住，
// 不要替换成 common::clamp/expand：common::clamp 退化时返回 {0,0,0,0}；common::expand
// 空 rect 原样返回，且整框在画外时远端不夹取、可能得到负宽高。
// 内部头，只允许 src/measure/ 内 include。

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {

// 符干/符尾/横梁框统一外扩的像素数：覆盖抗锯齿墨边与 1px 取整余量。
inline constexpr int kExpandPx = 1;

// [x0,x1)×[y0,y1) 夹到 [0,width]×[0,height] 后转 Rect；保留夹取后的 x/y（即使长度退化到 0）。
inline common::Rect clamp_rect(int x0, int y0, int x1, int y1, int width, int height) {
    x0 = std::clamp(x0, 0, width);
    y0 = std::clamp(y0, 0, height);
    x1 = std::clamp(x1, 0, width);
    y1 = std::clamp(y1, 0, height);
    return common::Rect{x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
}

// 把 rect 区域的墨清零；空 rect 不动作。调用方需先保证 rect 已夹到图像内。
inline void blank_rect(cv::Mat& ink, const common::Rect& rect) {
    if (rect.empty()) {
        return;
    }
    ink(cv::Rect(rect.x, rect.y, rect.width, rect.height)).setTo(0);
}

// rect 外扩 kExpandPx 后夹到图像内；空 rect 会得到围绕其原点的 2x2 框（历史语义，保留）。
inline common::Rect expanded(const common::Rect& rect, int width, int height) {
    return clamp_rect(rect.x - kExpandPx, rect.y - kExpandPx, rect.x1() + kExpandPx,
                      rect.y1() + kExpandPx, width, height);
}

// 点相对符头框的 x/y 间隙（框外为正，框内为 0）；符头关联、pair 端点锚定与弧端点代价共用。
inline std::pair<double, double> head_point_gap(const NoteHead& head, const common::PointF& point) {
    const double dx = std::max({static_cast<double>(head.box.x) - point.x,
                                static_cast<double>(point.x) - head.box.x1(), 0.0});
    const double dy = std::max({static_cast<double>(head.box.y) - point.y,
                                static_cast<double>(point.y) - head.box.y1(), 0.0});
    return {dx, dy};
}

// 横梁四边形 quad 的外接框（左上 floor、右下 ceil），再外扩 kExpandPx 并夹到图像内。
// 与 clamp_rect 一样用右/下开区间，再外扩 1px。
inline common::Rect beam_box(const BeamMark& beam, int width, int height) {
    int left = static_cast<int>(std::floor(beam.quad[0].x));
    int right = static_cast<int>(std::ceil(beam.quad[0].x));
    int top = static_cast<int>(std::floor(beam.quad[0].y));
    int bottom = static_cast<int>(std::ceil(beam.quad[0].y));
    for (const common::PointF& point : beam.quad) {
        left = std::min(left, static_cast<int>(std::floor(point.x)));
        right = std::max(right, static_cast<int>(std::ceil(point.x)));
        top = std::min(top, static_cast<int>(std::floor(point.y)));
        bottom = std::max(bottom, static_cast<int>(std::ceil(point.y)));
    }
    return clamp_rect(left - kExpandPx, top - kExpandPx, right + kExpandPx + 1,
                      bottom + kExpandPx + 1, width, height);
}

// 符头 x 索引：按 cx 排一次，连音弧/滑线只查端点附近的局部符头。
// 只做范围查询，不包含任何判定阈值；所有长度单位随调用方（px）。
class HeadIndex {
  public:
    explicit HeadIndex(const std::vector<NoteHead>& heads) : heads_(heads) {
        order_.resize(heads.size());
        for (std::size_t index = 0; index < heads.size(); ++index) {
            order_[index] = static_cast<int>(index);
            max_half_width_ =
                std::max(max_half_width_,
                         std::abs(static_cast<double>(heads[index].cx) - heads[index].box.x));
            max_half_width_ =
                std::max(max_half_width_,
                         std::abs(static_cast<double>(heads[index].box.x1()) - heads[index].cx));
        }
        std::sort(order_.begin(), order_.end(), [this](int left, int right) {
            const NoteHead& a = heads_[static_cast<std::size_t>(left)];
            const NoteHead& b = heads_[static_cast<std::size_t>(right)];
            if (a.cx != b.cx) {
                return a.cx < b.cx;
            }
            if (a.cy != b.cy) {
                return a.cy < b.cy;
            }
            return left < right;
        });
    }

    // heads 下标，满足 |cx - x| <= radius，按 (cx, cy, 下标) 排序。
    std::vector<int> near_x(double x, double radius) const {
        const double low = x - radius;
        const double high = x + radius;
        const auto first =
            std::lower_bound(order_.begin(), order_.end(), low, [this](int index, double value) {
                return static_cast<double>(heads_[static_cast<std::size_t>(index)].cx) < value;
            });
        const auto last =
            std::upper_bound(first, order_.end(), high, [this](double value, int index) {
                return value < static_cast<double>(heads_[static_cast<std::size_t>(index)].cx);
            });
        return std::vector<int>(first, last);
    }

    // 是否有符头中心严格落在 (left_cx + margin, right_cx - margin)。
    bool has_between(double left_cx, double right_cx, double margin) const {
        const double low = left_cx + margin;
        const double high = right_cx - margin;
        if (!(low < high)) {
            return false;
        }
        const auto it =
            std::upper_bound(order_.begin(), order_.end(), low, [this](double value, int index) {
                return value < static_cast<double>(heads_[static_cast<std::size_t>(index)].cx);
            });
        return it != order_.end() &&
               static_cast<double>(heads_[static_cast<std::size_t>(*it)].cx) < high;
    }

    // 所有符头框相对 cx 的最大半宽（px）；调用方用它把“贴框边”容差换算成中心 x 窗口。
    double max_half_width() const {
        return max_half_width_;
    }

  private:
    const std::vector<NoteHead>& heads_;
    std::vector<int> order_;
    double max_half_width_{0.0};
};

} // namespace aiaomr::measure::detail::staff
