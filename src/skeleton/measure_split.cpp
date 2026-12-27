#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "aiaomr/skeleton/api.hpp"

#include "internal/barline_evidence.hpp"
#include "internal/image.hpp"
#include "internal/system_detect.hpp"
#include "meta/meta_internal.hpp"

namespace aiaomr::skeleton::detail {
namespace {

// 单 staff 纯谱面的实心小节线笔画实测宽 5–6px @deg30（0.17–0.20deg）；被 coverage 0.90
// 放进来的符干只有 3px（0.10deg）。该宽度带是 merge_staff_row_bands 多带共识的笔画证据；
// T18 起它不再作为单 staff 候选的宽度豁免：带内 run 也走 attachment 判据（3/4 拍号字形笔画
// 被 3×3 闭运算加粗到 5px 落入带内 → 臂 30–47px → 拒，gallery_without_tab）。
constexpr double kBarlineStrokeMinWidthDeg = 0.15;
constexpr double kBarlineStrokeMaxWidthDeg = 0.21;

bool row_matches_line(int y, const std::vector<float>& line_ys, int pad) {
    for (const float line_y : line_ys) {
        if (std::abs(y - static_cast<int>(std::lround(line_y))) <= pad) {
            return true;
        }
    }
    return false;
}

} // namespace

// 反复记号相对簇的位置：|: 圆点在右，:| 圆点在左，:|: 两侧都有。
enum class RepeatSide { kNone, kLeft, kRight, kBoth };

RepeatSide repeat_side(const Gray& gray, double cut, const SystemCore& system,
                       const Cluster& cluster, double deg, const SkeletonThresholds& thresholds) {
    const int reach = static_cast<int>(std::lround(thresholds.common.repeat_dot_reach_deg * deg));
    const double staff_top = system.staff_lines.front();
    const double staff_bottom = system.staff_lines.back();
    // split 的圆点窗：reach 取整像素，左窗含簇前邻列、右窗含 reach 外端；行按圆整带顶相对坐标。
    const bool left =
        count_repeat_dots(gray, cut, staff_top, staff_bottom, RepeatDotRowFrame::kRelativeToBand,
                          cluster.first() - reach, cluster.first(), deg, thresholds) >= 2;
    const bool right =
        count_repeat_dots(gray, cut, staff_top, staff_bottom, RepeatDotRowFrame::kRelativeToBand,
                          cluster.last() + 1, cluster.last() + 1 + reach, deg, thresholds) >= 2;
    if (left && right) {
        return RepeatSide::kBoth;
    }
    if (right) {
        return RepeatSide::kRight;
    }
    if (left) {
        return RepeatSide::kLeft;
    }
    return RepeatSide::kNone;
}

int interior_count(const std::vector<Run>& runs, int x0, int x1, double deg,
                   const SkeletonThresholds& thresholds) {
    const int margin = static_cast<int>(std::lround(thresholds.split.interior_margin_deg * deg));
    int count = 0;
    for (const Run& run : runs) {
        if (run.first > x0 + margin && run.last < x1 - margin) {
            ++count;
        }
    }
    return count;
}

// 尾格内部（去掉谱线/TAB 弦线行与左右边界列）是否有内容墨迹。
bool tail_box_has_content_ink(const Gray& gray, const common::Rect& box,
                              const std::vector<float>& line_ys, double cut, int edge_px) {
    const int x0 = std::clamp(box.x + edge_px, 0, gray.width);
    const int x1 = std::clamp(box.x1() - edge_px, 0, gray.width);
    const int y0 = std::clamp(box.y, 0, gray.height);
    const int y1 = std::clamp(box.y1(), 0, gray.height);
    if (x1 <= x0 || y1 <= y0) {
        return false;
    }
    for (int x = x0; x < x1; ++x) {
        for (int y = y0; y < y1; ++y) {
            if (row_matches_line(y, line_ys, 2)) {
                continue;
            }
            if (static_cast<double>(gray.at(x, y)) < cut) {
                return true;
            }
        }
    }
    return false;
}

// 一段竖直 run（[x_begin,x_end] 列）是否贯穿整页内容高度：整页边框线从内容顶附近一直到
// 内容底附近，竖向覆盖率 >=85%；普通小节线只覆盖谱带，顶/底会留出大片空白。
bool column_run_spans_content(const Gray& gray, int x_begin, int x_end, const common::Rect& content,
                              double cut, int edge_px) {
    if (gray.empty()) {
        return false;
    }
    const int top = std::clamp(content.y, 0, gray.height);
    const int bottom = std::clamp(content.y1(), 0, gray.height);
    const int height = bottom - top;
    if (height < 4) {
        return false;
    }
    const int min_dark = (height * 85 + 99) / 100;
    const int start_x = std::clamp(x_begin, 0, gray.width - 1);
    const int stop_x = std::clamp(x_end, 0, gray.width - 1);
    for (int x = start_x; x <= stop_x; ++x) {
        int dark = 0;
        int first = -1;
        int last = -1;
        for (int y = top; y < bottom; ++y) {
            if (static_cast<double>(gray.at(x, y)) < cut) {
                ++dark;
                if (first < 0) {
                    first = y;
                }
                last = y;
            }
        }
        if (dark >= min_dark && first >= 0 && first <= top + edge_px &&
            last >= bottom - 1 - edge_px) {
            return true;
        }
    }
    return false;
}

// 尾格页面边框伪格判定：两条独立证据同时成立才丢弃尾格。
// - 尾格内部除谱线/TAB 弦线与左右边界列外没有任何内容墨迹；
// - 尾格右边界竖线贯穿整页内容高度（扫描页右缘的整页边框线），而不是只覆盖谱带的小节线。
// 任一不成立就保留：窄尾小节（如 6/8 换拍后的尾格）有音符/休止/TAB 品数墨迹，右边界是
// 普通小节线；空白但右边界只是小节线的真尾格也保留（宁可不丢真小节）。
bool page_border_tail_is_pseudocell(bool tail_has_content_ink, bool right_boundary_spans_page) {
    return !tail_has_content_ink && right_boundary_spans_page;
}

// --- 分阶段 helper：原 find_measure_boxes 顺序搬移 ---

namespace {

// split 口径的竖线扫描参数：严格覆盖、只并相邻列；深墨比由带选用显式传入。
BarScanSpec split_bar_spec(int x0, int x1, int y0, int y1, double cut, double coverage,
                           double core_ratio) {
    return BarScanSpec{x0, x1, y0, y1, cut, coverage, false, core_ratio, 1};
}

} // namespace

// --- 列 run / 反复圆点证据：扫描、细线过滤、聚簇、圆点连通域在 internal/barline_evidence.hpp
// 与 marks 共用；split 的带选择、覆盖阈值与圆点窗口口径仍是显式参数。 ---

// 单个 staff 行且同 system 没有其它行（TAB/第二 staff）时，竖线候选还要通过“孤立小节线”检查：
// 去掉谱线行后，真小节线在端点/邻域不应连着宽墨块（符头）或横向 run（符梁）；符干常贯穿整带，
// 仅靠 coverage 会混进候选。实测（staff_gallery 23 个纯 staff 系统，deg≈30）真小节线的最大
// 横向臂 0–2px（系统首尾竖线可能贴着边界墨迹，单独豁免边界），符干/符梁为 23px 以上；
// 0.60deg≈18px 给反复圆点/贴边留小窗口，同时挡住符干。全页纯 staff 页上印刷小节号数字会
// 贴着真小节线（横笔 arm 19–36px），谱表上方需达到梁/加线量级（≥1.5deg，实测 49px 起）才算附着。
bool single_staff_run_has_attachment(const Gray& gray, const Run& run,
                                     const std::vector<float>& staff_lines, double cut,
                                     double deg) {
    constexpr double kMaxArmDeg = 0.60;
    constexpr double kNeighborRowsDeg = 2.0;
    // 谱表上方的横墨要达到“梁/加线”量级才算符干附着：印刷小节号数字的横笔/底笔只有
    // 19–36px（0.64–1.22deg），全页 gallery 的 6 个真小节线都因此被误拒；谱表上方真实的
    // 梁/加线实测 ≥49px（1.66deg）。谱带内与谱表下方的判据不变（0.60deg）。
    constexpr double kAboveStaffMinArmDeg = 1.5;
    const int arm_limit = std::max(2, static_cast<int>(std::lround(kMaxArmDeg * deg)));
    const int above_staff_arm_limit =
        std::max(arm_limit, static_cast<int>(std::lround(kAboveStaffMinArmDeg * deg)));
    // 谱线笔画有 3–4px 厚，且线位取整后与实际墨线中心可能差 1–2px；留 0.25deg 窗口，
    // 避免残留的谱线行被当成横向符梁。
    // 谱线光栅行实测 2–3px 厚（gallery_without_tab p0：771/772、678/680/681 等）。旧 0.25deg
    // 窗口（±8px@30.5）把紧贴谱线的符头弧臂行也跳过——2px 符干因此判不出附着（T18）。取
    // 0.08deg（±2px@30.5）只覆盖谱线自身厚度，符头弧臂行（如 774–777，臂 19–24px）保留。
    const int line_pad = std::max(2, static_cast<int>(std::lround(0.08 * deg)));
    const int top =
        std::max(0, static_cast<int>(std::lround(staff_lines.front() - kNeighborRowsDeg * deg)));
    const int bottom =
        std::min(gray.height,
                 static_cast<int>(std::lround(staff_lines.back() + kNeighborRowsDeg * deg)) + 1);
    for (int y = top; y < bottom; ++y) {
        bool on_staff_line = false;
        for (const float line_y : staff_lines) {
            if (std::abs(y - static_cast<int>(std::lround(line_y))) <= line_pad) {
                on_staff_line = true;
                break;
            }
        }
        if (on_staff_line) {
            continue;
        }
        bool run_ink = false;
        for (int x = run.first; x <= run.last; ++x) {
            if (static_cast<double>(gray.at(x, y)) < cut) {
                run_ink = true;
                break;
            }
        }
        if (!run_ink) {
            continue;
        }
        int arm = 0;
        for (int x = run.first - 1; x >= 0 && static_cast<double>(gray.at(x, y)) < cut; --x) {
            ++arm;
        }
        for (int x = run.last + 1; x < gray.width && static_cast<double>(gray.at(x, y)) < cut;
             ++x) {
            ++arm;
        }
        const bool above_staff = y < static_cast<int>(std::lround(staff_lines.front()));
        if (arm > (above_staff ? above_staff_arm_limit : arm_limit)) {
            return true;
        }
    }
    return false;
}

namespace {

// 单条 staff 行的竖线扫描（单 staff 带规则：严格覆盖 + 深墨比 + thin 过滤 + 孤立/附着判定）。
// 多 staff 的每个 staff 行与单 staff 带走同一套规则，不再合成整组 band 做 aggregate。
std::vector<Run> scan_staff_row_band(const Gray& gray, const std::vector<float>& lines, int x0,
                                     int x1, double cut, double deg,
                                     const SkeletonThresholds& thresholds, bool isolate) {
    std::vector<Run> staff_runs;
    if (lines.empty()) {
        return staff_runs;
    }
    const auto clamp_row = [&gray](int y) { return std::max(0, std::min(gray.height, y)); };
    const int band_top = clamp_row(static_cast<int>(std::lround(lines.front())) - 2);
    const int band_bottom = clamp_row(static_cast<int>(std::lround(lines.back())) + 3);
    // 列内深墨比例（重墨小节线 vs 浅灰符干/符尾）仍在这里要求。T18 起不再有 px 宽度 thin 门：
    // 重影/细线由 find_measure_boxes 的二值 3×3 闭运算并掉，候选由 isolate/附着判据筛。
    const std::vector<Run> gated_runs =
        scan_bar_runs(gray, split_bar_spec(x0, x1, band_top, band_bottom, cut,
                                           thresholds.split.staff_bar_coverage, 0.55));
    for (const Run& run : gated_runs) {
        if (isolate) {
            // 单 staff 孤立判据：去掉谱线行后，真小节线端点/邻域不应连着宽墨块（符头）或横向
            // run（符梁）；符干常贯穿整带，仅靠 coverage 会混进候选。
            const int edge_margin = static_cast<int>(std::lround(0.5 * deg));
            const bool at_system_edge =
                run.first - x0 <= edge_margin || x1 - run.last <= edge_margin;
            // T18：宽度带（kBarlineStroke*Deg）不再短路附着判据——带内 run 有附着同样拒；
            // 只有系统首尾竖线（at_system_edge）豁免。闭运算把字形笔画加粗进带内后靠这条拒掉。
            if (!at_system_edge && single_staff_run_has_attachment(gray, run, lines, cut, deg)) {
                continue;
            }
        }
        staff_runs.push_back(run);
    }
    return staff_runs;
}

// 多 staff 逐带证据合并（每个 staff 行先按单 staff 规则独立扫描得到 barlines）：
// - 所有 band 同 x 都有竖线 → 接受（共识）；
// - 只有部分 band 有竖线时，仅当该 run 本身是既有小节线笔画宽度证据（barline stroke
//   width，kBarlineStroke*Deg）或在系统边缘才接受 —— 某 band 横线断开/被遮挡由其它 band
//   兜底；单个 band 的薄孤立符干（如符头在附着扫描窗口之外、未被附着判据覆盖的 stem）不因
//   并集被带回。
// - 合并只做同位置 run 的重叠去重（保留 repeat 粗细双线的独立 run，交给后续 cluster 逻辑）；
//   不新增阈值，不预聚簇（否则会破坏已有 repeat-start 多 run 判定）。
std::vector<Run> merge_staff_row_bands(const std::vector<std::vector<Run>>& bands, int x0, int x1,
                                       double deg) {
    const auto overlaps = [](const Run& a, const Run& b) {
        return a.first <= b.last && b.first <= a.last;
    };
    const int edge_margin = static_cast<int>(std::lround(0.5 * deg));
    std::vector<Run> accepted;
    for (const std::vector<Run>& band : bands) {
        for (const Run& run : band) {
            int support = 0;
            for (const std::vector<Run>& other : bands) {
                if (std::any_of(other.begin(), other.end(),
                                [&](const Run& r) { return overlaps(run, r); })) {
                    ++support;
                }
            }
            const double width_deg = static_cast<double>(run.width()) / deg;
            const bool barline_width =
                width_deg >= kBarlineStrokeMinWidthDeg && width_deg <= kBarlineStrokeMaxWidthDeg;
            const bool at_system_edge =
                run.first - x0 <= edge_margin || x1 - run.last <= edge_margin;
            if (support >= static_cast<int>(bands.size()) || barline_width || at_system_edge) {
                accepted.push_back(run);
            }
        }
    }
    if (accepted.empty()) {
        return accepted;
    }
    std::sort(accepted.begin(), accepted.end(), [](const Run& a, const Run& b) {
        return a.first != b.first ? a.first < b.first : a.last < b.last;
    });
    std::vector<Run> merged;
    for (const Run& run : accepted) {
        if (!merged.empty() && run.first <= merged.back().last) {
            merged.back().first = std::min(merged.back().first, run.first);
            merged.back().last = std::max(merged.back().last, run.last);
        } else {
            merged.push_back(run);
        }
    }
    return merged;
}

} // namespace

// staff 带竖线 run：单 staff 用单带规则；多 staff 时每个 staff 行独立成带（同单 staff 规则），
// 逐 band 得到 barlines 后再按带证据合并（对齐 staff+TAB 的分带思路，不再整组 band 扫描）。
std::vector<Run> split_staff_band_runs(const Gray& gray, const SystemCore& system, int x0, int x1,
                                       double cut, const SkeletonThresholds& thresholds) {
    std::vector<const SystemRow*> staff_rows;
    for (const SystemRow& row : system.rows) {
        if (row.kind == RowKind::kStaff && row.lines.size() >= 2) {
            staff_rows.push_back(&row);
        }
    }
    if (staff_rows.size() <= 1) {
        // 单 staff（可 +TAB）：原单带规则不变；同 system 没有 TAB/第二 staff 行时才用严格孤立
        // 判据（system.rows/tab_lines 只含同一 system，不包含下一行系统的 staff）。
        return scan_staff_row_band(gray, system.staff_lines, x0, x1, cut, system.deg, thresholds,
                                   system.tab_lines.empty());
    }
    // 多 staff（如钢琴双谱表）：每个 staff 行独立成带扫描；每行用单 staff 规则（孤立/附着判据
    // 拒绝该行自己的符干/符梁），再按带证据合并。
    std::vector<std::vector<Run>> bands;
    bands.reserve(staff_rows.size());
    for (const SystemRow* row : staff_rows) {
        bands.push_back(scan_staff_row_band(gray, row->lines, x0, x1, cut, system.deg, thresholds,
                                            /*isolate=*/true));
    }
    return merge_staff_row_bands(bands, x0, x1, system.deg);
}

struct TabBandRuns {
    std::vector<Run> runs;
    bool trusted{false};
};

// TAB 带竖线 run；不完整 TAB 带（拼接缝把 4 弦切成 2–3 弦）太窄，按 TAB 带判小节线不可靠，
// 这类系统回退五线带。完整 4 弦带的实际高度约 3*1.5deg。
TabBandRuns split_tab_band_runs(const Gray& gray, const SystemCore& system, int x0, int x1,
                                double cut, const SkeletonThresholds& thresholds) {
    TabBandRuns result;
    if (system.tab_lines.empty()) {
        return result;
    }
    const auto clamp_row = [&gray](int y) { return std::max(0, std::min(gray.height, y)); };
    const int tab_top = clamp_row(static_cast<int>(std::lround(system.tab_lines.front())) - 2);
    const int tab_bottom = clamp_row(static_cast<int>(std::lround(system.tab_lines.back())) + 3);
    result.trusted =
        (tab_bottom - tab_top) >=
        static_cast<int>(std::lround(thresholds.split.tab_band_trusted_deg * system.deg));
    result.runs = scan_bar_runs(gray, split_bar_spec(x0, x1, tab_top, tab_bottom, cut,
                                                     thresholds.split.tab_bar_coverage, 0.0));
    return result;
}

namespace {

// 按证据选带：TAB 带完整且能切出内部小节线就用 TAB 带；否则看五线带；
// 两带都只有首尾竖线时退回竖线多的那一带（单格系统只剩 1 个框）。
std::vector<Run> split_select_bar_runs(const std::vector<Run>& staff_runs,
                                       const std::vector<Run>& tab_runs, bool tab_band_trusted,
                                       int x0, int x1, double deg,
                                       const SkeletonThresholds& thresholds, bool& using_tab) {
    using_tab = false;
    if (tab_band_trusted && interior_count(tab_runs, x0, x1, deg, thresholds) >= 1) {
        using_tab = true;
        return tab_runs;
    }
    if (interior_count(staff_runs, x0, x1, deg, thresholds) >= 1) {
        return staff_runs;
    }
    if (tab_runs.size() >= 2) {
        using_tab = true;
        return tab_runs;
    }
    if (staff_runs.size() >= 2) {
        return staff_runs;
    }
    using_tab = !tab_runs.empty();
    return tab_runs.empty() ? staff_runs : tab_runs;
}

} // namespace

// 右缘终止小节线可能只画在某一带（视频里 TAB 带或五线带都出现过缺失）。
// 所选带没到达右缘时，从另一带补一条贴右缘的竖线，避免把最后一个真小节并进前一格。
// right_edge 是“右缘”基准：调用方取该系统自身竖线证据的右端（两带 run 的 max(last)），
// 不再用整页内容框右端（页面右留白/噪声白边不会把真右小节线挤出 edge_take 窗口）。候选 run
// 必须落在 [right_edge-edge_take, right_edge+edge_take] 内：只接受贴着系统右端的线。
void split_extend_runs_to_right_edge(std::vector<Run>& runs, const std::vector<Run>& other,
                                     int right_edge, double deg,
                                     const SkeletonThresholds& thresholds) {
    if (runs.size() < 2) {
        return;
    }
    const int last = runs.back().last;
    if (last < right_edge - static_cast<int>(std::lround(thresholds.split.edge_gap_deg * deg))) {
        const int near_right =
            right_edge - static_cast<int>(std::lround(thresholds.split.edge_take_deg * deg));
        const int far_right =
            right_edge + static_cast<int>(std::lround(thresholds.split.edge_take_deg * deg));
        const int clear_of_last =
            last + static_cast<int>(std::lround(thresholds.split.edge_clear_deg * deg));
        for (const Run& run : other) {
            if (run.first > near_right && run.first <= far_right && run.first > clear_of_last) {
                runs.push_back(run);
                std::sort(runs.begin(), runs.end(),
                          [](const Run& a, const Run& b) { return a.first < b.first; });
                break;
            }
        }
    }
}

namespace {

// 扫描页右缘的整页边框线会在末小节之后切出一个空白伪尾格（不是小节）。不再按宽度比例
// 猜：真窄小节（如 6/8 换拍后的尾格）会被比例规则误丢。只有“尾格内无内容墨迹”且
// “右边界竖线贯穿整页”两条独立证据同时成立才丢；其余情况保留尾格。
void split_drop_page_border_tail(const Gray& gray, const SystemCore& system,
                                 const common::Rect& content, double cut,
                                 const Cluster& tail_right_cluster,
                                 std::vector<common::Rect>& boxes) {
    if (boxes.size() <= 1) {
        return;
    }
    const int edge_px = std::max(4, static_cast<int>(std::lround(0.5 * system.deg)));
    const int span_tol_px = std::max(2, static_cast<int>(std::lround(0.5 * system.deg)));
    std::vector<float> line_ys;
    for (const SystemRow& row : system.rows) {
        line_ys.insert(line_ys.end(), row.lines.begin(), row.lines.end());
    }
    if (line_ys.empty()) {
        line_ys = system.staff_lines;
        line_ys.insert(line_ys.end(), system.tab_lines.begin(), system.tab_lines.end());
    }
    const bool tail_ink = tail_box_has_content_ink(gray, boxes.back(), line_ys, cut, edge_px);
    bool border_like = false;
    for (const Run& run : tail_right_cluster.runs) {
        if (column_run_spans_content(gray, run.first, run.last, content, cut, span_tol_px)) {
            border_like = true;
            break;
        }
    }
    if (page_border_tail_is_pseudocell(tail_ink, border_like)) {
        boxes.pop_back();
    }
}

// 分界簇 → 小节框：行首反复 |: 的第二簇并入第一格；按最小宽度过滤；末格按伪尾格证据决定去留。
// 无足够分界/无合格框时保持原 warning 与兜底框语义（不猜）。
std::vector<common::Rect> split_build_measure_boxes(const Gray& gray, const SystemCore& system,
                                                    const common::Rect& content,
                                                    const std::vector<Run>& runs, int x0, int x1,
                                                    double cut,
                                                    const SkeletonThresholds& thresholds,
                                                    std::vector<SkeletonWarning>& warnings) {
    const int cluster_gap = std::max(
        1, static_cast<int>(std::lround(thresholds.split.bar_cluster_gap_deg * system.deg)));
    const std::vector<Cluster> clusters = cluster_bar_runs(runs, static_cast<double>(cluster_gap));

    std::vector<int> dividers;
    std::vector<const Cluster*> divider_clusters;
    dividers.reserve(clusters.size());
    divider_clusters.reserve(clusters.size());
    for (std::size_t index = 0; index < clusters.size(); ++index) {
        const Cluster& cluster = clusters[index];
        // 行首反复 |: 是 header 的一部分（第一格连 header 一起裁）；
        // 第二簇即行首竖线之后的第一个分界，此时出现反复起点就并入第一格。
        if (index == 1 && clusters.size() >= 3 && cluster.runs.size() >= 2 &&
            repeat_side(gray, cut, system, cluster, system.deg, thresholds) == RepeatSide::kRight) {
            continue;
        }
        dividers.push_back(cluster.center());
        divider_clusters.push_back(&cluster);
    }
    std::vector<common::Rect> boxes;
    if (dividers.size() < 2) {
        warnings.push_back({"no_barlines", "no measure box after bar filtering", std::nullopt});
        boxes.push_back(common::Rect{x0, system.top, x1 - x0, system.bottom - system.top});
        return boxes;
    }
    // 系统开头不一定会画小节线（MuseScore 常省略）：第一个 divider 之前同样是第一小节。
    // 左边界取五线谱横线左端（staff_left_edge），不是 content.x：content 的页边留白/页眉
    // 不属于第一格，但也要把谱号/调号/拍号所在的格首 header 包进第一格。
    const int min_left_run =
        std::max(1, static_cast<int>(std::lround(thresholds.header.left_run_min_deg * system.deg)));
    const int staff_left =
        std::max(x0, staff_left_edge(gray, cut, system.staff_lines, min_left_run));
    if (staff_left > 0 && staff_left < dividers.front()) {
        dividers.insert(dividers.begin(), staff_left);
        divider_clusters.insert(divider_clusters.begin(), nullptr);
    }
    const Cluster* tail_right_cluster = nullptr;
    for (std::size_t index = 1; index < dividers.size(); ++index) {
        const int left = dividers[index - 1];
        const int right = dividers[index];
        if (right - left < std::max(1, static_cast<int>(std::lround(
                                           thresholds.split.min_measure_width_deg * system.deg)))) {
            continue;
        }
        boxes.push_back(common::Rect{left, system.top, right - left, system.bottom - system.top});
        tail_right_cluster = divider_clusters[index];
    }
    if (boxes.empty()) {
        warnings.push_back({"no_barlines", "no measure box after bar filtering", std::nullopt});
        return boxes;
    }
    if (boxes.size() > 1 && tail_right_cluster != nullptr) {
        split_drop_page_border_tail(gray, system, content, cut, *tail_right_cluster, boxes);
    }
    return boxes;
}

} // namespace

namespace {

// T18：doukoukai/seiza 等页有「重影」——缩放/抗锯齿后 1px 亮缝把一根线拆成两行（空心谱线
// 1559/1561、双小节线 3px+1px、♯/拍号字形笔画），切带时 cluster 出现 2-run、细线候选。在系统带
// ROI 做二值 3×3 闭运算（dilate→erode），只把闭合新填的像素置 0（黑）：下游所有消费 gray 的
// 判据（scan_bar_runs / 附着 / 反复圆点 / 左缘）看到闭后的图——双线并成单 run、空心线变实心。
// 只补 1px 缝；整体加粗 1px 的影响见 P/V 全量对比（doukoukai 9→2 failures、stay 121→120）。
// 直接就地改 ROI 像素并登记 (index, old)，由 find_measure_boxes 的 RAII 守卫在返回时恢复：
// 避免每个 system 复制整页灰度（原实现 Gray out = gray）。dilate/erode 用可分离 3×3（结果
// 与逐像素 9 邻域相同，边界按 0 处理）。saved 为空表示未改动。
void close_binary_3x3_inplace(Gray& gray, double cut, int x0, int x1, int y0, int y1,
                              std::vector<std::pair<std::size_t, uint8_t>>& saved) {
    const int rw = x1 - x0;
    const int rh = y1 - y0;
    if (rw <= 2 || rh <= 2 || gray.empty()) {
        return;
    }
    const int cut_i = static_cast<int>(std::ceil(cut)); // value < cut ⟺ value < cut_i（整数取值）
    const std::size_t n = static_cast<std::size_t>(rw) * static_cast<std::size_t>(rh);
    // 三个 ROI 缓冲每像素都会被完整写入后再读，不需要零初始化（省掉每 system 数 MB 的清零）。
    const auto dark = std::make_unique_for_overwrite<uint8_t[]>(n);
    const auto dil = std::make_unique_for_overwrite<uint8_t[]>(n);
    const auto tmp = std::make_unique_for_overwrite<uint8_t[]>(n);
    for (int ry = 0; ry < rh; ++ry) {
        const uint8_t* row = gray.pixels.data() + static_cast<std::size_t>(y0 + ry) * gray.width +
                             static_cast<std::size_t>(x0);
        const std::size_t base = static_cast<std::size_t>(ry) * rw;
        for (int rx = 0; rx < rw; ++rx) {
            dark[base + rx] = row[rx] < cut_i ? 1 : 0;
        }
    }
    // 水平膨胀 → tmp。
    for (int ry = 0; ry < rh; ++ry) {
        const std::size_t base = static_cast<std::size_t>(ry) * rw;
        tmp[base] = dark[base] | dark[base + 1];
        for (int rx = 1; rx + 1 < rw; ++rx) {
            tmp[base + rx] = dark[base + rx - 1] | dark[base + rx] | dark[base + rx + 1];
        }
        tmp[base + rw - 1] = dark[base + rw - 2] | dark[base + rw - 1];
    }
    // 垂直膨胀 → dil。
    for (int ry = 0; ry < rh; ++ry) {
        const std::size_t base = static_cast<std::size_t>(ry) * rw;
        const bool has_up = ry > 0;
        const bool has_down = ry + 1 < rh;
        const std::size_t up = has_up ? base - rw : 0;
        const std::size_t down = has_down ? base + rw : 0;
        for (int rx = 0; rx < rw; ++rx) {
            uint8_t value = tmp[base + rx];
            if (has_up) {
                value |= tmp[up + rx];
            }
            if (has_down) {
                value |= tmp[down + rx];
            }
            dil[base + rx] = value;
        }
    }
    // 水平腐蚀 → tmp（边界为 0，与逐像素 9 邻域越界判否一致）。
    for (int ry = 0; ry < rh; ++ry) {
        const std::size_t base = static_cast<std::size_t>(ry) * rw;
        tmp[base] = 0;
        for (int rx = 1; rx + 1 < rw; ++rx) {
            tmp[base + rx] = dil[base + rx - 1] & dil[base + rx] & dil[base + rx + 1];
        }
        tmp[base + rw - 1] = 0;
    }
    // 垂直腐蚀 + 就地置黑：仅对闭合新填（closed=1 且 dark=0）的像素。
    for (int ry = 1; ry + 1 < rh; ++ry) {
        const std::size_t base = static_cast<std::size_t>(ry) * rw;
        const std::size_t up = base - rw;
        const std::size_t down = base + rw;
        for (int rx = 1; rx + 1 < rw; ++rx) {
            if ((tmp[up + rx] & tmp[base + rx] & tmp[down + rx]) == 0 || dark[base + rx] != 0) {
                continue;
            }
            const std::size_t index =
                static_cast<std::size_t>(y0 + ry) * gray.width + static_cast<std::size_t>(x0 + rx);
            saved.emplace_back(index, gray.pixels[index]);
            gray.pixels[index] = 0;
        }
    }
}

} // namespace

namespace {

// 闭运算就地改写系统带 ROI 像素；本守卫在 find_measure_boxes_inplace 返回（含所有早退）时恢复，
// 保证 page.gray 在函数外仍是原始灰度。
struct ClosedPixelGuard {
    Gray& gray;
    std::vector<std::pair<std::size_t, uint8_t>> saved;
    ~ClosedPixelGuard() {
        for (const auto& [index, value] : saved) {
            gray.pixels[index] = value;
        }
    }
};

} // namespace

std::vector<common::Rect> find_measure_boxes_inplace(Gray& gray_in, const SystemCore& system,
                                                     const common::Rect& content, double cut,
                                                     std::vector<SkeletonWarning>& warnings,
                                                     const SkeletonThresholds& thresholds,
                                                     const std::vector<int>* shared_barlines) {
    std::vector<common::Rect> boxes;
    if (gray_in.empty()) {
        return boxes;
    }
    // TAB-only（无五线行）暂不支持小节切分：不猜 TAB 带边界，也不在这里静默；
    // 根因 warning 由 api 层 system_plan 带 page/system 记录。
    if (system.staff_lines.empty()) {
        return boxes;
    }
    const int x0 = std::max(0, std::min(content.x, gray_in.width));
    const int x1 = std::max(x0, std::min(content.x1(), gray_in.width));
    if (x1 - x0 < 4) {
        warnings.push_back({"no_barlines", "content band too small", std::nullopt});
        return boxes;
    }
    // T18：split 的消费者统一看二值 3×3 闭运算后的图（ROI = 系统带上下各 4px）。
    ClosedPixelGuard restore{gray_in, {}};
    close_binary_3x3_inplace(gray_in, cut, x0, x1, std::max(0, system.top - 4),
                             std::min(gray_in.height, system.bottom + 4), restore.saved);
    const Gray& gray = gray_in;
    const std::vector<Run> staff_runs =
        split_staff_band_runs(gray, system, x0, x1, cut, thresholds);
    const TabBandRuns tab = split_tab_band_runs(gray, system, x0, x1, cut, thresholds);
    bool using_tab = false;
    std::vector<Run> runs = split_select_bar_runs(staff_runs, tab.runs, tab.trusted, x0, x1,
                                                  system.deg, thresholds, using_tab);
    // 右缘终止小节线可能只画在某一带（视频里 TAB 带或五线带都出现过缺失）。
    // 所选带没到达右缘时，从另一带补一条贴右缘的竖线，避免把最后一个真小节并进前一格。
    // 右缘基准取系统自身竖线证据的右端（staff/tab 两带 run 的 max(last)），不是整页内容框
    // 右端：页面右留白/噪声白边不再扩大 edge_take 的判定窗口。两带都没有 run 时才退回整页右端
    // （此时 runs.size()<2，原样返回，不新增框）。不做 unit 特判；阈值仍只用现有 edge_*_deg。
    int anchor = -1;
    for (const Run& run : staff_runs) {
        anchor = std::max(anchor, run.last);
    }
    for (const Run& run : tab.runs) {
        anchor = std::max(anchor, run.last);
    }
    const int right_edge = anchor >= x0 ? anchor : x1;
    std::vector<Run> right_edge_candidates = using_tab ? staff_runs : tab.runs;
    split_extend_runs_to_right_edge(runs, right_edge_candidates, right_edge, system.deg,
                                    thresholds);
    // T14：shared_barlines 补入整带扫描（只看得到起始线）；legacy/空列表旧路径不变。
    if (shared_barlines != nullptr && !shared_barlines->empty()) {
        const int tol = std::max(
            2, static_cast<int>(std::lround(thresholds.split.bar_cluster_gap_deg * system.deg)));
        std::vector<Run> merged = runs;
        for (const int x : *shared_barlines) {
            if (x < x0 || x > x1)
                continue;
            const bool covered = std::any_of(runs.begin(), runs.end(), [x, tol](const Run& run) {
                return x >= run.first - tol && x <= run.last + tol;
            });
            if (!covered)
                merged.push_back(Run{x, x});
        }
        const int first_shared = shared_barlines->front(); // 无起始 run 时补 x0 左界
        bool has_left = false;
        for (const Run& run : runs)
            if (run.first < first_shared - tol)
                has_left = true;
        if (!has_left)
            merged.push_back(Run{x0, x0});
        std::sort(merged.begin(), merged.end(),
                  [](const Run& a, const Run& b) { return a.first < b.first; });
        runs = std::move(merged);
    }
    if (runs.size() < 2) {
        warnings.push_back({"no_barlines", "fewer than two consistent barlines", std::nullopt});
        boxes.push_back(common::Rect{x0, system.top, x1 - x0, system.bottom - system.top});
        return boxes;
    }
    return split_build_measure_boxes(gray, system, content, runs, x0, x1, cut, thresholds,
                                     warnings);
}

// const 入口（单测/外部只读调用）：复制一份灰度走就地版本，结果与原逐次净化路径逐字节一致。
std::vector<common::Rect> find_measure_boxes(const Gray& gray_in, const SystemCore& system,
                                             const common::Rect& content, double cut,
                                             std::vector<SkeletonWarning>& warnings,
                                             const SkeletonThresholds& thresholds,
                                             const std::vector<int>* shared_barlines) {
    Gray copy = gray_in;
    return find_measure_boxes_inplace(copy, system, content, cut, warnings, thresholds,
                                      shared_barlines);
}
} // namespace aiaomr::skeleton::detail
