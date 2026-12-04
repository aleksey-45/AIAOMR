#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// TAB 线组定位：runs 直扫完整组 → 灰度重扫补浅色线 → 不完整组兜底。兜底链路存在的原因是
// measure 层会因 TAB 弦数不足 tab_strings_mismatch 弃权，能补全时不让它发生。

namespace aiaomr::skeleton::detail::lines {

bool plausible_tab_spacing(double spacing, double min_spacing) {
    // 真实 TAB 弦距 ≈1.5s；min_spacing 已是 1.2s，上限取 2.4s。
    return spacing > min_spacing && spacing <= min_spacing * 2.0;
}

namespace {

// 在任意 y 列表里枚举 count 条等距线：窗口最多 count+2 条，允许 1–2 条杂线插队。
// line_runs 的横梁/杂线过滤会给线组插入乱序线，连续窗口版 uniform_spacing 会整组失败。
std::optional<std::vector<int>> best_uniform_rows(const std::vector<int>& rows, std::size_t begin,
                                                  std::size_t end, int count, double min_spacing,
                                                  double tol) {
    if (count < 2 || begin >= end || static_cast<std::size_t>(count) > end - begin) {
        return std::nullopt;
    }
    const std::size_t window = std::min(end - begin, static_cast<std::size_t>(count) + 2);
    std::optional<std::vector<int>> best;
    double best_deviation = 1e9;
    const unsigned limit = 1u << static_cast<unsigned>(window);
    for (unsigned mask = 1; mask < limit; ++mask) {
        int bits = 0;
        for (unsigned value = mask; value != 0; value &= value - 1) {
            ++bits;
        }
        if (bits != count) {
            continue;
        }
        std::vector<int> picked;
        picked.reserve(static_cast<std::size_t>(count));
        for (std::size_t bit = 0; bit < window; ++bit) {
            if ((mask & (1u << bit)) != 0) {
                picked.push_back(rows[begin + bit]);
            }
        }
        std::vector<int> gaps;
        gaps.reserve(picked.size() - 1);
        for (std::size_t i = 1; i < picked.size(); ++i) {
            gaps.push_back(picked[i] - picked[i - 1]);
        }
        std::vector<int> sorted_gaps = gaps;
        std::sort(sorted_gaps.begin(), sorted_gaps.end());
        const int median = sorted_gaps[sorted_gaps.size() / 2];
        if (median <= 0 || static_cast<double>(median) < min_spacing) {
            continue;
        }
        double deviation = 0.0;
        bool uniform = true;
        for (const int gap : gaps) {
            const double relative =
                std::abs(static_cast<double>(gap) - median) / static_cast<double>(median);
            deviation = std::max(deviation, relative);
            if (relative > tol) {
                uniform = false;
                break;
            }
        }
        if (!uniform || deviation >= best_deviation) {
            continue;
        }
        best_deviation = deviation;
        best = std::move(picked);
    }
    return best;
}

// TAB 组从 runs 里取：间隔 > min_spacing、首线到 staff.bottom 的 gap 在带内。
std::optional<TabGroup> find_tab(const std::vector<LineRun>& runs, std::size_t start,
                                 double min_spacing, double min_gap, double max_gap, int above,
                                 std::initializer_list<int> counts,
                                 const SkeletonThresholds& thresholds) {
    if (start >= runs.size()) {
        return std::nullopt;
    }
    const double gap = static_cast<double>(runs[start].row() - above);
    if (gap < min_gap || gap > max_gap) {
        return std::nullopt;
    }
    for (const int count : counts) {
        if (start + static_cast<std::size_t>(count) > runs.size()) {
            continue;
        }
        const auto spacing = uniform_spacing(runs, start, count, thresholds.lines.line_spacing_tol);
        if (!spacing || !plausible_tab_spacing(*spacing, min_spacing)) {
            continue;
        }
        TabGroup group;
        for (int i = 0; i < count; ++i) {
            group.rows.push_back(runs[start + static_cast<std::size_t>(i)].row());
        }
        group.spacing = *spacing;
        group.end_index = start + static_cast<std::size_t>(count);
        return group;
    }
    return std::nullopt;
}

// line_runs 为丢横梁/厚黑带，对“行组厚度 > 2”的组只保留 coverage >= 0.85 的行。视频叠色/页缝
// 会让真 TAB 线变成 3–4 px 厚、coverage 0.66–0.81，于是整根被丢（da_shi 行模式页 10 个 cell
// 因 TAB 只剩 2–3 根而 tab_strings_mismatch 弃权）。这里在 staff 下方 TAB 带按更宽的 coverage
// 门槛重扫灰度行，找回补齐完整等距 TAB 组；找不到才退回旧的 2–3 根 partial 兜底。
std::optional<TabGroup> recover_tab_group(const Gray& gray, double cut,
                                          const std::vector<LineRun>& runs, const StaffGroup& staff,
                                          const SkeletonThresholds& thresholds) {
    if (gray.empty() || staff.spacing <= 0.0) {
        return std::nullopt;
    }
    // 线行判据比 line_runs 宽：coverage 0.55（正常 0.97，视频叠色后 0.66–0.81），
    // 只为 TAB 带补线；杂线只会让等距组凑不齐，不会单独变成一组 4 连。
    constexpr double kRecoveryMinCoverage = 0.55;
    const int min_gap =
        static_cast<int>(std::ceil(thresholds.lines.tab_gap_min_deg * staff.spacing));
    const int max_gap =
        static_cast<int>(std::floor(thresholds.lines.tab_gap_max_deg * staff.spacing));
    const int zone_top = staff.bottom + 1;
    const int zone_bottom = std::min(gray.height, staff.bottom + max_gap + 1);
    if (zone_bottom <= zone_top) {
        return std::nullopt;
    }
    const int min_extent = std::max(20, static_cast<int>(gray.width * 0.10));
    std::vector<std::pair<int, int>> row_groups; // [first,last] 页坐标
    for (int y = zone_top; y < zone_bottom; ++y) {
        int count = 0;
        int first = gray.width;
        int last = -1;
        for (int x = 0; x < gray.width; ++x) {
            if (static_cast<double>(gray.at(x, y)) < cut) {
                ++count;
                first = std::min(first, x);
                last = x;
            }
        }
        if (count == 0) {
            continue;
        }
        const int extent = last - first + 1;
        if (extent < min_extent) {
            continue;
        }
        if (static_cast<double>(count) / extent < kRecoveryMinCoverage) {
            continue;
        }
        if (!row_groups.empty() && y - row_groups.back().second <= 2) {
            row_groups.back().second = y;
        } else {
            row_groups.emplace_back(y, y);
        }
    }
    std::vector<int> centers;
    centers.reserve(row_groups.size());
    for (const auto& [first, last] : row_groups) {
        centers.push_back((first + last) / 2);
    }
    if (centers.size() < 4) {
        return std::nullopt;
    }
    for (const int count : {4, 5, 6}) {
        if (centers.size() < static_cast<std::size_t>(count)) {
            continue;
        }
        for (std::size_t begin = 0; begin < centers.size(); ++begin) {
            const int first_gap = centers[begin] - staff.bottom;
            if (first_gap < min_gap) {
                continue;
            }
            if (first_gap > max_gap) {
                break;
            }
            const std::optional<std::vector<int>> rows =
                best_uniform_rows(centers, begin, centers.size(), count,
                                  thresholds.lines.tab_spacing_ratio * staff.spacing,
                                  thresholds.lines.line_spacing_tol);
            if (!rows.has_value()) {
                continue;
            }
            std::vector<int> gaps;
            for (std::size_t i = 1; i < rows->size(); ++i) {
                gaps.push_back((*rows)[i] - (*rows)[i - 1]);
            }
            std::sort(gaps.begin(), gaps.end());
            TabGroup group;
            group.rows = *rows;
            group.spacing = static_cast<double>(gaps[gaps.size() / 2]);
            if (!plausible_tab_spacing(group.spacing,
                                       thresholds.lines.tab_spacing_ratio * staff.spacing)) {
                continue;
            }
            for (std::size_t index = 0; index < runs.size(); ++index) {
                if (runs[index].row() > group.bottom()) {
                    group.end_index = index;
                    break;
                }
            }
            if (group.end_index == 0) {
                group.end_index = runs.size();
            }
            return group;
        }
    }
    return std::nullopt;
}

} // namespace

// 在五线下沿之后找 TAB 组：先在 runs 里找完整（4–6 弦）；失败则重扫灰度找被厚组门槛丢掉的
// 浅色线补成完整组；仍失败才退回不完整（2–3 弦）——后者会让 measure 层 tab_strings_mismatch
// 弃权，所以能补全时不让它发生。
std::optional<TabGroup> find_tab_after(const Gray& gray, double cut,
                                       const std::vector<LineRun>& runs, std::size_t staff_start,
                                       const StaffGroup& staff, bool& partial,
                                       std::vector<SkeletonWarning>& warnings,
                                       const SkeletonThresholds& thresholds) {
    partial = false;
    const auto try_scan = [&](std::initializer_list<int> counts) -> std::optional<TabGroup> {
        std::size_t cursor = staff_start + static_cast<std::size_t>(kStaffLineCount);
        while (cursor < runs.size()) {
            const double gap = static_cast<double>(runs[cursor].row() - staff.bottom);
            if (gap > thresholds.lines.tab_gap_max_deg * staff.spacing) {
                break;
            }
            std::optional<TabGroup> tab = find_tab(
                runs, cursor, thresholds.lines.tab_spacing_ratio * staff.spacing,
                thresholds.lines.tab_gap_min_deg * staff.spacing,
                thresholds.lines.tab_gap_max_deg * staff.spacing, staff.bottom, counts, thresholds);
            if (tab) {
                return tab;
            }
            ++cursor;
        }
        return std::nullopt;
    };
    if (auto tab = try_scan({4, 5, 6})) {
        return tab;
    }
    if (auto tab = recover_tab_group(gray, cut, runs, staff, thresholds)) {
        std::string rows_text;
        for (const int row : tab->rows) {
            if (!rows_text.empty()) {
                rows_text += ",";
            }
            rows_text += std::to_string(row);
        }
        warnings.push_back({"tab_lines_recovered",
                            "TAB line group recovered by rescanning pale rows at y=[" + rows_text +
                                "]; line_runs dropped string(s) as thick band",
                            std::nullopt});
        return tab;
    }
    if (auto tab = try_scan({3, 2})) {
        partial = true;
        return tab;
    }
    return std::nullopt;
}

} // namespace aiaomr::skeleton::detail::lines
