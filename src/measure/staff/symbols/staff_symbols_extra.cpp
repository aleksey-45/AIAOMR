#include "staff_symbols_extra.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

#include "../marks/accidental_scan.hpp"
#include "../../internal/dot_scan.hpp"
#include "../staff_common.hpp"

namespace aiaomr::measure::detail::staff {
namespace {

// 空心符头实测墨环宽度区间（deg）：现有 P/V 真实二分/全音符最小 1.12、最大 2.05；
// 高音八分音符的符尾湾（符干+符尾围出的竖长白隙）虽能过空心模板与洞闸，但剥掉谱线后
// 墨环宽只有 0.92–0.95（宽/高 0.76–0.83），不是符头。旧下限 0.85 会把这种符尾湾
// 收成二分音符（A1 detect staff_gallery bar 6/9 各多 2 个 hollow 假符头）。
constexpr double kHollowMinWidthDeg = 1.05;
constexpr double kHollowMaxWidthDeg = 2.05;

} // namespace

void detect_measure_signatures(const cv::Mat& binary, double deg,
                               const std::vector<float>& staff_lines,
                               const StaffSymbolOptions& options, StaffSymbols& symbols,
                               const std::vector<Accidental>& glyphs) {
    const auto accidentals_start = std::chrono::steady_clock::now();
    associate_accidentals(glyphs, deg, symbols.noteheads, options.accidentals,
                          symbols.accidentals);
    symbols.timings.accidentals =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - accidentals_start)
            .count();

    const auto dots_start = std::chrono::steady_clock::now();
    detect_dots(binary, deg, staff_lines, symbols.noteheads, options.dots, symbols.dots);
    symbols.timings.dots = std::chrono::duration<double, std::milli>(
                               std::chrono::steady_clock::now() - dots_start)
                               .count();
}

void append_shifted_extras(StaffSymbols& merged, const StaffSymbols& part, int dx, int dy) {
    const int head_base =
        static_cast<int>(merged.noteheads.size()) - static_cast<int>(part.noteheads.size());
    for (Accidental accidental : part.accidentals) {
        accidental.box.x += dx;
        accidental.box.y += dy;
        accidental.center_x += static_cast<float>(dx);
        accidental.center_y += static_cast<float>(dy);
        if (accidental.notehead_index >= 0) {
            accidental.notehead_index += head_base;
        }
        merged.accidentals.push_back(accidental);
    }
    for (DotMark dot : part.dots) {
        dot.box.x += dx;
        dot.box.y += dy;
        dot.center_x += static_cast<float>(dx);
        dot.center_y += static_cast<float>(dy);
        if (dot.notehead_index >= 0) {
            dot.notehead_index += head_base;
        }
        merged.dots.push_back(dot);
    }
    for (Evidence evidence : part.evidence) {
        evidence.box.x += dx;
        evidence.box.y += dy;
        merged.evidence.push_back(std::move(evidence));
    }
}


