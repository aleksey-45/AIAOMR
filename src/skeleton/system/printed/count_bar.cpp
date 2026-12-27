#include "chain.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

// 多小节休止粗条判据：覆盖率/连续段/厚度/填充率四道证据 + 粗条跨度内无字形墨。

namespace aiaomr::skeleton::detail::printed {
namespace {

// 实测谱线光栅厚度（deg）：沿 box 横向均匀取样，对每条 staff line 取覆盖其中心的竖向暗
// run 长度中位数，再除以谱线间距。粗条厚度门用它归一化（P/V 共用），避免把 3–4px 的
// 视频谱线光栅当成粗条、也避免固定 deg 门在不同成像厚度下改变含义。
double measured_staff_line_thickness_deg(const Gray& gray, double cut, const SystemCore& system,
                                         const common::Rect& box) {
    if (gray.empty() || system.staff_lines.empty() || !(system.deg > 0.0)) {
        return 0.0;
    }
    const int x0 = std::max(box.x, 0);
    const int x1 = std::min(box.x1(), gray.width);
    if (x1 <= x0 + 4) {
        return 0.0;
    }
    constexpr int kSamples = 16;
    std::vector<int> thickness_px;
    thickness_px.reserve(system.staff_lines.size() * kSamples);
    for (const float line : system.staff_lines) {
        const int center = static_cast<int>(std::lround(line));
        if (center < 0 || center >= gray.height) {
            continue;
        }
        for (int sample = 0; sample < kSamples; ++sample) {
            const int x = x0 + (x1 - x0) * (sample + 1) / (kSamples + 1);
            if (x < 0 || x >= gray.width || gray.at(x, center) >= cut) {
                continue;
            }
            int top = center;
            while (top > 0 && gray.at(x, top - 1) < cut) {
                --top;
            }
            int bottom = center;
            while (bottom + 1 < gray.height && gray.at(x, bottom + 1) < cut) {
                ++bottom;
            }
            thickness_px.push_back(bottom - top + 1);
        }
    }
    if (thickness_px.empty()) {
        return 0.0;
    }
    std::sort(thickness_px.begin(), thickness_px.end());
    return static_cast<double>(thickness_px[thickness_px.size() / 2]) / system.deg;
}

} // namespace

// 多小节休止格：五线带内有一条连续粗横条。四道证据同时成立才认：
// ① 行覆盖率/最长连续段 → 横向跨度像粗条；
// ② 厚度明显大于谱线光栅（V 视频谱线常有 3–4px 光栅，旧的 0.15deg 门槛会把谱线本身当粗条，
//    实测 da_shi M18 的 staff line 4 行 = 0.20deg 就骗过了旧闸）；
// ③ 位置/跨度：粗条实心覆盖的列范围内；
// ④ 跨度内除谱线行/粗条行外几乎没有其他墨迹（音符/符干/beam 会落在跨度里）。
bool has_multirest_bar(const Gray& gray, double cut, const SystemCore& system,
                       const common::Rect& box, const SkeletonThresholds& thresholds,
                       int content_left) {
    if (system.staff_lines.size() < 2 || system.deg <= 0.0) {
        return false;
    }
    const SkeletonThresholds::Count& c = thresholds.count;
    const double deg = system.deg;
    const int top = static_cast<int>(std::lround(system.staff_lines.front()));
    const int bottom = static_cast<int>(std::lround(system.staff_lines.back()));
    // 首格把谱号/调号区域从宽度分母里去掉（content_left = clef+key 右缘）；其余格 content_left=0。
    const int content_x0 = content_left > box.x && content_left < box.x1() ? content_left : box.x;
    const int x0 = static_cast<int>(std::lround(content_x0 + 0.25 * deg));
    const int x1 = static_cast<int>(std::lround(box.x1() - 0.25 * deg));
    if (x1 - x0 < 4 || bottom - top < 4) {
        return false;
    }
    const double min_coverage = c.bar_min_coverage;
    const double min_run = c.bar_min_run_ratio;
    // 粗条厚度门 P/V 共用：≥3× 实测谱线光栅厚度（deg），并夹在合理区间内——
    // 下限防 1px 淡线把粗条门降到噪声级，上限防极糊成像把真实多小节休止条整类拒掉。
    constexpr double kBarMinThicknessLineMultiple = 3.0;
    constexpr double kBarMinThicknessFloorDeg = 0.15;
    constexpr double kBarMinThicknessCapDeg = 0.50;
    // 长横条按“最长连续墨迹 / 去掉谱号+调号后的格宽”的比例判定；不再用 3.5deg 绝对长度
    // （绝对长度在宽格上会把斜 beam 的逐行长 run 当成粗条，moujiki M62：beam 0.066×格宽、
    // 厚 0.644deg 曾靠 3.5deg 放行）。去头后实测真多小节条 run_ratio 0.653–0.958、假候选行
    // 最大 0.290；V 首格去头后约 0.497（hanabi cell1）→ 取 0.45，上下均留余量。
    constexpr double kLongBarMinRatio = 0.45;
    const double line_thickness_deg = measured_staff_line_thickness_deg(gray, cut, system, box);
    const double min_thickness = line_thickness_deg > 0.0
                                     ? std::clamp(kBarMinThicknessLineMultiple * line_thickness_deg,
                                                  kBarMinThicknessFloorDeg, kBarMinThicknessCapDeg)
                                     : c.bar_min_thickness_deg;
    const int width = x1 - x0;
    struct RowInfo {
        bool bar{false};
        int run_first{0}; // 该行最长连续墨迹段的起止（粗条跨度用它，避免把左侧谱号/调号并进跨度）
        int run_last{-1};
        int dark{0};
    };
    std::vector<RowInfo> rows;
    rows.reserve(static_cast<std::size_t>(bottom - top + 1));
    const int cut_i = static_cast<int>(std::ceil(cut));
    const uint8_t* pixels = gray.pixels.data();
    // 提前终止下限：两判定分支分别要求 run_ratio >= min_run 或 >= kLongBarMinRatio，故只要
    // 当前/已有最长 + 剩余列数 < min(min_run, kLongBarMinRatio)×格宽，整行就不可能是 bar 行
    // （dark/run 只在 bar 行被使用），可安全跳过。
    const int min_possible_run = static_cast<int>(
        std::ceil(std::min(kLongBarMinRatio, c.bar_min_run_ratio) * static_cast<double>(width)));
    for (int y = top; y <= bottom; ++y) {
        RowInfo info;
        info.run_first = x1;
        info.run_last = x0 - 1;
        if (y < 0 || y >= gray.height) {
            rows.push_back(info);
            continue;
        }
        int longest = 0;
        int current = 0;
        int current_start = x0;
        int best_start = x1;
        const uint8_t* row = pixels + static_cast<std::size_t>(y) * gray.width;
        for (int x = x0; x < x1; ++x) {
            if (row[x] < cut_i) {
                ++info.dark;
                if (current == 0) {
                    current_start = x;
                }
                ++current;
                if (current > longest) {
                    longest = current;
                    best_start = current_start;
                }
            } else {
                current = 0;
            }
            if (std::max(longest, current) + (x1 - 1 - x) < min_possible_run) {
                break; // 余下扫描也达不到粗条最短 run：本行必非 bar 行
            }
        }
        if (longest > 0) {
            info.run_first = best_start;
            info.run_last = best_start + longest - 1;
        }
        const double coverage = static_cast<double>(info.dark) / width;
        const double run_ratio = static_cast<double>(longest) / width;
        // 系统首格的 box 从系统左缘起算，谱号/调号占掉左边一截，粗条相对整 box 的占比被稀释
        // （da_shi M93 的 12 小节休止条只占 box 宽 42%）。按比例足够长的横条单独算候选行，厚度/
        // 填充率/跨度内的字形墨由下面组级判据把关。
        info.bar =
            (coverage >= min_coverage && run_ratio >= min_run) || run_ratio >= kLongBarMinRatio;
        rows.push_back(info);
    }
    std::vector<std::pair<int, int>> groups; // 行下标（含）
    int run_start = -1;
    for (int index = 0; index < static_cast<int>(rows.size()); ++index) {
        if (rows[static_cast<std::size_t>(index)].bar) {
            if (run_start < 0) {
                run_start = index;
            }
        } else if (run_start >= 0) {
            groups.emplace_back(run_start, index - 1);
            run_start = -1;
        }
    }
    if (run_start >= 0) {
        groups.emplace_back(run_start, static_cast<int>(rows.size()) - 1);
    }
    const auto near_staff_line = [&system, &c](int y) {
        for (const float line : system.staff_lines) {
            if (std::abs(static_cast<double>(y) - line) <=
                std::max(1, static_cast<int>(std::lround(c.bar_row_pad_deg * system.deg)))) {
                return true;
            }
        }
        return false;
    };
    const auto median = [](std::vector<int> values) {
        std::sort(values.begin(), values.end());
        return values[values.size() / 2];
    };
    for (const auto& [group_start, group_end] : groups) {
        if (group_end - group_start + 1 < 2) {
            continue;
        }
        const double thickness = static_cast<double>(group_end - group_start + 1) / deg;
        if (thickness < min_thickness) {
            continue;
        }
        // 很厚的实心粗条（≥0.6deg，约 12px）自带排他性：音符/符干/beam 不可能形成横跨整格、
        // 实心 12px+ 的黑条，所以这类粗条只看跨度/填充率，不再做字形墨检查（真实多小节休止条
        // 实测 0.65–0.85deg，落在这一档）。0.35–0.6deg 的窄粗条才需要“跨度内无字形墨”兜底，
        // 防止视频 beam/音符簇冒充。
        constexpr double kUnambiguousBarThicknessDeg = 0.60;
        std::vector<int> firsts;
        std::vector<int> lasts;
        firsts.reserve(static_cast<std::size_t>(group_end - group_start + 1));
        lasts.reserve(firsts.capacity());
        for (int index = group_start; index <= group_end; ++index) {
            firsts.push_back(rows[static_cast<std::size_t>(index)].run_first);
            lasts.push_back(rows[static_cast<std::size_t>(index)].run_last);
        }
        const int span_first = median(firsts);
        const int span_last = median(lasts);
        const int span = span_last - span_first + 1;
        // 厚实心粗条自带排他性，跨度只要够长即可；窄粗条仍按 box 宽度的比例要求。
        const bool thick_bar = thickness >= kUnambiguousBarThicknessDeg;
        const double span_min =
            (thick_bar ? kLongBarMinRatio : min_run) * static_cast<double>(width);
        if (span <= 0 || static_cast<double>(span) < span_min) {
            continue;
        }
        // 粗条是实心黑条：行内墨迹应基本填满跨度（beam/音符行的连续段窄得多）。
        long long filled = 0;
        for (int index = group_start; index <= group_end; ++index) {
            filled += rows[static_cast<std::size_t>(index)].dark;
        }
        const double fill_ratio = static_cast<double>(filled) /
                                  (static_cast<double>(span) * (group_end - group_start + 1));
        if (fill_ratio < 0.85) {
            continue;
        }
        if (thick_bar) {
            return true;
        }
        // 跨度内除谱线行/粗条行外的墨 = 音符/符干/beam 等字形证据；有就否定粗条。
        long long extra_ink = 0;
        long long total = 0;
        for (int y = top; y <= bottom; ++y) {
            if (y < 0 || y >= gray.height || near_staff_line(y) ||
                (y - top >= group_start && y - top <= group_end)) {
                continue;
            }
            for (int x = span_first; x <= span_last; ++x) {
                ++total;
                if (static_cast<double>(gray.at(x, y)) < cut) {
                    ++extra_ink;
                }
            }
        }
        const double glyph_ratio =
            total > 0 ? static_cast<double>(extra_ink) / static_cast<double>(total) : 0.0;
        if (glyph_ratio <= c.bar_max_glyph_ratio) {
            return true;
        }
    }
    return false;
}

} // namespace aiaomr::skeleton::detail::printed
