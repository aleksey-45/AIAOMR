#include "marks.hpp"

#include "../../internal/barline_evidence.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

// S3 barline + repeat 记号族：全系统竖线 → 线簇 → 每格左/右缘的小节线/反复记号，
// 以及谱表上方文字带的 xN 次数。products 只写 StructureMarks 对应字段，判定/顺序与拆分前一致。

namespace aiaomr::skeleton::detail {
namespace {

// 小节线/反复/xN/ending/导航判据来自旧 v0 tab/bars.py 与 skeleton_const.py，按新 deg 尺度
// 沿用；可调阈值由 SkeletonThresholds.marks 提供（默认 = 旧常量）。

BarlineKind classify_barline(const Cluster& cluster, double deg, int dots_left, int dots_right,
                             const SkeletonThresholds& thresholds) {
    if (dots_left >= 2 && dots_right >= 2) {
        return BarlineKind::kRepeatBoth;
    }
    if (dots_right >= 2) {
        return BarlineKind::kRepeatStart;
    }
    if (dots_left >= 2) {
        return BarlineKind::kRepeatEnd;
    }
    if (cluster.runs.size() >= 2) {
        bool thick = false;
        for (const Run& run : cluster.runs) {
            if (static_cast<double>(run.width()) / deg >= thresholds.marks.thick_line_deg) {
                thick = true;
                break;
            }
        }
        return thick ? BarlineKind::kFinal : BarlineKind::kDouble;
    }
    return BarlineKind::kSingle;
}

// 反复记号的 barline 结构证据：正向/反向反复线是双线（细+粗或两根细线），即使低分辨率下
// 两笔并成一条也会明显粗于单线（>= thick_line_deg）。单条细竖线（如和弦符干）不算。
bool has_repeat_barline_structure(const Cluster& cluster, double deg,
                                  const SkeletonThresholds& thresholds) {
    if (cluster.runs.size() >= 2) {
        return true;
    }
    const int width = cluster.last() - cluster.first() + 1;
    return static_cast<double>(width) / deg >= thresholds.marks.thick_line_deg;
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
    // marks 原 bar_strokes 的行带下限：高度 <4px 不扫竖线（split 无此门，仍走共享扫描 height>0）。
    if (std::min(gray.height, band_y1) - std::max(0, band_y0) < 4) {
        return;
    }

    // 1) 全系统竖线 → 线簇；按与 box 右缘的位置关系归类。与 split 共用
    // internal/barline_evidence 的扫描/聚簇，并显式保留 marks 口径：只扫五线带、覆盖 >=0.85、
    // 列间隙 bar_column_merge_deg、簇间距 repeat_gap_deg、不做深墨/细线过滤。
    const int column_gap =
        std::max(1, static_cast<int>(std::lround(thresholds.marks.bar_column_merge_deg * deg)));
    const BarScanSpec scan_spec{.x0 = scan_x0,
                                .x1 = scan_x1 + static_cast<int>(std::lround(deg)),
                                .y0 = band_y0,
                                .y1 = band_y1,
                                .cut = cut,
                                .coverage = thresholds.marks.bar_coverage,
                                .coverage_inclusive = true,
                                .core_ratio = 0.0,
                                .column_gap = column_gap,
                                .thin_filter_min_width = 0};
    std::vector<Cluster> clusters =
        cluster_bar_runs(scan_bar_runs(gray, scan_spec), thresholds.marks.repeat_gap_deg * deg);
    std::vector<int> boundary_hit(boxes.size(), -1);
    std::vector<BarlineKind> boundary_kind(boxes.size(), BarlineKind::kSingle);
    std::vector<int> left_hit(boxes.size(), 0);
    std::vector<BarlineKind> left_kind(boxes.size(), BarlineKind::kSingle);
    for (const Cluster& cluster : clusters) {
        const double center = cluster.center_x();
        int boundary = -1;
        for (std::size_t index = 0; index < boxes.size(); ++index) {
            if (std::abs(center - static_cast<double>(boxes[index].x1())) <=
                thresholds.marks.boundary_tol_deg * deg) {
                boundary = static_cast<int>(index);
                break;
            }
        }
        // marks 的圆点窗：左右各内缩 1 列、外端 lround；行按未圆整 staff_top 的页面绝对坐标。
        const int dots_left =
            count_repeat_dots(gray, cut, staff_top, staff_bottom, RepeatDotRowFrame::kPageStaffTop,
                              static_cast<int>(std::lround(
                                  cluster.first() - thresholds.common.repeat_dot_reach_deg * deg)),
                              cluster.first() - 1, deg, thresholds);
        const int dots_right =
            count_repeat_dots(gray, cut, staff_top, staff_bottom, RepeatDotRowFrame::kPageStaffTop,
                              cluster.last() + 1,
                              static_cast<int>(std::lround(
                                  cluster.last() + thresholds.common.repeat_dot_reach_deg * deg)),
                              deg, thresholds);
        const BarlineKind kind = classify_barline(cluster, deg, dots_left, dots_right, thresholds);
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
                     common::Rect{cluster.first(), band_y0, cluster.last() - cluster.first() + 1,
                                  band_y1 - band_y0}});
            } else {
                boundary_hit[static_cast<std::size_t>(boundary)] = 1;
                boundary_kind[static_cast<std::size_t>(boundary)] = kind;
            }
            continue;
        }
        // 不在任何 box 右缘：只有**系统首格**（box 0）可能容纳被 measure_split 当系统装饰的
        // 起始反复记号（系统首 |:）——记在首格左缘；且必须有 barline 结构证据（repeat 双线/
        // 粗线 + 右侧圆点）。内部格里的单条竖线+圆点（和弦符干+附点）不是左缘 repeat_start；
        // 内部格的反复记号应落在分格边界（上面的 boundary 分支），其余忽略。
        if (kind == BarlineKind::kRepeatStart || kind == BarlineKind::kRepeatBoth) {
            const int box = box_containing(boxes, static_cast<int>(std::lround(center)));
            if (box == 0 && has_repeat_barline_structure(cluster, deg, thresholds)) {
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
