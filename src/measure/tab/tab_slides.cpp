#include "tab_slides.hpp"

#include <cstdio>
#include <cstdlib>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

// TAB 滑音斜线检测：纯几何（无模型、无 IO）。判据与旧 v0 locate/tab/slides.py 对齐：
//   - TAB 带（弦线上下各放宽 0.5 弦距，与 tab_digits / v0 band_geometry 同口径）二值 ink；
//   - cv::HoughLinesP 找短线段（minLineLength=0.5 弦距、maxLineGap=0.2 弦距、投票阈值同 0.2
//   弦距）；
//   - 角度 20°–75°、长度 ≥0.5 弦距；线段外接框与某数字块重叠 > self_overlap 视为数字笔画剔除；
//   - 关联数字块：中心 |dy| ≤1.5 弦距、水平间隙 ≤1.2 弦距，取间隙最小者；
//   - 从左到右看 y 变小=up；side 是斜线在数字的左侧还是右侧；同块同侧只留最长。
// 语义映射只做“斜线贴数字”能确定的四种；两个数字之间的斜线没有字母证据，不猜 shift/legato。

namespace aiaomr::measure::detail {
namespace {

// TAB 滑音斜线沿墨迹追踪：Hough 在 10–20° 浅斜线上只报出靠近一端的一小段，沿原斜率窄带
// 把线段补到真实墨迹端点，再做数字关联/两侧块检查。
// 坐标：TAB 带内像素（y 相对 band_top）；长度单位 spacing（弦距）。
constexpr double kInkTrackHalfWidthDeg = 0.18;
constexpr double kSlideContinuationMaxDeg = 2.5;
struct TabSlideSegment {
    int x1{0};
    int y1{0};
    int x2{0};
    int y2{0};
};

using Segment = TabSlideSegment;

// 沿斜线方向追踪实际墨迹，把 Hough 截短的线段补到真实端点：10–20° 的连音滑线（3—6）
// 常被弦线/数字切断，Hough 只报出靠近一端的一小段，会被误判成单侧斜线。追踪只沿原斜率
// 的窄带找连续墨迹（允许 hough_gap 的短断口），补完后重新做数字关联/两侧块检查。
TabSlideSegment extend_tab_slide_along_ink(const std::vector<std::uint8_t>& ink_mask, int width,
                                           int height, const TabSlideSegment& segment,
                                           double spacing, double hough_gap_deg) {
    TabSlideSegment result = segment;
    const int dx = segment.x2 - segment.x1;
    const int dy = segment.y2 - segment.y1;
    if (dx <= 0) {
        return result;
    }
    const double slope = static_cast<double>(dy) / static_cast<double>(dx);
    const int radius = std::max(1, static_cast<int>(std::lround(kInkTrackHalfWidthDeg * spacing)));
    const int max_extra =
        std::max(1, static_cast<int>(std::lround(kSlideContinuationMaxDeg * spacing)));
    const int max_gap = std::max(1, static_cast<int>(std::lround(hough_gap_deg * spacing)));
    const auto track = [&](int start_x, int start_y, int direction) {
        int last_x = start_x;
        int last_y = start_y;
        int gap = 0;
        for (int step = 1; step <= max_extra; ++step) {
            const int x = start_x + direction * step;
            if (x < 0 || x >= width) {
                break;
            }
            const int center = static_cast<int>(std::lround(
                static_cast<double>(start_y) + slope * static_cast<double>(x - start_x)));
            int sum = 0;
            int count = 0;
            for (int offset = -radius; offset <= radius; ++offset) {
                const int y = center + offset;
                if (y < 0 || y >= height) {
                    continue;
                }
                if (ink_mask[static_cast<std::size_t>(y) * width + x] == 0) {
                    continue;
                }
                sum += y;
                ++count;
            }
            if (count > 0) {
                last_x = x;
                last_y = sum / count;
                gap = 0;
            } else if (++gap > max_gap) {
                break;
            }
        }
        return std::pair<int, int>{last_x, last_y};
    };
    const auto right = track(segment.x2, segment.y2, 1);
    const auto left = track(segment.x1, segment.y1, -1);
    result.x2 = right.first;
    result.y2 = right.second;
    result.x1 = left.first;
    result.y1 = left.second;
    return result;
}

// Hough 的 minLineLength 只是“检测辅助”下限：滑音线常被一串横向弦线截断成两段，
// 用 0.5 弦距当 Hough 下限会漏（实测 old_man_and_sea cell 11 `8` 右侧的 `\` 就漏），
// 真正的 0.5 弦距长度闸在 filter_segment 里。
constexpr double kHoughMinLengthRatio = 0.30;
constexpr int kMinHoughVotes = 8;

uint8_t gray_of(const common::Image& image, int x, int y) {
    const uint8_t* pixel = image.pixel(x, y);
    if (image.channels == 1) {
        return pixel[0];
    }
    return static_cast<uint8_t>(
        (static_cast<int>(pixel[0]) + static_cast<int>(pixel[1]) + static_cast<int>(pixel[2])) / 3);
}

int overlap_area(const common::Rect& rect, const common::Rect& block) {
    const int x0 = std::max(rect.x, block.x);
    const int x1 = std::min(rect.x1(), block.x1());
    const int y0 = std::max(rect.y, block.y);
    const int y1 = std::min(rect.y1(), block.y1());
    return std::max(0, x1 - x0) * std::max(0, y1 - y0);
}

// 一条 Hough 线段 → 过滤后的斜线候选；不是“贴数字的斜线”时返回 nullopt。
std::optional<Segment> filter_segment(const cv::Vec4i& line, int band_top,
                                      const std::vector<TabBlock>& blocks, double spacing,
                                      const MeasureThresholds::TabSlides& thresholds,
                                      int& block_index, bool& side_left) {
    Segment segment;
    segment.x1 = line[0];
    segment.y1 = line[1];
    segment.x2 = line[2];
    segment.y2 = line[3];
    if (segment.x1 > segment.x2) {
        std::swap(segment.x1, segment.x2);
        std::swap(segment.y1, segment.y2);
    }
    const int dx = segment.x2 - segment.x1;
    const int dy = segment.y2 - segment.y1;
    if (dx <= 0) {
        return std::nullopt; // 竖直段：不在滑音角度范围内
    }
    const double length = std::hypot(static_cast<double>(dx), static_cast<double>(dy));
    const double min_length = std::max(1.0, thresholds.min_length_deg * spacing);
    if (length < min_length) {
        return std::nullopt;
    }
    const double angle_deg =
        std::atan2(static_cast<double>(std::abs(dy)), static_cast<double>(dx)) * 180.0 /
        std::acos(-1.0);
    if (angle_deg < thresholds.min_angle_deg || angle_deg > thresholds.max_angle_deg) {
        return std::nullopt;
    }

    const common::Rect box{segment.x1, band_top + std::min(segment.y1, segment.y2), dx,
                           std::abs(dy)};
    // 线段外接框大部分落在某个数字块内部 = 数字自己的笔画，不是滑音。
    const int segment_area = std::max(1, box.area());
    for (const TabBlock& block : blocks) {
        if (block.box.empty()) {
            continue;
        }
        if (static_cast<double>(overlap_area(box, block.box)) / segment_area >
            thresholds.self_overlap) {
            return std::nullopt;
        }
    }

    // 关联最近的数字块：纵向中心偏差、水平间隙双闸；斜线必须与数字块隔开（重叠即数字笔画）。
    const double center_y = box.y + box.height / 2.0;
    const double max_gap = thresholds.max_link_gap_deg * spacing;
    const double max_dy = thresholds.max_center_dy_deg * spacing;
    int best_index = -1;
    bool best_left = false;
    double best_gap = 0.0;
    for (std::size_t index = 0; index < blocks.size(); ++index) {
        const common::Rect& block = blocks[index].box;
        if (block.empty()) {
            continue;
        }
        const double block_center_y = block.y + block.height / 2.0;
        if (std::abs(center_y - block_center_y) > max_dy) {
            continue;
        }
        double gap = 0.0;
        bool left = false;
        if (block.x >= box.x1()) {
            gap = static_cast<double>(block.x - box.x1());
            left = true; // 数字在斜线右侧 => 斜线在数字左侧
        } else if (block.x1() <= box.x) {
            gap = static_cast<double>(box.x - block.x1());
            left = false;
        } else {
            // 水平投影与数字块相交：斜线压在数字上（数字笔画/括号），不是旁边的滑音线。
            // 只靠 self_overlap>0.5 会在 0.44–0.50 附近漏掉这类笔画弦，这里用“必须隔开”兜底。
            continue;
        }
        if (gap > max_gap) {
            continue;
        }
        if (best_index < 0 || gap < best_gap) {
            best_index = static_cast<int>(index);
            best_left = left;
            best_gap = gap;
        }
    }
    if (best_index < 0) {
        return std::nullopt;
    }
    // 斜线两侧都有数字块：可能是 shift/legato 滑音，需要字母证据；没有就不猜、不输出。
    // 用“块中心在斜线框中心的哪一侧”判对侧，允许对侧块与延长后的斜线框部分重叠
    // （10–20° 的 3—6 连音滑线会一直画到对侧数字边上）。
    const double box_center_x = box.x + box.width / 2.0;
    for (std::size_t index = 0; index < blocks.size(); ++index) {
        if (static_cast<int>(index) == best_index) {
            continue;
        }
        const common::Rect& other = blocks[index].box;
        if (other.empty()) {
            continue;
        }
        const double other_center_y = other.y + other.height / 2.0;
        if (std::abs(center_y - other_center_y) > max_dy) {
            continue;
        }
        const double other_center_x = other.x + other.width / 2.0;
        const bool other_left = other_center_x < box_center_x;
        if (best_left && other_left) {
            // 斜线在最优块左侧：对侧 = 更左边还有块。
            const double gap = std::max(0.0, static_cast<double>(box.x) - other.x1());
            if (gap <= max_gap) {
                return std::nullopt;
            }
        } else if (!best_left && !other_left) {
            const double gap = std::max(0.0, static_cast<double>(other.x) - box.x1());
            if (gap <= max_gap) {
                return std::nullopt;
            }
        }
    }
    block_index = best_index;
    side_left = best_left;
    return segment;
}

// 沿线段回采真实墨迹折线（每列在预测 y 附近取墨迹行质心）；墨迹不足两点时退化为线段端点。
// `supported_columns` 非空时写回“跟踪带内实际有墨的列数”（在端点退化之前统计），供
// 连续性校验区分连续笔画与 Hough 跨两块分离墨迹桥接出的假斜线；端点退化不计入该值。
std::vector<common::PointF> ink_points_of(const std::vector<uint8_t>& ink_mask, int width,
                                          int height, int band_top, const Segment& segment,
                                          double spacing, int* supported_columns = nullptr) {
    std::vector<common::PointF> points;
    const int dx = segment.x2 - segment.x1;
    const int radius = std::max(1, static_cast<int>(std::lround(kInkTrackHalfWidthDeg * spacing)));
    const double slope =
        dx == 0 ? 0.0 : static_cast<double>(segment.y2 - segment.y1) / static_cast<double>(dx);
    points.reserve(static_cast<std::size_t>(dx) + 1);
    for (int x = segment.x1; x <= segment.x2; ++x) {
        const double expected =
            static_cast<double>(segment.y1) + slope * static_cast<double>(x - segment.x1);
        const int center = static_cast<int>(std::lround(expected));
        int sum = 0;
        int count = 0;
        for (int offset = -radius; offset <= radius; ++offset) {
            const int y = center + offset;
            if (y < 0 || y >= height) {
                continue;
            }
            if (ink_mask[static_cast<std::size_t>(y) * width + x] == 0) {
                continue;
            }
            sum += y;
            ++count;
        }
        if (count > 0) {
            points.push_back(
                common::PointF{static_cast<float>(x),
                               static_cast<float>(band_top) + static_cast<float>(sum) / count});
        }
    }
    if (supported_columns != nullptr) {
        *supported_columns = static_cast<int>(points.size());
    }
    if (points.size() < 2) {
        points = {common::PointF{static_cast<float>(segment.x1),
                                 static_cast<float>(band_top + segment.y1)},
                  common::PointF{static_cast<float>(segment.x2),
                                 static_cast<float>(band_top + segment.y2)}};
    }
    return points;
}

} // namespace

std::optional<SlideKind> slide_kind_for(bool side_left, bool up) {
    if (side_left) {
        return up ? SlideKind::kIntoFromBelow : SlideKind::kIntoFromAbove;
    }
    return up ? SlideKind::kOutUpwards : SlideKind::kOutDownwards;
}

bool margin_slide_accepted(const common::Rect& box, int image_width) {
    if (image_width <= 0) {
        return false;
    }
    constexpr int kEdgeBandPx = 2;
    const int left = box.x;
    const int right = box.x + box.width;
    if (left >= 0 && right <= image_width) {
        return true;
    }
    // 贴边判据必须同时看“框的可见段是否碰到边界”：只看 x<=2 会让整条落在左邻域
    // （x 为负）的斜线恒真；右邻域同理。边界带 ±2px 吸收抗锯齿/取整误差。
    const bool touches_left = left <= kEdgeBandPx && right >= -kEdgeBandPx;
    const bool touches_right =
        right >= image_width - kEdgeBandPx && left <= image_width + kEdgeBandPx;
    return touches_left || touches_right;
}

std::vector<TabSlide> detect_slides_in_ink(const std::vector<uint8_t>& ink_mask, int width,
                                           int height, int band_top,
                                           const std::vector<TabBlock>& blocks, double spacing,
                                           const MeasureThresholds::TabSlides& thresholds) {
    std::vector<TabSlide> slides;
    if (width <= 2 || height <= 2 || !(spacing > 1.0) || blocks.empty() ||
        ink_mask.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) {
        return slides;
    }
    cv::Mat ink(height, width, CV_8UC1);
    std::memcpy(ink.data, ink_mask.data(), ink_mask.size());

    const int min_length_px =
        std::max(1, static_cast<int>(std::lround(kHoughMinLengthRatio * spacing)));
    const int max_gap_px =
        std::max(1, static_cast<int>(std::lround(thresholds.hough_gap_deg * spacing)));
    const int votes =
        std::max(kMinHoughVotes, static_cast<int>(std::lround(thresholds.hough_gap_deg * spacing)));
    std::vector<cv::Vec4i> segments;
    cv::HoughLinesP(ink, segments, 1.0, std::acos(-1.0) / 180.0, votes, min_length_px, max_gap_px);

    // (block_index, side) → 该侧最长的一条；同长保留先出现者（Hough 顺序确定）。
    std::map<std::pair<int, bool>, std::pair<Segment, double>> best;
    constexpr int kEdgeTouchPx = 2;
    // 候选斜线必须是“一条连续笔画”（rule_id=tab.slide.ink_continuity）：Hough 的 maxLineGap
    // 允许跨过短白隙，会把互不相连的两处墨迹（如反复记号的细竖线与下圆点）桥接成看似合法
    // 的短斜线。沿段用与证据折线同一跟踪带（±kInkTrackHalfWidthDeg·spacing）逐列回采，
    // 要求段内每一列都有墨；缺列即拒。判据是沿线列覆盖（dx+1 列），不引入新阈值/绝对 px，
    // 也不按单元/样本取常数。
    const auto ink_is_continuous = [&](const Segment& segment) {
        int supported_columns = 0;
        ink_points_of(ink_mask, width, height, band_top, segment, spacing, &supported_columns);
        return supported_columns == segment.x2 - segment.x1 + 1;
    };
    const auto collect_segments = [&](const std::vector<cv::Vec4i>& lines, bool fallback_view) {
        for (const cv::Vec4i& line : lines) {
            int block_index = -1;
            bool side_left = false;
            std::optional<Segment> segment =
                filter_segment(line, band_top, blocks, spacing, thresholds, block_index, side_left);
            if (!segment.has_value()) {
                continue;
            }
            const Segment extended = extend_tab_slide_along_ink(ink_mask, width, height, *segment,
                                                                spacing, thresholds.hough_gap_deg);
            if (extended.x1 != segment->x1 || extended.x2 != segment->x2 ||
                extended.y1 != segment->y1 || extended.y2 != segment->y2) {
                const cv::Vec4i extended_line{extended.x1, extended.y1, extended.x2, extended.y2};
                segment = filter_segment(extended_line, band_top, blocks, spacing, thresholds,
                                         block_index, side_left);
                if (!segment.has_value()) {
                    continue;
                }
            }
            if (!ink_is_continuous(*segment)) {
                continue;
            }
            const double dx = static_cast<double>(segment->x2 - segment->x1);
            const double dy = static_cast<double>(segment->y2 - segment->y1);
            const double length_deg = std::round(std::hypot(dx, dy) / spacing * 100.0) / 100.0;
            const std::pair<int, bool> key{block_index, side_left};
            const auto found = best.find(key);
            if (found == best.end() || (!fallback_view && length_deg > found->second.second)) {
                best[key] = {*segment, length_deg};
            }
        }

        // M-79：跨小节边界的滑音（`1/5` 的 1 在上一格、5 在本格）在本格只看到半截斜线：
        // 斜线触及裁片左/右边缘、且另一侧有数字块时，按“进入/离开本格”生成 slide_in/out，
        // 不依赖邻格数据；边缘容差用 2px 抗锯齿下限，其余长度/角度/纵向偏差沿用同一套 deg 闸。
        for (const cv::Vec4i& line : lines) {
            Segment segment;
            segment.x1 = std::min(line[0], line[2]);
            segment.x2 = std::max(line[0], line[2]);
            segment.y1 = line[0] <= line[2] ? line[1] : line[3];
            segment.y2 = line[0] <= line[2] ? line[3] : line[1];
            const bool from_left = segment.x1 <= kEdgeTouchPx;
            const bool from_right = segment.x2 >= width - 1 - kEdgeTouchPx;
            if (!from_left && !from_right) {
                continue;
            }
            const int dx = segment.x2 - segment.x1;
            const int dy = segment.y2 - segment.y1;
            if (dx <= 0) {
                continue;
            }
            const double length = std::hypot(static_cast<double>(dx), static_cast<double>(dy));
            const double min_length =
                std::max(1.0, 0.5 * thresholds.min_length_deg * spacing); // 边界半截线放宽一半
            if (length < min_length) {
                continue;
            }
            const double angle_deg =
                std::atan2(static_cast<double>(std::abs(dy)), static_cast<double>(dx)) * 180.0 /
                std::acos(-1.0);
            if (angle_deg < thresholds.min_angle_deg || angle_deg > thresholds.max_angle_deg) {
                continue;
            }
            const common::Rect box{segment.x1, band_top + std::min(segment.y1, segment.y2), dx,
                                   std::abs(dy)};
            const double center_y = box.y + box.height / 2.0;
            const double max_gap = thresholds.max_link_gap_deg * spacing;
            const double max_dy = thresholds.max_center_dy_deg * spacing;
            int best_index = -1;
            bool best_left = false;
            double best_gap = max_gap;
            for (std::size_t index = 0; index < blocks.size(); ++index) {
                const common::Rect& block = blocks[index].box;
                if (block.empty()) {
                    continue;
                }
                if (std::abs(center_y - (block.y + block.height / 2.0)) > max_dy) {
                    continue;
                }
                double gap = -1.0;
                bool left = false;
                if (from_left && block.x >= box.x1()) {
                    gap = static_cast<double>(block.x - box.x1());
                    left = true; // 数字在右侧 => 斜线从左边进入
                } else if (from_right && block.x1() <= box.x) {
                    gap = static_cast<double>(box.x - block.x1());
                    left = false; // 数字在左侧 => 斜线向右边离开
                }
                if (gap < 0.0 || gap > best_gap) {
                    continue;
                }
                best_gap = gap;
                best_index = static_cast<int>(index);
                best_left = left;
            }
            if (best_index < 0) {
                continue;
            }
            if (!ink_is_continuous(segment)) {
                continue;
            }
            const std::pair<int, bool> key{best_index, best_left};
            const double length_deg = std::round(length / spacing * 100.0) / 100.0;
            const auto found = best.find(key);
            if (found == best.end() || (!fallback_view && length_deg > found->second.second)) {
                best[key] = {segment, length_deg};
            }
        }
    };
    collect_segments(segments, /*fallback_view=*/false);

    // 弦线是贯穿整宽的横向墨线：斜线跨过它时斜线点会被横向线吸走，Hough 采样是否命中随
    // 裁片/压缩波动（old_man screenshot cell11 的 `\` 在原视图/邻域扩展视图都漏）。原视图
    // 一条滑线都找不到时才启用“清零弦线行”的第二视图：斜线在缺口两侧仍共线，由
    // maxLineGap 跨过；这是补检兜底，不复写原视图已检出的框/点，既有输出保持不变。
    if (best.empty()) {
        cv::Mat line_cleared = ink.clone();
        for (int y = 0; y < height; ++y) {
            int dark = 0;
            for (int x = 0; x < width; ++x) {
                dark += line_cleared.at<uint8_t>(y, x) != 0 ? 1 : 0;
            }
            if (dark * 2 >= width) {
                std::memset(line_cleared.ptr<uint8_t>(y), 0, static_cast<std::size_t>(width));
            }
        }
        std::vector<cv::Vec4i> fallback_segments;
        cv::HoughLinesP(line_cleared, fallback_segments, 1.0, std::acos(-1.0) / 180.0, votes,
                        min_length_px, max_gap_px);
        collect_segments(fallback_segments, /*fallback_view=*/true);
    }
    slides.reserve(best.size());
    for (const auto& [key, value] : best) {
        const Segment& segment = value.first;
        const common::Rect box{segment.x1, band_top + std::min(segment.y1, segment.y2),
                               segment.x2 - segment.x1, std::abs(segment.y2 - segment.y1)};
        TabSlide slide;
        slide.block_index = key.first;
        slide.side_left = key.second;
        slide.up = segment.y2 < segment.y1;
        slide.box = box;
        slide.ink = ink_points_of(ink_mask, width, height, band_top, segment, spacing);
        slide.length_deg = value.second;
        slides.push_back(std::move(slide));
    }
    return slides;
}

std::vector<TabSlide> detect_tab_slides(const common::Image& image,
                                        const std::vector<float>& tab_lines,
                                        const std::vector<TabBlock>& blocks, double spacing,
                                        const MeasureThresholds& thresholds) {
    if (image.empty() || tab_lines.size() < 2 || !(spacing > 1.0) || blocks.empty()) {
        return {};
    }
    const int width = image.width;
    const int height = image.height;
    // 与 tab_digits 一致：裁片自身 (min+max)/2 二值化，TAB 带弦线上下各放宽 0.5 弦距。
    int minimum = 255;
    int maximum = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int value = gray_of(image, x, y);
            minimum = std::min(minimum, value);
            maximum = std::max(maximum, value);
        }
    }
    if (maximum - minimum < kMinGraySpan) {
        return {};
    }
    const int cut = (minimum + maximum) / 2;
    const int band_top =
        std::max(0, static_cast<int>(std::lround(static_cast<double>(tab_lines.front()) -
                                                 thresholds.tab_digits.band_pad_deg * spacing)));
    const int band_bottom = std::min(
        height, static_cast<int>(std::lround(static_cast<double>(tab_lines.back()) +
                                             thresholds.tab_digits.band_pad_deg * spacing)) +
                    1);
    if (band_bottom - band_top < 3) {
        return {};
    }
    const int band_height = band_bottom - band_top;
    std::vector<uint8_t> ink(static_cast<std::size_t>(width) * band_height, 0);
    for (int y = 0; y < band_height; ++y) {
        for (int x = 0; x < width; ++x) {
            ink[static_cast<std::size_t>(y) * width + x] =
                gray_of(image, x, band_top + y) < cut ? 1 : 0;
        }
    }
    return detect_slides_in_ink(ink, width, band_height, band_top, blocks, spacing,
                                thresholds.tab_slides);
}

} // namespace aiaomr::measure::detail