bool refine_head(const cv::Mat& ink_full, const std::vector<float>& staff_lines, double deg,
                 NoteHead& head) {
    const cv::Rect box(head.box.x, head.box.y, head.box.width, head.box.height);
    const cv::Rect clipped = box & cv::Rect(0, 0, ink_full.cols, ink_full.rows);
    if (clipped.empty()) {
        return true;
    }
    cv::Mat patch;
    cv::threshold(ink_full(clipped), patch, 0.5, 255, cv::THRESH_BINARY);
    patch.convertTo(patch, CV_8U);
    // 去掉穿过候选框的谱线，剩余墨迹才是符头本体。
    for (float line : staff_lines) {
        const int ly = static_cast<int>(std::lround(line));
        for (int dy = -1; dy <= 1; ++dy) {
            const int global_y = ly + dy;
            if (global_y >= clipped.y && global_y < clipped.br().y) {
                patch.row(global_y - clipped.y).setTo(0);
            }
        }
    }
    cv::Rect ink_box;
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int count = cv::connectedComponentsWithStats(patch, labels, stats, centroids, 8,
                                                       CV_32S);
    int largest = -1;
    int largest_area = 0;
    for (int index = 1; index < count; ++index) {
        const int area = stats.at<int>(index, cv::CC_STAT_AREA);
        if (area > largest_area) {
            largest_area = area;
            largest = index;
        }
    }
    // 面积阈值按 deg^2 归一（M-74：原固定 8px^2；0.028deg^2 在 deg≈17 时≈8px^2）。
    constexpr double kRefineMinAreaDeg2 = 0.028;
    const int refine_min_area =
        std::max(1, static_cast<int>(std::lround(kRefineMinAreaDeg2 * deg * deg)));
    if (largest > 0 && largest_area >= refine_min_area) {
        ink_box = cv::Rect{stats.at<int>(largest, cv::CC_STAT_LEFT),
                           stats.at<int>(largest, cv::CC_STAT_TOP),
                           stats.at<int>(largest, cv::CC_STAT_WIDTH),
                           stats.at<int>(largest, cv::CC_STAT_HEIGHT)};
        // 谱线行被擦后，符头可能上下分成两块；并把“与主体同 x 区间”的碎块并回，
        // 但不并左侧的 ♭/符干（x 区间不重叠）。
        for (int index = 1; index < count; ++index) {
            if (index == largest ||
                stats.at<int>(index, cv::CC_STAT_AREA) < refine_min_area) {
                continue;
            }
            const cv::Rect other{stats.at<int>(index, cv::CC_STAT_LEFT),
                                 stats.at<int>(index, cv::CC_STAT_TOP),
                                 stats.at<int>(index, cv::CC_STAT_WIDTH),
                                 stats.at<int>(index, cv::CC_STAT_HEIGHT)};
            const int overlap = std::min(ink_box.x + ink_box.width, other.x + other.width) -
                                std::max(ink_box.x, other.x);
            if (overlap < std::min(ink_box.width, other.width) / 2) {
                continue;
            }
            ink_box |= other;
        }
    } else {
        // 视频/模糊帧里符头可能被谱线切成细碎块：按行/列投影找“符头主体条带”，
        // 避免把上方/下方符干一起算进 bbox。
        std::vector<int> row_counts(patch.rows, 0);
        int max_row = 0;
        for (int row = 0; row < patch.rows; ++row) {
            row_counts[row] = cv::countNonZero(patch.row(row));
            max_row = std::max(max_row, row_counts[row]);
        }
        if (max_row < 3) {
            return true;
        }
        int top = -1;
        int bottom = -1;
        for (int row = 0; row < patch.rows; ++row) {
            if (row_counts[row] >= std::max(2, max_row / 2)) {
                if (top < 0) {
                    top = row;
                }
                bottom = row;
            }
        }
        if (top < 0) {
            return true;
        }
        int left = patch.cols;
        int right = -1;
        for (int row = top; row <= bottom; ++row) {
            for (int x = 0; x < patch.cols; ++x) {
                if (patch.at<uint8_t>(row, x) != 0) {
                    left = std::min(left, x);
                    right = std::max(right, x);
                }
            }
        }
        if (right < left) {
            return true;
        }
        ink_box = cv::Rect{left, top, right - left + 1, bottom - top + 1};
    }
    const double height_deg = ink_box.height / deg;
    const double aspect = ink_box.height > 0
                              ? static_cast<double>(ink_box.width) / ink_box.height
                              : 0.0;
    if (height_deg < 0.55 || aspect > 2.2 || aspect < 0.60) {
        return false;
    }
    // 候选框可能带着紧贴的 ♭/符干；按收紧后的 bbox 写回符头。
    head.box = common::Rect{clipped.x + ink_box.x, clipped.y + ink_box.y, ink_box.width,
                            ink_box.height};
    head.cx = static_cast<float>(head.box.x) + head.box.width / 2.0f;
    head.cy = static_cast<float>(head.box.y) + head.box.height / 2.0f;
    head.width_deg = static_cast<float>(head.box.width / deg);
    head.height_deg = static_cast<float>(head.box.height / deg);
    head.aspect = head.width_deg / std::max(1.0f, head.height_deg);
    // 收紧后重判实心/空心：连 ♭/符干 会制造假白洞；用洞面积 + 去谱线行墨迹填充率修正。
    const cv::Rect tight_rect(head.box.x, head.box.y, head.box.width, head.box.height);
    cv::Mat tight;
    cv::threshold(ink_full(tight_rect), tight, 0.5, 255, cv::THRESH_BINARY);
    tight.convertTo(tight, CV_8U);
    std::vector<std::vector<cv::Point>> contours;
    std::vector<cv::Vec4i> hierarchy;
    cv::findContours(tight, contours, hierarchy, cv::RETR_CCOMP, cv::CHAIN_APPROX_SIMPLE);
    double hole_area = 0.0;
    for (std::size_t contour_index = 0; contour_index < contours.size(); ++contour_index) {
        if (hierarchy[contour_index][3] >= 0) {
            hole_area += cv::contourArea(contours[contour_index]);
        }
    }
    cv::Mat erased_tight = tight.clone();
    int valid_rows = 0;
    for (int row = 0; row < tight.rows; ++row) {
        const int global_y = head.box.y + row;
        bool on_line = false;
        for (float line : staff_lines) {
            if (std::abs(global_y - static_cast<int>(std::lround(line))) <= 1) {
                on_line = true;
                break;
            }
        }
        if (on_line) {
            erased_tight.row(row).setTo(0);
        } else {
            ++valid_rows;
        }
    }
    const double ink_fraction =
        valid_rows > 0
            ? static_cast<double>(cv::countNonZero(erased_tight)) / (valid_rows * tight.cols)
            : 1.0;
    const double box_area = std::max(1, tight.rows * tight.cols);
    bool crosses_staff_line = false;
    for (float line : staff_lines) {
        if (line >= static_cast<float>(head.box.y) &&
            line < static_cast<float>(head.box.y1())) {
            crosses_staff_line = true;
            break;
        }
    }
    if (head.fill == NoteHeadFill::kHollow && ink_fraction >= 0.66 &&
        (hole_area < 0.06 * box_area ||
         (crosses_staff_line && hole_area < 0.15 * box_area))) {
        // 谱线穿过空心头时白洞会被切成两半；用填充率兜底，避免把实心符头判成空心。
        head.fill = NoteHeadFill::kFilled;
    }
    const double width_deg = static_cast<double>(ink_box.width) / deg;
    // 实心符头真实宽度 p90≈1.29deg / 空心 1.12–2.05deg；超界基本是梁/黑块被大模板罩住。
    if (head.fill == NoteHeadFill::kFilled && width_deg > 1.55) {
        return false;
    }
    if (head.fill == NoteHeadFill::kHollow &&
        (width_deg < kHollowMinWidthDeg || width_deg > kHollowMaxWidthDeg)) {
        return false;
    }
    return true;
}

}  // namespace aiaomr::measure::detail::staff
