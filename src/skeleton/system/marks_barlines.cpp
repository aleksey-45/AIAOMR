#include "marks.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

// S3 barline + repeat 记号族：全系统竖线 → 线簇 → 每格左/右缘的小节线/反复记号，
// 以及谱表上方文字带的 xN 次数。products 只写 StructureMarks 对应字段，判定/顺序与拆分前一致。

namespace aiaomr::skeleton::detail {
namespace {

// 小节线/反复/xN/ending/导航判据来自旧 v0 tab/bars.py 与 skeleton_const.py，按新 deg 尺度
// 沿用；可调阈值由 SkeletonThresholds.marks 提供（默认 = 旧常量）。
// 反复圆点行的纵向位置（第 1.5/2.5 五线间距行）是结构位置，不是可调尺度。
constexpr std::array<double, 2> kRepeatDotRowsDeg = {1.5, 2.5};

struct BarStroke {
    int x0{0};
    int x1{0};
    int thickness() const { return x1 - x0 + 1; }
};

struct BarCluster {
    std::vector<BarStroke> strokes;
    int left() const { return strokes.front().x0; }
    int right() const { return strokes.back().x1; }
    double center() const {
        return static_cast<double>(left() + right()) / 2.0;
    }
};

std::vector<BarStroke> bar_strokes(const Gray& gray, double cut, int y0, int y1, int x0, int x1,
                                   double min_coverage, double deg,
                                   const SkeletonThresholds& thresholds) {
    std::vector<BarStroke> strokes;
    const int top = std::clamp(y0, 0, gray.height);
    const int bottom = std::clamp(y1, 0, gray.height);
    const int left = std::clamp(x0, 0, gray.width);
    const int right = std::clamp(x1, 0, gray.width);
    const int height = bottom - top;
    if (height < 4 || right <= left) {
        return strokes;
    }
    std::vector<int> columns;
    columns.reserve(static_cast<std::size_t>(right - left));
    for (int x = left; x < right; ++x) {
        int dark = 0;
        for (int y = top; y < bottom; ++y) {
            if (static_cast<double>(gray.at(x, y)) < cut) {
                ++dark;
            }
        }
        if (static_cast<double>(dark) / static_cast<double>(height) >= min_coverage) {
            columns.push_back(x);
        }
    }
    std::size_t index = 0;
    while (index < columns.size()) {
        const int start = columns[index];
        int end = start;
        while (index + 1 < columns.size() &&
               columns[index + 1] - end <=
                   std::max(1, static_cast<int>(std::lround(
                                   thresholds.marks.bar_column_merge_deg * deg)))) {
            ++index;
            end = columns[index];
        }
        strokes.push_back({start, end});
        ++index;
    }
    return strokes;
}

std::vector<BarCluster> bar_clusters(std::vector<BarStroke> strokes, double deg,
                                     const SkeletonThresholds& thresholds) {
    std::vector<BarCluster> clusters;
    const double gap = thresholds.marks.repeat_gap_deg * deg;
    for (const BarStroke& stroke : strokes) {
        if (!clusters.empty() &&
            static_cast<double>(stroke.x0 - clusters.back().right()) <= gap) {
            clusters.back().strokes.push_back(stroke);
        } else {
            BarCluster cluster;
            cluster.strokes.push_back(stroke);
            clusters.push_back(std::move(cluster));
        }
    }
    return clusters;
}

int repeat_dots(const Gray& gray, double cut, double staff_top, double staff_bottom, int x0,
                int x1, double deg, const SkeletonThresholds& thresholds) {
    const int y0 = std::max(0, static_cast<int>(std::lround(staff_top)));
    const int y1 = std::min(gray.height, static_cast<int>(std::lround(staff_bottom)) + 1);
    const int left = std::max(0, x0);
    const int right = std::min(gray.width, x1);
    if (right - left < 2 || y1 - y0 < 4) {
        return 0;
    }
    const InkBand band = ink_band(gray, cut, left, y0, right, y1);
    const std::vector<GlyphComponent> components = glyph_components(band);
    const double max_side = thresholds.common.repeat_dot_max_deg * deg;
    const double tolerance = thresholds.common.repeat_dot_row_tol_deg * deg;
    int dots = 0;
    for (const GlyphComponent& component : components) {
        if (component.width > max_side || component.height > max_side ||
            component.area < static_cast<int>(std::lround(thresholds.common.repeat_dot_min_area_deg2 * deg * deg))) {
            continue;
        }
        const double center_y =
            static_cast<double>(band.origin_y) + component.y + component.height / 2.0;
        for (const double row_deg : kRepeatDotRowsDeg) {
            const double row = staff_top + row_deg * deg;
            if (std::abs(center_y - row) <= tolerance) {
                ++dots;
                break;
            }
        }
    }
    return dots;
}

BarlineKind classify_barline(const BarCluster& cluster, double deg, int dots_left,
                             int dots_right, const SkeletonThresholds& thresholds) {
    if (dots_left >= 2 && dots_right >= 2) {
        return BarlineKind::kRepeatBoth;
    }
    if (dots_right >= 2) {
        return BarlineKind::kRepeatStart;
    }
    if (dots_left >= 2) {
        return BarlineKind::kRepeatEnd;
    }
    if (cluster.strokes.size() >= 2) {
        bool thick = false;
        for (const BarStroke& stroke : cluster.strokes) {
            if (static_cast<double>(stroke.thickness()) / deg >=
                thresholds.marks.thick_line_deg) {
                thick = true;
                break;
            }
        }
        return thick ? BarlineKind::kFinal : BarlineKind::kDouble;
    }
    return BarlineKind::kSingle;
}

// 读 xN 记号：token 形如 digits + x（kletka "4x"）或 x + digits。
bool read_times_token(const InkBand& band, const std::vector<GlyphComponent>& token,
                      int* times, const SkeletonThresholds& thresholds) {
    if (token.size() < 2) {
        return false;
    }
    struct DigitRead {
        bool ok{false};
        int value{0};
    };
    auto read_digit = [&](const GlyphComponent& glyph) {
        const auto [digit, score] = match_text_digit(band, glyph, thresholds);
        DigitRead read;
        read.ok = digit.has_value();
        read.value = digit.value_or(0);
        (void)score;
        return read;
    };
    // digits + x（末字形不是数字）
    {
        bool all_digits = true;
        int value = 0;
        for (std::size_t index = 0; index + 1 < token.size(); ++index) {
            const DigitRead read = read_digit(token[index]);
            if (!read.ok) {
                all_digits = false;
                break;
            }
            value = value * 10 + read.value;
        }
        const DigitRead last = read_digit(token.back());
        if (all_digits && !last.ok && value > 0) {
            *times = value;
            return true;
        }
    }
    // x + digits（首字形不是数字）
    {
        bool all_digits = true;
        int value = 0;
        for (std::size_t index = 1; index < token.size(); ++index) {
            const DigitRead read = read_digit(token[index]);
            if (!read.ok) {
                all_digits = false;
                break;
            }
            value = value * 10 + read.value;
        }
        const DigitRead first = read_digit(token.front());
        if (all_digits && !first.ok && value > 0) {
            *times = value;
            return true;
        }
    }
    return false;
}

}  // namespace

void detect_barlines(const Gray& gray, const SystemCore& system,
                     const std::vector<common::Rect>& boxes, double cut,
                     const SkeletonThresholds& thresholds, StructureMarks& marks) {
    const double deg = system.deg;
    const double staff_top = system.staff_lines.front();
    const double staff_bottom = system.staff_lines.back();
    const int scan_x0 = boxes.front().x;
    const int scan_x1 = boxes.back().x1();
    const int band_y0 = static_cast<int>(std::lround(staff_top));
    const int band_y1 = static_cast<int>(std::lround(staff_bottom)) + 1;

    // 1) 全系统竖线 → 线簇；每个簇按与 box 右缘的位置关系归类为边界或内部记号。
    const std::vector<BarStroke> strokes = bar_strokes(
        gray, cut, band_y0, band_y1, scan_x0,
        scan_x1 + static_cast<int>(std::lround(deg)), thresholds.marks.bar_coverage, deg,
        thresholds);
    std::vector<BarCluster> clusters = bar_clusters(strokes, deg, thresholds);
    std::vector<int> boundary_hit(boxes.size(), -1);
    std::vector<BarlineKind> boundary_kind(boxes.size(), BarlineKind::kSingle);
    std::vector<int> left_hit(boxes.size(), 0);
    std::vector<BarlineKind> left_kind(boxes.size(), BarlineKind::kSingle);
    for (const BarCluster& cluster : clusters) {
        const double center = cluster.center();
        int boundary = -1;
        for (std::size_t index = 0; index < boxes.size(); ++index) {
            if (std::abs(center - static_cast<double>(boxes[index].x1())) <=
                thresholds.marks.boundary_tol_deg * deg) {
                boundary = static_cast<int>(index);
                break;
            }
        }
        const int dots_left = repeat_dots(
            gray, cut, staff_top, staff_bottom,
            static_cast<int>(
                std::lround(cluster.left() - thresholds.common.repeat_dot_reach_deg * deg)),
            cluster.left() - 1, deg, thresholds);
        const int dots_right = repeat_dots(
            gray, cut, staff_top, staff_bottom, cluster.right() + 1,
            static_cast<int>(
                std::lround(cluster.right() + thresholds.common.repeat_dot_reach_deg * deg)),
            deg, thresholds);
        const BarlineKind kind =
            classify_barline(cluster, deg, dots_left, dots_right, thresholds);
        if (boundary >= 0) {
            if (kind == BarlineKind::kRepeatStart &&
                boundary + 1 < static_cast<int>(boxes.size())) {
                // 分格边界上的 |: 是**右侧格**的左缘（反复段首格）。记在左缘槽，
                // 不能与右格右边界共用槽位，否则会被同一格的普通小节线覆盖。
                left_hit[static_cast<std::size_t>(boundary) + 1] = 1;
                left_kind[static_cast<std::size_t>(boundary) + 1] = kind;
            } else if (kind == BarlineKind::kRepeatStart) {
                // 系统末边界上的 |: 属于下一系统首格；本系统没有该格，只 warning 不硬塞。
                marks.warnings.push_back(
                    {"repeat_start_at_system_end",
                     "repeat start barline at system end; owning measure is on the next system",
                     common::Rect{cluster.left(), band_y0, cluster.right() - cluster.left() + 1,
                                  band_y1 - band_y0}});
            } else {
                boundary_hit[static_cast<std::size_t>(boundary)] = 1;
                boundary_kind[static_cast<std::size_t>(boundary)] = kind;
            }
            continue;
        }
        // 不在任何 box 右缘：反复起始记号可能被 measure_split 当系统装饰丢掉（系统首个 |:），
        // 记在它所在的那一格左缘；没有圆点证据的孤立竖线是装饰，忽略。
        if (kind == BarlineKind::kRepeatStart || kind == BarlineKind::kRepeatBoth) {
            const int box = box_containing(boxes, static_cast<int>(std::lround(center)));
            if (box >= 0) {
                marks.barlines.push_back({box, kind, true});
            }
        }
    }
    for (std::size_t index = 0; index < boxes.size(); ++index) {
        if (left_hit[index] > 0) {
            marks.barlines.push_back({static_cast<int>(index), left_kind[index], true});
        }
        if (boundary_hit[index] > 0) {
            marks.barlines.push_back({static_cast<int>(index), boundary_kind[index], false});
        }
    }
    // 同一格的左缘记号排在右缘前（确定顺序；api 层再按 measure/side/kind 全局稳定排序）。
    std::sort(marks.barlines.begin(), marks.barlines.end(),
              [](const BarlineHit& a, const BarlineHit& b) {
                  if (a.box != b.box) {
                      return a.box < b.box;
                  }
                  if (a.left_edge != b.left_edge) {
                      return a.left_edge;
                  }
                  return static_cast<int>(a.kind) < static_cast<int>(b.kind);
              });
}

void detect_repeats(const InkBand& text_band,
                    const std::vector<std::vector<GlyphComponent>>& tokens,
                    const std::vector<common::Rect>& boxes, double deg,
                    const SkeletonThresholds& thresholds, StructureMarks& marks) {
    const int last_box = static_cast<int>(boxes.size()) - 1;
    const int x_times_x0 = static_cast<int>(std::lround(
        static_cast<double>(boxes.back().x1()) - thresholds.marks.x_times_back_deg * deg));
    const int x_times_x1 = static_cast<int>(std::lround(
        static_cast<double>(boxes.back().x1()) + thresholds.marks.x_times_forward_deg * deg));

    // 先找反复终止格，xN 次数记在它上面（无终止格则记在系统末格）。
    int repeat_end_box = -1;
    for (const BarlineHit& hit : marks.barlines) {
        if (hit.kind == BarlineKind::kRepeatEnd || hit.kind == BarlineKind::kRepeatBoth) {
            repeat_end_box = hit.box;
        }
    }
    for (const std::vector<GlyphComponent>& token : tokens) {
        const int token_x0 = text_band.origin_x + token.front().x;
        const int token_x1 = text_band.origin_x + token.back().x + token.back().width;
        const int token_center = (token_x0 + token_x1) / 2;
        if (token_center < x_times_x0 || token_center > x_times_x1) {
            continue;
        }
        int times = 0;
        if (!read_times_token(text_band, token, &times, thresholds)) {
            // 读不出次数不产 warning：候选区（系统右端）可能只是印刷号/装饰，
            // P 语料上逐系统报会淹没真正的问题（Lead 2026-11-17 反馈）。
            continue;
        }
        const int times_box = repeat_end_box >= 0 ? repeat_end_box : last_box;
        marks.repeats.push_back({times_box, times});
        break;
    }
}

}  // namespace aiaomr::skeleton::detail
