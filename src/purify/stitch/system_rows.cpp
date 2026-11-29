#include "system_rows.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/purify/api.hpp"
#include "../internal/image_ops.hpp"
#include "../internal/page_ops.hpp"
#include "../mask/overlay.hpp"

namespace aiaomr::purify::detail {
namespace {

// ---- 行模式（row_mode）：切出系统行（完整行 + 跨帧 partial 上下合并），去重后打包成页 ----
// 只输出“完整行”：staff 五线齐全且 TAB 块存在（容忍高亮压浅导致漏 1 根 TAB 弦）。被帧顶/
// 底切半的行先作为 partial 收集：按行布局先验（staff1→tab1 距离、TAB 弦距）把“上帧 staff
// 半行 + 下帧 TAB 半行”跨帧配对，再用竖线（小节线）x 对齐校验，能补成完整行的合并输出
// （row_partial_merged）；没合上但同内容已在别的帧完整出现时记 row_partial_covered，否则记
// row_partial_unmerged。完整行与合并行一起做内容去重；
// 输出行顺序按首次出现的帧序，保证确定性（skeleton 会按印刷小节号重排）。
constexpr int kRowCompleteStaffLines = 5;
constexpr int kRowMinTabLines = 3;
constexpr double kRowDupContentNcc = 0.90;
constexpr double kRowDupNumberNcc = 0.82;
constexpr double kRowDupClippedContentNcc = 0.93;
// partial 上下合并：竖线 x 对齐得分下限、TAB 弦距容差、至少重叠行数、合并高/参考高区间。
constexpr double kPartialBarlineMinMatch = 0.05;
// 跨帧补缝/弦距校验：按 deg（staff spacing）归一，不按固定 px/行数。
constexpr double kPartialSpacingToleranceDeg = 0.15;
constexpr double kPartialMaxGapDeg = 8.0;
constexpr double kPartialMinHeightRatio = 0.70;
constexpr double kPartialMaxHeightRatio = 2.00;

struct RowRef {
    std::size_t frame{0};
    std::size_t band{0};
};

// 行模式里的一行：单帧完整行，或两帧 partial 上下合并出来的完整行。
// 合并行坐标以上帧为准：上帧取 [upper_y0, upper_frame.height)，下帧从 lower_skip 取到
// lower_end；lower_shift = 下帧第 0 行在上帧坐标里的行号。
struct RowCandidate {
    std::size_t frame{0};
    std::size_t band{0};
    bool merged{false};
    std::size_t lower_frame{0};
    std::size_t lower_band{0};
    int upper_y0{0};
    int lower_skip{0};
    int lower_end{0};
    int lower_shift{0};
    std::vector<MergePart> merged_from;
    SystemBand meta;        // 合并行：样本坐标（y0=0）里的行结构
    GrayImage sample;       // 合并行：合成灰度样本（去重用）
    double confidence{1.0};
};

// FNV-1a：observation 内容 hash（只作为稳定 ID 的一部分，不参与任何判定）。
std::uint32_t content_hash_bytes(const std::vector<uint8_t>& bytes) {
    std::uint32_t hash = 2166136261u;
    for (const uint8_t value : bytes) {
        hash ^= value;
        hash *= 16777619u;
    }
    return hash;
}

std::string hex8(std::uint32_t value) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string text(8, '0');
    for (int index = 7; index >= 0; --index) {
        text[static_cast<std::size_t>(index)] = kDigits[value & 0xFu];
        value >>= 4;
    }
    return text;
}

std::string observation_id_text(std::size_t frame, std::size_t band,
                                std::uint32_t content_hash) {
    return "f" + std::to_string(frame) + "b" + std::to_string(band) + "-" +
           hex8(content_hash);
}

std::uint16_t line_id_mask(int count) {
    if (count <= 0) {
        return 0;
    }
    return static_cast<std::uint16_t>((1u << std::min(count, 16)) - 1u);
}

// 号行是否存在：按“号行条墨迹率”判定（结构证据，噪声不因单点墨迹放行）。
// 号行条高度用行数（deg）归一，阈值是面积比而不是绝对像素数。
bool number_row_strip_ink_present(const GrayImage& sample, int strip_rows, long ink) {
    if (strip_rows <= 0 || sample.width <= 0 || ink < 4) {
        return false;
    }
    const double area = static_cast<double>(sample.width) *
                        static_cast<double>(strip_rows);
    constexpr double kMinNumberRowInkRate = 0.002;
    return static_cast<double>(ink) >= kMinNumberRowInkRate * area;
}

// 带顶离帧顶太近 = 号行被切；门槛用 deg（线距）归一，不按固定 px。
bool number_row_not_clipped(const SystemBand& band, double staff_spacing) {
    const double glue = std::max(3.0, 0.35 * std::max(1.0, staff_spacing));
    return static_cast<double>(band.y0) > glue;
}

// 合并行的号行来自上帧：号行条 = 样本顶部 1/4（已有 top_ink 统计）。
bool merged_row_has_number_strip(const GrayImage& sample, int merged_height, long top_ink) {
    const int top_strip = std::max(8, merged_height / 4);
    return number_row_strip_ink_present(sample, top_strip, top_ink);
}

bool band_is_complete_row(const SystemBand& band) {
    return band.staff_lines >= kRowCompleteStaffLines && band.tab_lines >= kRowMinTabLines;
}

const GrayImage& candidate_sample(const RowCandidate& candidate,
                                  const std::vector<FrameBands>& frames) {
    return candidate.merged ? candidate.sample : frames[candidate.frame].samples[candidate.band];
}

const SystemBand& candidate_band(const RowCandidate& candidate,
                                 const std::vector<FrameBands>& frames) {
    return candidate.merged ? candidate.meta : frames[candidate.frame].bands[candidate.band];
}

long sample_ink(const GrayImage& sample) {
    long ink = 0;
    for (const uint8_t value : sample.pixels) {
        ink += value < 170 ? 1 : 0;
    }
    return ink;
}

long candidate_ink(const RowCandidate& candidate, const std::vector<FrameBands>& frames) {
    if (candidate.merged) {
        return sample_ink(candidate.sample);
    }
    const SystemBand& band = frames[candidate.frame].bands[candidate.band];
    return band.top_ink + band.bottom_ink;
}

// 候选行涉及的帧集合（合并行跨两帧；同一组里不能出现同一帧的两行）。
void candidate_frames(const RowCandidate& candidate, std::vector<std::size_t>& out) {
    out.push_back(candidate.frame);
    if (candidate.merged && candidate.lower_frame != candidate.frame) {
        out.push_back(candidate.lower_frame);
    }
}

std::size_t find_root(std::vector<std::size_t>& parent, std::size_t index) {
    while (parent[index] != index) {
        parent[index] = parent[parent[index]];
        index = parent[index];
    }
    return index;
}

// 行去重：任意两行的行结构一致 + 内容 NCC + 号行 NCC 时并成一组，每组保留一版；
// 同一帧的两行不可能同内容，所以一组里不能出现同一帧的两行（含合并行的两帧）。
// 返回按 (帧, 带) 升序的代表行。
std::vector<RowCandidate> dedupe_rows(
    const std::vector<FrameBands>& frames, const std::vector<RowCandidate>& rows,
    std::vector<PurifyWarning>& warnings,
    std::vector<std::vector<RowRef>>* groups_out = nullptr,
    std::vector<std::pair<RowRef, RowRef>>* duplicate_pairs_out = nullptr,
    std::vector<double>* duplicate_ncc_out = nullptr, double staff_spacing = 0.0) {
    std::vector<std::size_t> parent(rows.size());
    std::vector<std::vector<std::size_t>> group_frames(rows.size());
    for (std::size_t index = 0; index < parent.size(); ++index) {
        parent[index] = index;
        candidate_frames(rows[index], group_frames[index]);
    }
    std::vector<double> best_content(rows.size(), -1.0);
    for (std::size_t first = 0; first < rows.size(); ++first) {
        for (std::size_t second = first + 1; second < rows.size(); ++second) {
            const RowCandidate& a = rows[first];
            const RowCandidate& b = rows[second];
            if (a.frame == b.frame) {
                continue;
            }
            const SystemBand& band_a = candidate_band(a, frames);
            const SystemBand& band_b = candidate_band(b, frames);
            const bool one_merged_candidate = a.merged != b.merged;
            bool structure_ok = row_structure_compatible(band_a, band_b);
            if (!structure_ok && one_merged_candidate) {
                // 合并行样本含帧缝补白、band 高比普通行大：高度比例不参与，只校验线数/线距
                // 结构；NCC 判据对单帧行/合并行同一套，无特例放宽。
                structure_ok = band_a.staff_lines == band_b.staff_lines &&
                               std::abs(band_a.tab_lines - band_b.tab_lines) <= 1;
            }
            if (!structure_ok) {
                continue;
            }
            const GrayImage& sample_a = candidate_sample(a, frames);
            const GrayImage& sample_b = candidate_sample(b, frames);
            if (sample_a.empty() || sample_b.empty()) {
                continue;
            }
            const double content = row_content_ncc(sample_a, band_a, sample_b, band_b);
            const bool a_has_number =
                a.merged || number_row_not_clipped(band_a, staff_spacing);
            const bool b_has_number =
                b.merged || number_row_not_clipped(band_b, staff_spacing);
            const double number =
                row_number_ncc(sample_a, band_a, a_has_number, sample_b, band_b, b_has_number);
            // 统一行身份判据：内容 NCC + 号行 NCC（单帧行/合并行同一套阈值）。
            const bool duplicate =
                number < 0.0 ? content >= kRowDupClippedContentNcc
                             : (content >= kRowDupContentNcc && number >= kRowDupNumberNcc);
            if (!duplicate) {
                continue;
            }
            const std::size_t root_a = find_root(parent, first);
            const std::size_t root_b = find_root(parent, second);
            if (root_a == root_b) {
                continue;
            }
            bool shared_frame = false;
            for (const std::size_t frame_x : group_frames[root_a]) {
                for (const std::size_t frame_y : group_frames[root_b]) {
                    if (frame_x == frame_y) {
                        shared_frame = true;
                        break;
                    }
                }
                if (shared_frame) {
                    break;
                }
            }
            if (shared_frame) {
                continue;
            }
            parent[root_b] = root_a;
            group_frames[root_a].insert(group_frames[root_a].end(), group_frames[root_b].begin(),
                                        group_frames[root_b].end());
            group_frames[root_b].clear();
            best_content[first] = std::max(best_content[first], content);
            best_content[second] = std::max(best_content[second], content);
        }
    }
    std::vector<std::vector<std::size_t>> groups(rows.size());
    for (std::size_t index = 0; index < rows.size(); ++index) {
        groups[find_root(parent, index)].push_back(index);
    }
    std::vector<RowCandidate> kept;
    kept.reserve(rows.size());
    for (std::size_t root = 0; root < groups.size(); ++root) {
        const std::vector<std::size_t>& group = groups[root];
        if (group.empty()) {
            continue;
        }
        std::size_t representative = group.front();
        for (const std::size_t member : group) {
            const RowCandidate& candidate = rows[member];
            const RowCandidate& best = rows[representative];
            const SystemBand& candidate_band_data = candidate_band(candidate, frames);
            const SystemBand& best_band_data = candidate_band(best, frames);
            const int candidate_score = row_band_completeness(candidate_band_data);
            const int best_score = row_band_completeness(best_band_data);
            if (candidate_score != best_score) {
                if (candidate_score > best_score) {
                    representative = member;
                }
                continue;
            }
            // 同等完整度优先单帧完整行：合并行有帧缝，能不用就不用（确定性）。
            if (candidate.merged != best.merged) {
                if (!candidate.merged) {
                    representative = member;
                }
                continue;
            }
            const long candidate_ink_value = candidate_ink(candidate, frames);
            const long best_ink_value = candidate_ink(best, frames);
            if (candidate_ink_value != best_ink_value) {
                if (candidate_ink_value > best_ink_value) {
                    representative = member;
                }
                continue;
            }
            // 同等完整度下优先号行没被帧边切的版本。
            if (candidate_band_data.y0 != best_band_data.y0 &&
                candidate_band_data.y0 > best_band_data.y0) {
                representative = member;
            }
        }
        if (groups_out != nullptr) {
            std::vector<RowRef> group_refs;
            group_refs.reserve(group.size());
            for (const std::size_t member : group) {
                group_refs.push_back(RowRef{rows[member].frame, rows[member].band});
            }
            groups_out->push_back(std::move(group_refs));
        }
        for (const std::size_t member : group) {
            if (member == representative) {
                continue;
            }
            if (duplicate_pairs_out != nullptr) {
                duplicate_pairs_out->emplace_back(
                    RowRef{rows[member].frame, rows[member].band},
                    RowRef{rows[representative].frame, rows[representative].band});
            }
            if (duplicate_ncc_out != nullptr) {
                duplicate_ncc_out->push_back(best_content[member]);
            }
            PurifyWarning warning;
            warning.code = "row_duplicate_dropped";
            warning.message = "row mode: frame " + std::to_string(rows[member].frame) + " band " +
                              std::to_string(rows[member].band) + " duplicate of frame " +
                              std::to_string(rows[representative].frame) + " band " +
                              std::to_string(rows[representative].band) + " (content_ncc=" +
                              std::to_string(best_content[member]) +
                              "); kept the more complete copy";
            warning.where = std::nullopt;
            warnings.push_back(std::move(warning));
        }
        kept.push_back(rows[representative]);
    }
    std::sort(kept.begin(), kept.end(), [](const RowCandidate& a, const RowCandidate& b) {
        if (a.frame != b.frame) {
            return a.frame < b.frame;
        }
        return a.band < b.band;
    });
    return kept;
}

// partial 合并用的行布局先验：五线线距、TAB 弦距、staff1→tab1 距离、常见 TAB 弦数、
// 参考行高。全部取完整行的中位数/众数，同一份谱面内稳定。
struct RowLayoutPrior {
    double staff_spacing{0.0};
    double tab_spacing{0.0};
    double staff_to_tab{0.0};
    int tab_lines{0};
    int height{0};
    bool valid{false};
};

template <typename T>
T median_of(std::vector<T> values) {
    if (values.empty()) {
        return T{};
    }
    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2;
    if (values.size() % 2 == 1) {
        return values[middle];
    }
    return static_cast<T>((static_cast<double>(values[middle - 1]) +
                           static_cast<double>(values[middle])) /
                          2.0);
}

RowLayoutPrior estimate_row_prior(const std::vector<FrameBands>& frames,
                                  const std::vector<RowRef>& complete_rows) {
    RowLayoutPrior prior;
    std::vector<double> staff_gaps;
    std::vector<double> tab_gaps;
    std::vector<double> staff_to_tab;
    std::vector<int> tab_counts;
    std::vector<int> heights;
    for (const RowRef& row : complete_rows) {
        const SystemBand& band = frames[row.frame].bands[row.band];
        if (band.first_line_centers.size() >= 2) {
            const std::vector<int>& centers = band.first_line_centers;
            for (std::size_t index = 1; index < centers.size(); ++index) {
                staff_gaps.push_back(static_cast<double>(centers[index] - centers[index - 1]));
            }
            if (!band.second_line_centers.empty()) {
                staff_to_tab.push_back(static_cast<double>(band.second_line_centers.front() -
                                                           band.first_line_centers.front()));
            }
        }
        if (band.second_line_centers.size() >= 2) {
            const std::vector<int>& centers = band.second_line_centers;
            for (std::size_t index = 1; index < centers.size(); ++index) {
                tab_gaps.push_back(static_cast<double>(centers[index] - centers[index - 1]));
            }
        }
        if (band.tab_lines > 0) {
            tab_counts.push_back(band.tab_lines);
        }
        heights.push_back(band.y1 - band.y0);
    }
    prior.staff_spacing = median_of(staff_gaps);
    prior.tab_spacing = median_of(tab_gaps);
    prior.staff_to_tab = median_of(staff_to_tab);
    if (!tab_counts.empty()) {
        std::sort(tab_counts.begin(), tab_counts.end());
        // 众数（并列取较大），避免个别带多检 1 根线影响。
        int best_count = tab_counts.front();
        std::size_t best_hits = 0;
        for (std::size_t index = 0; index < tab_counts.size();) {
            std::size_t end = index;
            while (end < tab_counts.size() && tab_counts[end] == tab_counts[index]) {
                ++end;
            }
            if (end - index >= best_hits) {
                best_hits = end - index;
                best_count = tab_counts[index];
            }
            index = end;
        }
        prior.tab_lines = best_count;
    }
    prior.height = median_of(heights);
    prior.valid = prior.staff_spacing > 0.0 && prior.tab_spacing > 0.0 &&
                  prior.staff_to_tab > 0.0 && prior.tab_lines > 0;
    return prior;
}

// 从线中心序列里取最接近“预期线距”的连续 count 根（剔除页边残留/漏检造成的杂线）。
std::vector<int> clean_line_centers(const std::vector<int>& centers, int count,
                                    double expected_spacing) {
    if (centers.empty() || count <= 0) {
        return {};
    }
    const int size = static_cast<int>(centers.size());
    const int window = std::min(count, size);
    if (window <= 1) {
        return {centers[0]};
    }
    if (size <= window) {
        return centers;
    }
    int best_begin = 0;
    double best_error = 1e9;
    for (int begin = 0; begin + window <= size; ++begin) {
        std::vector<int> gaps;
        gaps.reserve(static_cast<std::size_t>(window - 1));
        for (int index = begin + 1; index < begin + window; ++index) {
            gaps.push_back(centers[static_cast<std::size_t>(index)] -
                           centers[static_cast<std::size_t>(index - 1)]);
        }
        std::sort(gaps.begin(), gaps.end());
        const double median = static_cast<double>(gaps[gaps.size() / 2]);
        const double error = std::fabs(median - expected_spacing);
        if (error < best_error) {
            best_error = error;
            best_begin = begin;
        }
    }
    return std::vector<int>(centers.begin() + best_begin,
                            centers.begin() + best_begin + window);
}

// 去掉贴帧顶的假线（帧边/裁切边常被检成一根“线”）。
std::vector<int> drop_edge_centers(const std::vector<int>& centers) {
    std::vector<int> cleaned;
    cleaned.reserve(centers.size());
    for (const int center : centers) {
        if (center <= 1) {
            continue;
        }
        cleaned.push_back(center);
    }
    return cleaned;
}

// 竖线（小节线）x 对齐得分：分别取两端“上帧 staff 块”和“下帧 TAB 块”里整列都墨的窄列
// （按连续列聚成线，宽度 >6 的粗块不算小节线），统计上帧竖线能在下帧找到 ±3px 内对应竖线
// 的比例。同一行的 staff 与 TAB 共享小节线 x，不同行的小节线位置不同 → 用来排除错配。
double barline_match_score(const GrayImage& upper, const SystemBand& upper_band,
                           const GrayImage& lower, const SystemBand& lower_band,
                           double staff_spacing) {
    const auto barline_centers = [](const GrayImage& gray, int y0, int y1) {
        std::vector<int> centers;
        const int begin = std::max(0, y0);
        const int end = std::min(y1, gray.height);
        if (end - begin < 8) {
            return centers;
        }
        std::vector<int> columns;
        for (int x = 0; x < gray.width; ++x) {
            int dark = 0;
            for (int y = begin; y < end; ++y) {
                dark += gray.at(x, y) < 170 ? 1 : 0;
            }
            if (dark * 100 >= (end - begin) * 85) {
                columns.push_back(x);
            }
        }
        for (std::size_t index = 0; index < columns.size();) {
            std::size_t run_end = index;
            while (run_end + 1 < columns.size() && columns[run_end + 1] == columns[run_end] + 1) {
                ++run_end;
            }
            const int width = columns[run_end] - columns[index] + 1;
            if (width <= 6) {
                centers.push_back((columns[index] + columns[run_end]) / 2);
            }
            index = run_end + 1;
        }
        return centers;
    };
    const int staff_margin = std::max(2, static_cast<int>(std::lround(staff_spacing * 0.2)));
    const int staff_bottom =
        upper_band.first_line + static_cast<int>(std::lround(staff_spacing * 4.0));
    const std::vector<int> upper_centers =
        barline_centers(upper, upper_band.first_line - staff_margin, staff_bottom + staff_margin);
    const std::vector<int> lower_tab = drop_edge_centers(lower_band.second_line_centers);
    if (lower_tab.size() < 2) {
        return 0.0;
    }
    const std::vector<int> lower_centers =
        barline_centers(lower, lower_tab.front() - staff_margin, lower_tab.back() + staff_margin);
    if (upper_centers.size() < 2 || lower_centers.empty()) {
        return 0.0;
    }
    std::size_t matched = 0;
    for (const int center : upper_centers) {
        for (const int other : lower_centers) {
            if (std::abs(center - other) <= 3) {
                ++matched;
                break;
            }
        }
    }
    return static_cast<double>(matched) / static_cast<double>(upper_centers.size());
}

// partial 合并候选 → RowCandidate；不合条件返回 nullopt。
std::optional<RowCandidate> plan_partial_merge(
    const std::vector<FrameBands>& frames, std::span<const common::Image> images,
    const std::vector<GrayImage>& grays, std::size_t upper_frame, std::size_t upper_band,
    std::size_t lower_frame, std::size_t lower_band, const RowLayoutPrior& prior) {
    if (prior.tab_lines <= 0 || prior.staff_spacing <= 0.0 || prior.tab_spacing <= 0.0) {
        return std::nullopt;   // 行结构未知：不猜（宁可不合并）
    }
    const SystemBand& upper_band_data = frames[upper_frame].bands[upper_band];
    const SystemBand& lower_band_data = frames[lower_frame].bands[lower_band];
    const common::Image& upper_image = images[upper_frame];
    const GrayImage& upper_gray = grays[upper_frame];
    const GrayImage& lower_gray = grays[lower_frame];
    // 上帧是帧底切半：staff 可见、TAB 缺失或被切；下帧是帧顶切半：staff 被切、TAB 可见。
    const int upper_staff_target = std::min(
        static_cast<int>(upper_band_data.first_line_centers.size()),
        kRowCompleteStaffLines - lower_band_data.staff_lines);
    const std::vector<int> upper_staff = clean_line_centers(
        upper_band_data.first_line_centers, upper_staff_target, prior.staff_spacing);
    if (upper_staff.size() < 4) {
        return std::nullopt;
    }
    const std::vector<int> lower_tab =
        clean_line_centers(drop_edge_centers(lower_band_data.second_line_centers),
                           prior.tab_lines, prior.tab_spacing);
    if (lower_tab.size() < 2) {
        return std::nullopt;
    }
    const int upper_staff_count = static_cast<int>(upper_staff.size());
    const int upper_tab_count =
        std::min(static_cast<int>(upper_band_data.second_line_centers.size()), prior.tab_lines);
    const int lower_tab_count = static_cast<int>(lower_tab.size());
    if (upper_staff_count + lower_band_data.staff_lines != kRowCompleteStaffLines) {
        return std::nullopt;
    }
    if (upper_tab_count + lower_tab_count != prior.tab_lines) {
        return std::nullopt;
    }
    const int staff_first = upper_staff.front();
    // 布局先验优先用“上帧自己的完整行”量出的 staff1→tab1：同一张截图内行布局一致，
    // 比全局中位数更稳（逐行布局抖动时全局中位数会让接缝偏几个 px）。
    double local_staff_to_tab = prior.staff_to_tab;
    double local_tab_spacing = prior.tab_spacing;
    for (const SystemBand& other_band : frames[upper_frame].bands) {
        if (!band_is_complete_row(other_band) || other_band.first_line_centers.empty() ||
            other_band.second_line_centers.size() < 2) {
            continue;
        }
        local_staff_to_tab = static_cast<double>(other_band.second_line_centers.front() -
                                                  other_band.first_line_centers.front());
        std::vector<double> local_gaps;
        for (std::size_t index = 1; index < other_band.second_line_centers.size(); ++index) {
            local_gaps.push_back(static_cast<double>(other_band.second_line_centers[index] -
                                                     other_band.second_line_centers[index - 1]));
        }
        local_tab_spacing = median_of(local_gaps);
        break;
    }
    // 上帧已有部分 TAB 弦时，从它的实际位置续推；否则用布局先验。
    double predicted_tab_first = static_cast<double>(staff_first) + local_staff_to_tab;
    if (upper_tab_count > 0 && !upper_band_data.second_line_centers.empty()) {
        predicted_tab_first = static_cast<double>(
            upper_staff.front() + (upper_band_data.second_line_centers.front() -
                                   upper_band_data.first_line_centers.front()));
    }
    predicted_tab_first += static_cast<double>(upper_tab_count) * local_tab_spacing;
    const int lower_shift = static_cast<int>(std::lround(predicted_tab_first)) - lower_tab.front();
    // 两帧可能刚好没有重叠（帧缝落在 staff→TAB 之间的大空白里），允许最多 kPartialMaxGapRows
    // 行的无覆盖区，合成时补白；超过则说明配对/几何不对。
    const double max_gap_rows =
        kPartialMaxGapDeg * std::max(1.0, prior.staff_spacing);
    if (lower_shift < 0 ||
        lower_shift > upper_image.height + static_cast<int>(std::lround(max_gap_rows))) {
        return std::nullopt;
    }
    // TAB 弦距/残差校验：下帧最后一根弦在上帧坐标里应落在按先验推算的位置。
    const double predicted_last_tab = staff_first + local_staff_to_tab +
                                      static_cast<double>(prior.tab_lines - 1) * local_tab_spacing;
    const double actual_last_tab = static_cast<double>(lower_tab.back() + lower_shift);
    const double spacing_tolerance =
        kPartialSpacingToleranceDeg * std::max(1.0, prior.staff_spacing);
    if (std::fabs(actual_last_tab - predicted_last_tab) > spacing_tolerance) {
        return std::nullopt;
    }
    const double barline_score =
        barline_match_score(upper_gray, upper_band_data, lower_gray, lower_band_data,
                            prior.staff_spacing);
    if (barline_score < kPartialBarlineMinMatch) {
        return std::nullopt;
    }
    // 上帧行顶：从 first_line 往上找号行内容块顶（不越过上一条系统带底）。
    const int previous_bound =
        upper_band > 0 ? frames[upper_frame].bands[upper_band - 1].y1 : 0;
    const int upper_y0 = find_content_top(upper_gray, previous_bound,
                                          upper_band_data.first_line);
    if (upper_y0 < 0 || upper_y0 >= upper_band_data.first_line) {
        return std::nullopt;
    }
    // 号行证据：staff 第 1 线以上的号行条墨迹率（结构证据；不由单点墨迹放行）。
    long number_ink = 0;
    const int number_rows = std::max(0, upper_band_data.first_line - upper_y0);
    for (int y = upper_y0; y < upper_band_data.first_line; ++y) {
        const uint8_t* row = upper_gray.pixels.data() + upper_gray.index(0, y);
        for (int x = 0; x < upper_gray.width; ++x) {
            number_ink += row[x] < 170 ? 1 : 0;
        }
    }
    if (!number_row_strip_ink_present(upper_gray, number_rows, number_ink)) {
        return std::nullopt;
    }
    const int extra_bottom = band_extra_bottom(images[lower_frame].height);
    int lower_end = std::min(images[lower_frame].height, lower_band_data.y1 + extra_bottom);
    if (lower_band + 1 < frames[lower_frame].bands.size()) {
        lower_end = std::min(lower_end, frames[lower_frame].bands[lower_band + 1].y0);
    }
    if (lower_end <= lower_band_data.y0) {
        return std::nullopt;
    }
    const int merged_height = lower_shift + lower_end - upper_y0;
    const double height_ratio =
        static_cast<double>(merged_height) / static_cast<double>(std::max(1, prior.height));
    if (height_ratio < kPartialMinHeightRatio || height_ratio > kPartialMaxHeightRatio) {
        return std::nullopt;
    }
    RowCandidate candidate;
    candidate.frame = upper_frame;
    candidate.band = upper_band;
    candidate.merged = true;
    candidate.lower_frame = lower_frame;
    candidate.lower_band = lower_band;
    candidate.upper_y0 = upper_y0;
    candidate.lower_skip = 0;
    candidate.lower_end = lower_end;
    candidate.lower_shift = lower_shift;
    candidate.confidence = barline_score;
    candidate.merged_from.push_back(
        MergePart{static_cast<int>(upper_frame), upper_y0, upper_image.height});
    candidate.merged_from.push_back(MergePart{static_cast<int>(lower_frame), 0, lower_end});
    // 合成灰度样本（页面坐标以上帧为准，t 从 upper_y0 起）：上帧 → 下帧；两帧之间留白。
    candidate.sample.width = std::min(upper_gray.width, lower_gray.width);
    candidate.sample.height = merged_height;
    candidate.sample.pixels.assign(
        static_cast<std::size_t>(candidate.sample.width) *
            static_cast<std::size_t>(candidate.sample.height),
        255);
    for (int offset = 0; offset < merged_height; ++offset) {
        const int coordinate = upper_y0 + offset;
        const uint8_t* source = nullptr;
        if (coordinate < upper_gray.height && coordinate >= 0) {
            source = upper_gray.pixels.data() + upper_gray.index(0, coordinate);
        } else {
            const int lower_row = coordinate - lower_shift;
            if (lower_row >= 0 && lower_row < lower_gray.height) {
                source = lower_gray.pixels.data() + lower_gray.index(0, lower_row);
            }
        }
        if (source == nullptr) {
            continue;
        }
        std::copy(source, source + candidate.sample.width,
                  candidate.sample.pixels.data() + candidate.sample.index(0, offset));
    }
    candidate.meta.y0 = 0;
    candidate.meta.y1 = merged_height;
    candidate.meta.first_line = upper_band_data.first_line - upper_y0;
    candidate.meta.staff_lines = kRowCompleteStaffLines;
    candidate.meta.tab_lines = upper_tab_count + lower_tab_count;
    candidate.meta.first_line_centers.reserve(upper_staff.size());
    for (const int center : upper_staff) {
        candidate.meta.first_line_centers.push_back(center - upper_y0);
    }
    candidate.meta.second_line_centers.reserve(
        static_cast<std::size_t>(candidate.meta.tab_lines));
    for (const int center : upper_band_data.second_line_centers) {
        const int shifted = center - upper_y0;
        if (shifted >= 0 && shifted < merged_height) {
            candidate.meta.second_line_centers.push_back(shifted);
        }
    }
    for (const int center : lower_tab) {
        const int shifted = center + lower_shift - upper_y0;
        if (shifted >= 0 && shifted < merged_height) {
            candidate.meta.second_line_centers.push_back(shifted);
        }
    }
    std::sort(candidate.meta.second_line_centers.begin(),
              candidate.meta.second_line_centers.end());
    // 上下白边墨迹：按样本顶部 1/4 与底部 1/8 统计（只作代表行取舍的辅助分）。
    const int top_strip = std::max(8, merged_height / 4);
    const int bottom_strip = std::max(8, merged_height / 8);
    for (int y = 0; y < std::min(merged_height, top_strip); ++y) {
        const uint8_t* row = candidate.sample.pixels.data() + candidate.sample.index(0, y);
        for (int x = 0; x < candidate.sample.width; ++x) {
            candidate.meta.top_ink += row[x] < 170 ? 1 : 0;
        }
    }
    for (int y = std::max(0, merged_height - bottom_strip); y < merged_height; ++y) {
        const uint8_t* row = candidate.sample.pixels.data() + candidate.sample.index(0, y);
        for (int x = 0; x < candidate.sample.width; ++x) {
            candidate.meta.bottom_ink += row[x] < 170 ? 1 : 0;
        }
    }
    return candidate;
}


double frame_pair_overlap_score(const GrayImage& upper_small, const GrayImage& lower_small,
                                double min_overlap) {
    if (upper_small.empty() || lower_small.empty()) {
        return -1.0;
    }
    const int width = std::min(upper_small.width, lower_small.width);
    if (width < 2) {
        return -1.0;
    }
    const int upper_height = upper_small.height;
    const int lower_height = lower_small.height;
    const int short_side = std::min(upper_height, lower_height);
    const int min_rows = std::max(
        2, static_cast<int>(std::lround(min_overlap * static_cast<double>(short_side))));
    const int max_rows = std::min(
        {upper_height - 1, lower_height - 1,
         static_cast<int>(std::lround(0.95 * static_cast<double>(lower_height)))});
    if (max_rows < min_rows) {
        return -1.0;
    }
    const auto row_profile = [width](const GrayImage& image) {
        std::vector<double> profile(static_cast<std::size_t>(image.height), 0.0);
        for (int y = 0; y < image.height; ++y) {
            int dark = 0;
            for (int x = 0; x < width; ++x) {
                dark += image.at(x, y) < 200 ? 1 : 0;
            }
            profile[static_cast<std::size_t>(y)] = static_cast<double>(dark);
        }
        return profile;
    };
    const std::vector<double> upper_profile = row_profile(upper_small);
    const std::vector<double> lower_profile = row_profile(lower_small);
    struct Candidate {
        int rows{0};
        double profile_score{0.0};
    };
    std::vector<Candidate> candidates;
    candidates.reserve(static_cast<std::size_t>(max_rows - min_rows + 1));
    for (int rows = min_rows; rows <= max_rows; ++rows) {
        double cross = 0.0;
        double upper_energy = 0.0;
        double lower_energy = 0.0;
        for (int offset = 0; offset < rows; ++offset) {
            const double upper_value =
                upper_profile[static_cast<std::size_t>(upper_height - rows + offset)];
            const double lower_value = lower_profile[static_cast<std::size_t>(offset)];
            cross += upper_value * lower_value;
            upper_energy += upper_value * upper_value;
            lower_energy += lower_value * lower_value;
        }
        if (upper_energy < 1e-6 || lower_energy < 1e-6) {
            continue;
        }
        candidates.push_back(
            Candidate{rows, cross / std::sqrt(upper_energy * lower_energy)});
    }
    if (candidates.empty()) {
        return -1.0;
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& first, const Candidate& second) {
                  return first.profile_score > second.profile_score;
              });
    double best = -2.0;
    constexpr int kMaxVerifyCandidates = 4;
    int verified = 0;
    std::vector<int> verified_rows;
    for (const Candidate& candidate : candidates) {
        // 相邻候选行数只差几行时只验一个，避免重复计算。
        bool near_existing = false;
        for (const int rows : verified_rows) {
            if (std::abs(rows - candidate.rows) <= 2) {
                near_existing = true;
                break;
            }
        }
        if (near_existing) {
            continue;
        }
        const double score =
            region_ncc(upper_small, upper_height - candidate.rows, lower_small, 0, width,
                       candidate.rows);
        best = std::max(best, score);
        verified_rows.push_back(candidate.rows);
        ++verified;
        if (verified >= kMaxVerifyCandidates) {
            break;
        }
    }
    return best;
}

std::vector<int> estimate_frame_order(std::span<const common::Image> images, double min_overlap) {
    const int count = static_cast<int>(images.size());
    std::vector<int> order;
    order.reserve(images.size());
    if (count <= 0) {
        return order;
    }
    std::vector<GrayImage> smalls;
    smalls.reserve(images.size());
    for (const common::Image& image : images) {
        smalls.push_back(column_sample(to_gray(image), 96));
    }
    std::vector<double> scores(static_cast<std::size_t>(count) * static_cast<std::size_t>(count),
                               -1.0);
    for (int from = 0; from < count; ++from) {
        for (int to = 0; to < count; ++to) {
            if (from == to) {
                continue;
            }
            scores[static_cast<std::size_t>(from) * count + to] =
                frame_pair_overlap_score(smalls[static_cast<std::size_t>(from)],
                                         smalls[static_cast<std::size_t>(to)], min_overlap);
        }
    }
    const auto score = [&](int from, int to) {
        return scores[static_cast<std::size_t>(from) * count + to];
    };
    // 起点：最不像有前驱的帧（最大入边分数最小），同分取输入顺序靠前者。
    int start = 0;
    double start_incoming = 1e9;
    for (int candidate = 0; candidate < count; ++candidate) {
        double incoming = -1e9;
        for (int from = 0; from < count; ++from) {
            if (from != candidate) {
                incoming = std::max(incoming, score(from, candidate));
            }
        }
        if (incoming < start_incoming) {
            start_incoming = incoming;
            start = candidate;
        }
    }
    std::vector<bool> visited(static_cast<std::size_t>(count), false);
    int current = start;
    visited[static_cast<std::size_t>(current)] = true;
    order.push_back(current);
    while (static_cast<int>(order.size()) < count) {
        int best_next = -1;
        double best_score = -2.0;
        for (int candidate = 0; candidate < count; ++candidate) {
            if (visited[static_cast<std::size_t>(candidate)]) {
                continue;
            }
            const double candidate_score = score(current, candidate);
            if (candidate_score > best_score) {
                best_score = candidate_score;
                best_next = candidate;
            }
        }
        if (best_next < 0) {
            break;
        }
        visited[static_cast<std::size_t>(best_next)] = true;
        order.push_back(best_next);
        current = best_next;
    }
    return order;
}

// 输入顺序可信检测（row_mode 默认路径）：按原输入顺序看相邻帧能否可靠拼上——系统带有
// 重叠（overlap_band_count > 0）、V 带对不上但帧缝切在同一系统中间且线网格合并候选成立
// （P2.5 candidate），或者帧级画面重叠 NCC 达标（兜底，不依赖系统带检测）。
// 已有序的 V 输入帧间系统连续，走旧顺序拼接路径，输出与行模式之前
// 逐字节一致；只有乱序/缺帧导致相邻对基本对不上时才进行模式。
}  // namespace

OrderedInputCheck check_input_order(std::span<const common::Image> images, double min_overlap) {
    OrderedInputCheck check;
    const int count = static_cast<int>(images.size());
    if (count <= 1) {
        check.ordered = true;
        return check;
    }
    std::vector<FrameBands> frames;
    frames.reserve(images.size());
    std::vector<GrayImage> smalls;
    smalls.reserve(images.size());
    bool any_ok = false;
    for (const common::Image& image : images) {
        frames.push_back(extract_bands(image));
        any_ok = any_ok || frames.back().ok;
        smalls.push_back(column_sample(to_gray(image), 96));
    }
    if (!any_ok) {
        return check;
    }
    for (int index = 1; index < count; ++index) {
        ++check.pairs;
        const std::size_t upper_index = static_cast<std::size_t>(index - 1);
        const std::size_t lower_index = static_cast<std::size_t>(index);
        const FrameBands& upper = frames[upper_index];
        const FrameBands& lower = frames[lower_index];
        bool matched = upper.ok && lower.ok && overlap_band_count(upper, lower) > 0;
        if (!matched && upper.ok && lower.ok && !upper.bands.empty() && !lower.bands.empty()) {
            matched = has_frame_merge_candidate(images, frames, index - 1, index);
        }
        if (!matched) {
            const double overlap_score = frame_pair_overlap_score(
                smalls[upper_index], smalls[lower_index], min_overlap);
            matched = overlap_score >= kMinStitchScore;
        }
        check.matched += matched ? 1 : 0;
    }
    // 归一化可靠性：匹配对占比（不设绝对“允许缺口”数）；多数相邻帧能拼上才判已有序。
    constexpr double kOrderedMinMatchRatio = 0.60;
    const int required =
        std::max(1, static_cast<int>(std::ceil(static_cast<double>(check.pairs) *
                                               kOrderedMinMatchRatio)));
    check.ordered = check.matched >= required;
    return check;
}


// 线块内容 NCC：取 band 里 staff 块（优先）或 TAB 块的行窗口，跳过谱线/TAB 弦行后算 NCC。
// 用于判定“被帧底/帧顶切半的行是否在某帧完整行里已经出现过”（同内容 → 覆盖，不重复输出）。
double line_block_ncc(const GrayImage& sample_a, const SystemBand& band_a,
                      const GrayImage& sample_b, const SystemBand& band_b,
                      double staff_spacing, bool force_tab = false) {
    if (sample_a.empty() || sample_b.empty()) {
        return -1.0;
    }
    const GrayImage a = column_sample(sample_a, 160);
    const GrayImage b = column_sample(sample_b, 160);
    if (a.empty() || b.empty()) {
        return -1.0;
    }
    const auto pick_block = [force_tab](const SystemBand& band, int offset) {
        std::vector<int> centers;
        if (force_tab) {
            centers = drop_edge_centers(band.second_line_centers);
        }
        if (centers.empty()) {
            centers = drop_edge_centers(band.first_line_centers);
        }
        if (centers.empty()) {
            centers = drop_edge_centers(band.second_line_centers);
        }
        if (centers.empty()) {
            return std::pair<int, int>{band.y0, band.y1};
        }
        return std::pair<int, int>{centers.front() + offset, centers.back() + offset};
    };
    const auto [first_begin, first_end] = pick_block(band_a, 0);
    const auto [second_begin, second_end] = pick_block(band_b, 0);
    const int pad = std::max(4, static_cast<int>(std::lround(staff_spacing * 0.25)));
    const int begin_a = std::clamp(first_begin - band_a.y0 - pad, 0, std::max(0, a.height - 1));
    const int begin_b = std::clamp(second_begin - band_b.y0 - pad, 0, std::max(0, b.height - 1));
    const int span_rows = std::max(8, static_cast<int>(std::lround(staff_spacing * 4.0)) + 2 * pad);
    const int rows = std::min({span_rows, a.height - begin_a, b.height - begin_b});
    if (rows < 8) {
        return -1.0;
    }
    const int columns = std::min(a.width, b.width);
    if (columns < 8) {
        return -1.0;
    }
    const auto is_line_row = [columns](const GrayImage& image, int y) {
        int dark = 0;
        for (int x = 0; x < columns; ++x) {
            dark += image.at(x, y) < 200 ? 1 : 0;
        }
        return dark * 100 >= columns * 35;
    };
    double sum_a = 0.0;
    double sum_b = 0.0;
    double sq_a = 0.0;
    double sq_b = 0.0;
    double cross = 0.0;
    std::size_t count = 0;
    for (int y = 0; y < rows; ++y) {
        const int upper_y = begin_a + y;
        const int lower_y = begin_b + y;
        if (is_line_row(a, upper_y) || is_line_row(b, lower_y)) {
            continue;
        }
        for (int x = 0; x < columns; ++x) {
            const double value_a = static_cast<double>(a.at(x, upper_y));
            const double value_b = static_cast<double>(b.at(x, lower_y));
            sum_a += value_a;
            sum_b += value_b;
            sq_a += value_a * value_a;
            sq_b += value_b * value_b;
            cross += value_a * value_b;
            ++count;
        }
    }
    if (count < 100) {
        return -1.0;
    }
    const double inv = 1.0 / static_cast<double>(count);
    const double mean_a = sum_a * inv;
    const double mean_b = sum_b * inv;
    const double var_a = std::max(0.0, sq_a * inv - mean_a * mean_a);
    const double var_b = std::max(0.0, sq_b * inv - mean_b * mean_b);
    if (var_a < 1e-6 || var_b < 1e-6) {
        return -1.0;
    }
    return (cross * inv - mean_a * mean_b) / std::sqrt(var_a * var_b);
}

// 线块竖线 x：行区间内“整列都墨”的窄列（按连续列聚成线，宽度 >6 的粗块不算小节线）。
std::vector<int> block_barline_xs(const GrayImage& gray, int y0, int y1) {
    std::vector<int> centers;
    const int begin = std::max(0, y0);
    const int end = std::min(y1, gray.height);
    if (gray.width <= 0 || end - begin < 8) {
        return centers;
    }
    std::vector<int> columns;
    for (int x = 0; x < gray.width; ++x) {
        int dark = 0;
        for (int y = begin; y < end; ++y) {
            dark += gray.at(x, y) < 170 ? 1 : 0;
        }
        if (dark * 100 >= (end - begin) * 85) {
            columns.push_back(x);
        }
    }
    for (std::size_t index = 0; index < columns.size();) {
        std::size_t run_end = index;
        while (run_end + 1 < columns.size() && columns[run_end + 1] == columns[run_end] + 1) {
            ++run_end;
        }
        const int width = columns[run_end] - columns[index] + 1;
        if (width <= 6) {
            centers.push_back((columns[index] + columns[run_end]) / 2);
        }
        index = run_end + 1;
    }
    return centers;
}

// 两条竖线序列的 x 对齐得分：a 的每条线能在 b 的 ±3px 内找到对应（Jaccard 近似）。
double barline_x_match_score(const std::vector<int>& a, const std::vector<int>& b) {
    if (a.size() < 2 || b.empty()) {
        return 0.0;
    }
    std::size_t matched = 0;
    for (const int center : a) {
        for (const int other : b) {
            if (std::abs(center - other) <= 3) {
                ++matched;
                break;
            }
        }
    }
    return static_cast<double>(matched) / static_cast<double>(a.size());
}

// 最大权二分匹配（Hungarian，O(n³)）；返回每行匹配到的列（-1=未匹配）。
// 左侧 staff partial、右侧 tab partial；权重 <=0 的边视为不可配，允许 unmatched。
std::vector<int> hungarian_max_assignment(const std::vector<std::vector<double>>& weight) {
    std::vector<int> assignment;
    const int rows = static_cast<int>(weight.size());
    assignment.assign(static_cast<std::size_t>(std::max(0, rows)), -1);
    if (rows == 0) {
        return assignment;
    }
    const int cols = static_cast<int>(weight.front().size());
    if (cols == 0) {
        return assignment;
    }
    const int size = std::max(rows, cols);
    std::vector<std::vector<double>> cost(static_cast<std::size_t>(size),
                                          std::vector<double>(static_cast<std::size_t>(size), 0.0));
    for (int i = 0; i < size; ++i) {
        for (int j = 0; j < size; ++j) {
            const double benefit = (i < rows && j < cols) ? std::max(0.0, weight[i][j]) : 0.0;
            cost[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = -benefit;
        }
    }
    // Hungarian 最小代价（1-indexed；内部用 cost 的负收益，等价最大权）。
    const double inf = 1e18;
    std::vector<double> u(static_cast<std::size_t>(size) + 1, 0.0);
    std::vector<double> v(static_cast<std::size_t>(size) + 1, 0.0);
    std::vector<int> p(static_cast<std::size_t>(size) + 1, 0);
    std::vector<int> way(static_cast<std::size_t>(size) + 1, 0);
    for (int i = 1; i <= size; ++i) {
        p[0] = i;
        int j0 = 0;
        std::vector<double> minv(static_cast<std::size_t>(size) + 1, inf);
        std::vector<char> used(static_cast<std::size_t>(size) + 1, 0);
        do {
            used[static_cast<std::size_t>(j0)] = 1;
            const int i0 = p[static_cast<std::size_t>(j0)];
            double delta = inf;
            int j1 = 0;
            for (int j = 1; j <= size; ++j) {
                if (used[static_cast<std::size_t>(j)]) {
                    continue;
                }
                const double cur = cost[static_cast<std::size_t>(i0 - 1)]
                                        [static_cast<std::size_t>(j - 1)] -
                                   u[static_cast<std::size_t>(i0)] -
                                   v[static_cast<std::size_t>(j)];
                if (cur < minv[static_cast<std::size_t>(j)]) {
                    minv[static_cast<std::size_t>(j)] = cur;
                    way[static_cast<std::size_t>(j)] = j0;
                }
                if (minv[static_cast<std::size_t>(j)] < delta) {
                    delta = minv[static_cast<std::size_t>(j)];
                    j1 = j;
                }
            }
            for (int j = 0; j <= size; ++j) {
                if (used[static_cast<std::size_t>(j)]) {
                    u[static_cast<std::size_t>(p[static_cast<std::size_t>(j)])] += delta;
                    v[static_cast<std::size_t>(j)] -= delta;
                } else {
                    minv[static_cast<std::size_t>(j)] -= delta;
                }
            }
            j0 = j1;
        } while (p[static_cast<std::size_t>(j0)] != 0);
        do {
            const int j1 = way[static_cast<std::size_t>(j0)];
            p[static_cast<std::size_t>(j0)] = p[static_cast<std::size_t>(j1)];
            j0 = j1;
        } while (j0 != 0);
    }
    for (int j = 1; j <= size; ++j) {
        const int i = p[static_cast<std::size_t>(j)];
        if (i >= 1 && i <= rows && j <= cols && weight[static_cast<std::size_t>(i - 1)]
                                                         [static_cast<std::size_t>(j - 1)] > 0.0) {
            assignment[static_cast<std::size_t>(i - 1)] = j - 1;
        }
    }
    return assignment;
}

// 合成行是否与某条权威完整行重复（同内容多帧）：结构一致 + 内容/号行 NCC。
bool synthetic_duplicates_complete(const RowCandidate& merged,
                                   const std::vector<RowCandidate>& authoritative,
                                   const std::vector<FrameBands>& frames) {
    for (const RowCandidate& complete : authoritative) {
        if (complete.frame == merged.frame || complete.frame == merged.lower_frame) {
            continue;
        }
        const SystemBand& other_band = frames[complete.frame].bands[complete.band];
        if (!row_structure_compatible(merged.meta, other_band)) {
            continue;
        }
        const GrayImage& other_sample = frames[complete.frame].samples[complete.band];
        const double content =
            row_content_ncc(merged.sample, merged.meta, other_sample, other_band);
        const double number = row_number_ncc(merged.sample, merged.meta, true, other_sample,
                                             other_band, other_band.y0 > kRowTopGluePx);
        if (number < 0.0 ? content >= kRowDupClippedContentNcc
                         : (content >= kRowDupContentNcc && number >= kRowDupNumberNcc)) {
            return true;
        }
    }
    return false;
}

// 帧重叠图：链边=内容顺序相邻帧（方向=捕获顺序），另加 band 重叠边；候选按图路径长度约束，
// 不用固定帧号窗口。方向证据来自内容顺序（estimate_frame_order），与输入文件名顺序无关。
std::vector<std::vector<int>> build_overlap_graph(const std::vector<FrameBands>& frames,
                                                  const std::vector<int>& frame_order) {
    const int count = static_cast<int>(frames.size());
    std::vector<std::vector<int>> adjacency(static_cast<std::size_t>(count));
    const auto add_edge = [&](int from, int to) {
        if (from == to) {
            return;
        }
        auto& edges = adjacency[static_cast<std::size_t>(from)];
        if (std::find(edges.begin(), edges.end(), to) == edges.end()) {
            edges.push_back(to);
        }
    };
    for (std::size_t position = 1; position < frame_order.size(); ++position) {
        const int from = frame_order[position - 1];
        const int to = frame_order[position];
        add_edge(from, to);
        add_edge(to, from);
    }
    for (int first = 0; first < count; ++first) {
        for (int second = first + 1; second < count; ++second) {
            if (overlap_band_count(frames[static_cast<std::size_t>(first)],
                                   frames[static_cast<std::size_t>(second)]) <= 0 &&
                frames[static_cast<std::size_t>(first)].bands.size() >= 2 &&
                frames[static_cast<std::size_t>(second)].bands.size() >= 2) {
                continue;
            }
            std::size_t first_position = frame_order.size();
            std::size_t second_position = frame_order.size();
            for (std::size_t index = 0; index < frame_order.size(); ++index) {
                if (frame_order[index] == first) {
                    first_position = index;
                }
                if (frame_order[index] == second) {
                    second_position = index;
                }
            }
            if (first_position < second_position) {
                add_edge(first, second);
                add_edge(second, first);
            } else if (second_position < first_position) {
                add_edge(second, first);
                add_edge(first, second);
            }
        }
    }
    return adjacency;
}

std::vector<std::vector<int>> graph_distances(const std::vector<std::vector<int>>& adjacency) {
    const int count = static_cast<int>(adjacency.size());
    constexpr int kInf = 1 << 20;
    std::vector<std::vector<int>> distances(
        static_cast<std::size_t>(count), std::vector<int>(static_cast<std::size_t>(count), kInf));
    for (int source = 0; source < count; ++source) {
        std::vector<int> queue;
        queue.push_back(source);
        distances[static_cast<std::size_t>(source)][static_cast<std::size_t>(source)] = 0;
        for (std::size_t head = 0; head < queue.size(); ++head) {
            const int current = queue[head];
            for (const int next : adjacency[static_cast<std::size_t>(current)]) {
                if (distances[static_cast<std::size_t>(source)][static_cast<std::size_t>(next)] >
                    distances[static_cast<std::size_t>(source)][static_cast<std::size_t>(current)] +
                        1) {
                    distances[static_cast<std::size_t>(source)]
                             [static_cast<std::size_t>(next)] =
                        distances[static_cast<std::size_t>(source)]
                                 [static_cast<std::size_t>(current)] +
                        1;
                    queue.push_back(next);
                }
            }
        }
    }
    return distances;
}

// 旧顺序路径输出是否仍含重复行（按行身份：线数/线距结构 + 内容 NCC + 号行 NCC）。
// 用于入口分派：旧路径无重复 → 保持旧输出（逐字节基线）；有重复 → 改走行模式去重。
bool has_duplicate_output_rows(const StitchOutput& output) {
    std::vector<FrameBands> pages;
    pages.reserve(output.pages.size());
    for (const StitchedPage& page : output.pages) {
        pages.push_back(extract_bands_structured(page.image));
    }
    for (std::size_t first_page = 0; first_page < pages.size(); ++first_page) {
        const FrameBands& first = pages[first_page];
        if (!first.ok) {
            continue;
        }
        for (std::size_t second_page = first_page; second_page < pages.size(); ++second_page) {
            const FrameBands& second = pages[second_page];
            if (!second.ok) {
                continue;
            }
            for (std::size_t first_band = 0; first_band < first.bands.size(); ++first_band) {
                for (std::size_t second_band = 0; second_band < second.bands.size();
                     ++second_band) {
                    if (first_page == second_page && first_band == second_band) {
                        continue;
                    }
                    const SystemBand& band_a = first.bands[first_band];
                    const SystemBand& band_b = second.bands[second_band];
                    if (!row_structure_compatible(band_a, band_b)) {
                        continue;
                    }
                    const GrayImage& sample_a = first.samples[first_band];
                    const GrayImage& sample_b = second.samples[second_band];
                    if (sample_a.empty() || sample_b.empty()) {
                        continue;
                    }
                    const double content = row_content_ncc(sample_a, band_a, sample_b, band_b);
                    if (content < kRowDupContentNcc) {
                        continue;
                    }
                    const double number = row_number_ncc(
                        sample_a, band_a, band_a.y0 > kRowTopGluePx, sample_b, band_b,
                        band_b.y0 > kRowTopGluePx);
                    const bool duplicate =
                        number < 0.0 ? content >= kRowDupClippedContentNcc
                                     : number >= kRowDupNumberNcc;
                    if (duplicate) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

StitchOutput stitch_systems_rows(std::span<const common::Image> images,
                                 std::span<const Mask> masks, const PurifyOptions& options,
                                 int* row_count) {
    StitchOutput out;
    if (images.empty()) {
        return out;
    }
    std::vector<FrameBands> frames;
    frames.reserve(images.size());
    for (std::size_t index = 0; index < images.size(); ++index) {
        FrameBands bands = extract_bands_structured(images[index]);
        if (!bands.ok) {
            PurifyWarning warning;
            warning.code = "system_stitch_failed";
            warning.message =
                "row mode: video frame " + std::to_string(index) + " has no usable system bands";
            warning.where = std::nullopt;
            out.warnings.push_back(std::move(warning));
            out.pages.clear();
            return out;
        }
        frames.push_back(std::move(bands));
    }
    int page_width = images.front().width;
    for (const common::Image& image : images) {
        page_width = std::min(page_width, image.width);
    }
    if (page_width < 2) {
        return out;
    }
    const int max_stitch_height = effective_max_side(options.max_side_px);

    // 帧灰度按需构建（只有存在 partial 的帧 / 其配对候选帧才需要）。
    std::vector<GrayImage> grays(frames.size());
    std::vector<bool> gray_ready(frames.size(), false);
    const auto ensure_gray = [&](std::size_t frame_index) -> const GrayImage& {
        if (!gray_ready[frame_index]) {
            grays[frame_index] = to_gray(images[frame_index]);
            gray_ready[frame_index] = true;
        }
        return grays[frame_index];
    };

    // 1) 收集完整行与帧顶/帧底切半的 partial 行。
    std::vector<RowRef> complete_rows;
    std::vector<RowRef> bottom_fragments;   // 帧底切半：staff 可见、TAB 缺/被切
    std::vector<RowRef> top_fragments;      // 帧顶切半：staff 被切、TAB 可见
    for (std::size_t frame_index = 0; frame_index < frames.size(); ++frame_index) {
        const FrameBands& frame = frames[frame_index];
        const int frame_height = images[frame_index].height;
        for (std::size_t band_index = 0; band_index < frame.bands.size(); ++band_index) {
            const SystemBand& band = frame.bands[band_index];
            if (band_is_complete_row(band)) {
                complete_rows.push_back(RowRef{frame_index, band_index});
                continue;
            }
            const bool touches_bottom = band.y1 >= frame_height - 8;
            const bool touches_top = band.y0 <= kRowTopGluePx;
            if (touches_bottom && band.staff_lines >= 4) {
                bottom_fragments.push_back(RowRef{frame_index, band_index});
            } else if (touches_top && band.staff_lines < 4 && band.tab_lines >= 1) {
                top_fragments.push_back(RowRef{frame_index, band_index});
            }
        }
    }
    const std::size_t partial_total = bottom_fragments.size() + top_fragments.size();
    const RowLayoutPrior prior = estimate_row_prior(frames, complete_rows);
    // 弦数来自 fragment 统计（完整行众数优先，其次所有带观测众数）；未知=0，不猜。
    int complete_tab_lines = prior.valid ? prior.tab_lines : 0;
    if (complete_tab_lines <= 0) {
        std::vector<int> observed_tab_counts;
        for (const FrameBands& frame : frames) {
            for (const SystemBand& band : frame.bands) {
                if (band.tab_lines >= 2) {
                    observed_tab_counts.push_back(band.tab_lines);
                }
            }
        }
        if (!observed_tab_counts.empty()) {
            std::sort(observed_tab_counts.begin(), observed_tab_counts.end());
            int best_count = observed_tab_counts.front();
            std::size_t best_hits = 0;
            for (std::size_t index = 0; index < observed_tab_counts.size();) {
                std::size_t end = index;
                while (end < observed_tab_counts.size() &&
                       observed_tab_counts[end] == observed_tab_counts[index]) {
                    ++end;
                }
                if (end - index >= best_hits) {
                    best_hits = end - index;
                    best_count = observed_tab_counts[index];
                }
                index = end;
            }
            complete_tab_lines = best_count;
        }
    }

    // ---- Phase 1：fragment 描述符（complete / staff_partial / tab_partial）----
    struct FragmentInfo {
        std::size_t frame{0};
        std::size_t band{0};
        enum class Kind { kComplete, kStaffPartial, kTabPartial } kind{Kind::kComplete};
        int staff_lines{0};
        int tab_lines{0};
        int number_ink{0};
        double quality{0.0};
        double ink_coverage{0.0};
        double ui_ratio{0.0};
        bool has_staff{false};
        bool has_tab{false};
        std::uint32_t content_hash{0};
        std::string observation_id;
        std::vector<int> barline_xs;
    };
    const auto build_fragment = [&](const RowRef& ref, FragmentInfo::Kind kind) {
        FragmentInfo info;
        info.frame = ref.frame;
        info.band = ref.band;
        info.kind = kind;
        const FrameBands& frame = frames[ref.frame];
        const SystemBand& band = frame.bands[ref.band];
        const GrayImage& sample = frame.samples[ref.band];
        info.staff_lines = band.staff_lines;
        info.tab_lines = band.tab_lines;
        info.has_staff = band.staff_lines >= 4 && !band.first_line_centers.empty();
        info.has_tab = band.tab_lines >= 2 && !band.second_line_centers.empty();
        if (info.has_staff) {
            const int staff_first = band.first_line_centers.front() - band.y0;
            int dark = 0;
            for (int y = 0; y < std::min(staff_first, sample.height); ++y) {
                const uint8_t* row = sample.pixels.data() + sample.index(0, y);
                for (int x = 0; x < sample.width; ++x) {
                    dark += row[x] < 170 ? 1 : 0;
                }
            }
            info.number_ink = dark;
        }
        int dark = 0;
        for (const uint8_t value : sample.pixels) {
            dark += value < 170 ? 1 : 0;
        }
        info.ink_coverage = sample.pixels.empty()
                                ? 0.0
                                : static_cast<double>(dark) /
                                      static_cast<double>(sample.pixels.size());
        if (ref.frame < masks.size() && masks[ref.frame].width > 0 &&
            masks[ref.frame].height > 0) {
            const Mask& mask = masks[ref.frame];
            long long hidden = 0;
            for (int y = std::max(0, band.y0); y < std::min(band.y1, mask.height); ++y) {
                for (int x = 0; x < mask.width; ++x) {
                    hidden += mask.bits[static_cast<std::size_t>(mask.index(x, y))] != 0 ? 1 : 0;
                }
            }
            const long long area =
                static_cast<long long>(std::max(1, band.y1 - band.y0)) * mask.width;
            info.ui_ratio = std::min(1.0, static_cast<double>(hidden) / static_cast<double>(area));
        }
        const double staff_ratio = std::min(1.0, static_cast<double>(band.staff_lines) / 5.0);
        const double tab_ratio =
            std::min(1.0, static_cast<double>(band.tab_lines) /
                              static_cast<double>(std::max(1, prior.tab_lines)));
        info.quality = std::clamp(0.45 + 0.25 * staff_ratio + 0.20 * tab_ratio +
                                      0.30 * info.ink_coverage - 0.40 * info.ui_ratio,
                                  0.0, 1.0);
        // 竖线 x 用于覆盖证明（barline 序列是“同一行”的强证据）与候选打分。
        if (true) {
            const GrayImage& gray = ensure_gray(ref.frame);
            const int margin =
                std::max(2, static_cast<int>(std::lround(prior.staff_spacing * 0.2)));
            if (info.has_staff) {
                info.barline_xs = block_barline_xs(
                    gray, band.first_line_centers.front() - margin,
                    band.first_line_centers.back() +
                        static_cast<int>(std::lround(prior.staff_spacing)) + margin);
            } else if (info.has_tab) {
                const std::vector<int> tab = drop_edge_centers(band.second_line_centers);
                if (!tab.empty()) {
                    info.barline_xs = block_barline_xs(gray, tab.front() - margin,
                                                       tab.back() + margin);
                }
            }
        }
        info.content_hash = content_hash_bytes(sample.pixels);
        info.observation_id = observation_id_text(info.frame, info.band, info.content_hash);
        return info;
    };
    std::vector<FragmentInfo> complete_fragments;
    complete_fragments.reserve(complete_rows.size());
    for (const RowRef& ref : complete_rows) {
        complete_fragments.push_back(build_fragment(ref, FragmentInfo::Kind::kComplete));
    }
    std::vector<FragmentInfo> bottom_infos;
    bottom_infos.reserve(bottom_fragments.size());
    for (const RowRef& ref : bottom_fragments) {
        bottom_infos.push_back(build_fragment(ref, FragmentInfo::Kind::kStaffPartial));
    }
    std::vector<FragmentInfo> top_infos;
    top_infos.reserve(top_fragments.size());
    for (const RowRef& ref : top_fragments) {
        top_infos.push_back(build_fragment(ref, FragmentInfo::Kind::kTabPartial));
    }
    // ---- M1 assembly：fragments JSON（只读诊断；不参与任何判定）----
    common::Json assembly_fragments = common::Json::array();
    std::map<std::pair<std::size_t, std::size_t>, std::string> observation_ids;
    const auto append_fragment_json = [&](const FragmentInfo& info) {
        const SystemBand& band = frames[info.frame].bands[info.band];
        const char* kind_text = info.kind == FragmentInfo::Kind::kComplete
                                    ? "complete"
                                    : (info.kind == FragmentInfo::Kind::kStaffPartial
                                           ? "staff_partial"
                                           : "tab_partial");
        common::Json entry;
        entry["frame"] = static_cast<int>(info.frame);
        entry["band"] = static_cast<int>(info.band);
        entry["y0"] = band.y0;
        entry["y1"] = band.y1;
        entry["kind"] = kind_text;
        entry["complete"] = info.kind == FragmentInfo::Kind::kComplete;
        entry["staff_lines"] = info.staff_lines;
        entry["tab_lines"] = info.tab_lines;
        entry["declared_staff_lines"] = kRowCompleteStaffLines;
        entry["declared_tab_strings"] = complete_tab_lines;
        entry["staff_id_mask"] = line_id_mask(std::min(info.staff_lines, 16));
        entry["tab_id_mask"] = line_id_mask(std::min(info.tab_lines, 16));
        entry["barline_x"] = info.barline_xs;
        entry["quality"] = info.quality;
        entry["ink_rate"] = info.ink_coverage;
        entry["ui_ratio"] = info.ui_ratio;
        entry["number_ink"] = info.number_ink;
        entry["content_hash"] = hex8(info.content_hash);
        entry["observation_id"] = info.observation_id;
        observation_ids[std::make_pair(info.frame, info.band)] = info.observation_id;
        assembly_fragments.push_back(std::move(entry));
    };
    for (const FragmentInfo& info : complete_fragments) {
        append_fragment_json(info);
    }
    for (const FragmentInfo& info : bottom_infos) {
        append_fragment_json(info);
    }
    for (const FragmentInfo& info : top_infos) {
        append_fragment_json(info);
    }
    const auto observation_id_of = [&](std::size_t frame, std::size_t band) {
        const auto found = observation_ids.find(std::make_pair(frame, band));
        if (found != observation_ids.end()) {
            return found->second;
        }
        return "f" + std::to_string(frame) + "b" + std::to_string(band);
    };

    // ---- Phase 2：完整行权威（union-find 去重，保留更完整的一份）----
    std::vector<RowCandidate> complete_candidates;
    complete_candidates.reserve(complete_rows.size());
    for (const RowRef& ref : complete_rows) {
        RowCandidate candidate;
        candidate.frame = ref.frame;
        candidate.band = ref.band;
        complete_candidates.push_back(std::move(candidate));
    }
    std::vector<PurifyWarning> authoritative_probe;
    std::vector<std::vector<RowRef>> authoritative_groups;
    const std::vector<RowCandidate> authoritative_complete = dedupe_rows(
        frames, complete_candidates, authoritative_probe, &authoritative_groups, nullptr,
        nullptr, prior.staff_spacing);
    const std::size_t authoritative_count = authoritative_complete.size();
    common::Json assembly_authoritative = common::Json::array();
    for (std::size_t index = 0; index < authoritative_groups.size(); ++index) {
        const RowCandidate& representative = authoritative_complete[index];
        common::Json entry;
        entry["row_index"] = static_cast<int>(index);
        entry["representative"] = {
            {"frame", static_cast<int>(representative.frame)},
            {"band", static_cast<int>(representative.band)},
            {"observation_id", observation_id_of(representative.frame, representative.band)}};
        common::Json sources = common::Json::array();
        for (const RowRef& ref : authoritative_groups[index]) {
            sources.push_back({{"frame", static_cast<int>(ref.frame)},
                               {"band", static_cast<int>(ref.band)},
                               {"observation_id", observation_id_of(ref.frame, ref.band)}});
        }
        entry["sources"] = std::move(sources);
        assembly_authoritative.push_back(std::move(entry));
    }

    // ---- Phase 3：完整行权威 + 覆盖证据（权威优先：覆盖即结案，不进入配对）----
    // 证据冲突裁决（通用规则，不按 unit/frame）：
    //   - 若 partial 与**按内容顺序紧邻的下一帧**的互补半行能通过线数/弦距/行高/竖线校验，
    //     说明它是被切半的真实行 → 结构互补证据优先，不适用覆盖证明（跨页面重复乐句的线块/
    //     号行相似会造成假覆盖；stitch_truth 交叉验证：这类对被标注为 merged 而非 duplicate）。
    //   - 否则用覆盖证明（线块 NCC + 号行 NCC + 竖线 x 对齐）判 covered。
    const double coverage_min_overlap = effective_min_overlap(options.min_overlap);
    (void)coverage_min_overlap;
    std::vector<int> frame_order;
    if (partial_total > 0) {
        frame_order = estimate_frame_order(images, effective_min_overlap(options.min_overlap));
    }
    std::vector<std::vector<int>> overlap_graph;
    std::vector<std::vector<int>> graph_dist;
    if (!frame_order.empty()) {
        overlap_graph = build_overlap_graph(frames, frame_order);
        graph_dist = graph_distances(overlap_graph);
    }
    const auto frame_position = [&](std::size_t frame) {
        for (std::size_t index = 0; index < frame_order.size(); ++index) {
            if (frame_order[index] == static_cast<int>(frame)) {
                return static_cast<int>(index);
            }
        }
        return -1;
    };
    std::vector<bool> has_complement(partial_total, false);
    for (std::size_t bottom_index = 0; bottom_index < bottom_fragments.size();
         ++bottom_index) {
        const RowRef& bottom = bottom_fragments[bottom_index];
        const int bottom_position = frame_position(bottom.frame);
        if (bottom_position < 0) {
            continue;
        }
        for (std::size_t top_index = 0; top_index < top_fragments.size(); ++top_index) {
            const RowRef& top = top_fragments[top_index];
            if (frame_position(top.frame) != bottom_position + 1) {
                continue;
            }
            if (frames[top.frame].bands[top.band].staff_lines >= 4) {
                continue;
            }
            ensure_gray(bottom.frame);
            ensure_gray(top.frame);
            if (plan_partial_merge(frames, images, grays, bottom.frame, bottom.band, top.frame,
                                   top.band, prior)) {
                has_complement[bottom_index] = true;
                has_complement[bottom_fragments.size() + top_index] = true;
                break;
            }
        }
    }
    int covered_count = 0;
    int unmerged_count = 0;
    std::vector<PurifyWarning> partial_warnings;
    std::vector<bool> covered_flags(partial_total, false);
    std::vector<std::string> unmerged_reasons(partial_total);
    std::vector<double> coverage_ncc(partial_total, -1.0);
    std::vector<double> coverage_number(partial_total, -1.0);
    std::vector<double> coverage_barline(partial_total, -1.0);
    common::Json assembly_decisions = common::Json::array();
    const auto record_covered = [&](std::size_t partial_index, const RowRef& partial,
                                    const RowRef& complete) {
        covered_flags[partial_index] = true;
        ++covered_count;
        assembly_decisions.push_back(
            {{"decision", "covered"},
             {"fragment", {{"frame", static_cast<int>(partial.frame)},
                           {"band", static_cast<int>(partial.band)},
                           {"observation_id", observation_id_of(partial.frame, partial.band)}}},
             {"partner", {{"frame", static_cast<int>(complete.frame)},
                          {"band", static_cast<int>(complete.band)},
                          {"observation_id", observation_id_of(complete.frame, complete.band)}}},
             {"evidence", {{"line_block_ncc", coverage_ncc[partial_index]},
                            {"number_ncc", coverage_number[partial_index]},
                            {"barline_x_match", coverage_barline[partial_index]},
                            {"structural_complement_requires_merge", 1}}}});
        PurifyWarning warning;
        warning.code = "row_partial_covered";
        warning.message = "row mode: partial row frame " +
                          std::to_string(partial.frame) + " band " +
                          std::to_string(partial.band) + " covered by complete row frame " +
                          std::to_string(complete.frame) + " band " +
                          std::to_string(complete.band);
        warning.where = std::nullopt;
        partial_warnings.push_back(std::move(warning));
    };
    const auto record_unmerged = [&](std::size_t partial_index, const RowRef& partial,
                                     const std::string& reason) {
        if (unmerged_reasons[partial_index].empty()) {
            ++unmerged_count;
        }
        unmerged_reasons[partial_index] = reason;
        assembly_decisions.push_back(
            {{"decision", "unmerged"},
             {"fragment", {{"frame", static_cast<int>(partial.frame)},
                           {"band", static_cast<int>(partial.band)},
                           {"observation_id", observation_id_of(partial.frame, partial.band)}}},
             {"reason", reason}});
        const SystemBand& band = frames[partial.frame].bands[partial.band];
        std::string missing_block;
        if (band.staff_lines >= 4) {
            missing_block = "staff half present (number row + 5 staff lines), missing TAB half";
        } else if (band.tab_lines >= 1) {
            missing_block = "TAB half present, missing staff half + printed number row";
        } else {
            missing_block = "no staff/TAB block complete enough to rebuild the row";
        }
        PurifyWarning warning;
        warning.code = "row_partial_unmerged";
        warning.message =
            "row mode: unmerged partial row frame " + std::to_string(partial.frame) +
            " band " + std::to_string(partial.band) + " (y=[" + std::to_string(band.y0) +
            "," + std::to_string(band.y1) + ") staff=" + std::to_string(band.staff_lines) +
            " tab=" + std::to_string(band.tab_lines) + "): " + missing_block + "; " + reason;
        warning.where = std::nullopt;
        partial_warnings.push_back(std::move(warning));
    };
    const auto find_complete_info = [&](const RowRef& complete) {
        for (const FragmentInfo& info : complete_fragments) {
            if (info.frame == complete.frame && info.band == complete.band) {
                return info;
            }
        }
        return FragmentInfo{};
    };
    for (std::size_t index = 0; index < bottom_fragments.size(); ++index) {
        if (has_complement[index]) {
            continue;   // 结构互补优先：这是被切半的真实行，不判覆盖
        }
        const RowRef& partial = bottom_fragments[index];
        const SystemBand& partial_band = frames[partial.frame].bands[partial.band];
        for (const RowCandidate& complete : authoritative_complete) {
            if (complete.frame == partial.frame) {
                continue;
            }
            const SystemBand& complete_band = frames[complete.frame].bands[complete.band];
            if (complete_band.staff_lines != partial_band.staff_lines) {
                continue;
            }
            const GrayImage& partial_sample = frames[partial.frame].samples[partial.band];
            const GrayImage& complete_sample = frames[complete.frame].samples[complete.band];
            const double ncc = line_block_ncc(partial_sample, partial_band, complete_sample,
                                              complete_band, prior.staff_spacing);
            if (ncc < 0.90) {
                continue;
            }
            const double number = row_number_ncc(
                partial_sample, partial_band,
                number_row_not_clipped(partial_band, prior.staff_spacing), complete_sample,
                complete_band, number_row_not_clipped(complete_band, prior.staff_spacing));
            const bool number_ok =
                number < 0.0 ? ncc >= kRowDupClippedContentNcc : number >= kRowDupNumberNcc;
            if (!number_ok) {
                continue;
            }
            const FragmentInfo complete_info =
                find_complete_info(RowRef{complete.frame, complete.band});
            const double barline_score =
                barline_x_match_score(bottom_infos[index].barline_xs, complete_info.barline_xs);
            const bool barline_usable =
                bottom_infos[index].barline_xs.size() >= 2 && complete_info.barline_xs.size() >= 2;
            if (barline_usable && barline_score < 0.60) {
                continue;
            }
            coverage_ncc[index] = ncc;
            coverage_number[index] = number;
            coverage_barline[index] = barline_score;
            record_covered(index, partial, RowRef{complete.frame, complete.band});
            break;
        }
    }
    for (std::size_t index = 0; index < top_fragments.size(); ++index) {
        const std::size_t partial_index = bottom_fragments.size() + index;
        if (has_complement[partial_index]) {
            continue;
        }
        const RowRef& partial = top_fragments[index];
        const SystemBand& partial_band = frames[partial.frame].bands[partial.band];
        for (const RowCandidate& complete : authoritative_complete) {
            if (complete.frame == partial.frame) {
                continue;
            }
            const SystemBand& complete_band = frames[complete.frame].bands[complete.band];
            const double ncc =
                line_block_ncc(frames[partial.frame].samples[partial.band], partial_band,
                               frames[complete.frame].samples[complete.band], complete_band,
                               prior.staff_spacing, true);
            if (ncc < 0.90) {
                continue;
            }
            const FragmentInfo complete_info =
                find_complete_info(RowRef{complete.frame, complete.band});
            const double barline_score = barline_x_match_score(top_infos[index].barline_xs,
                                                               complete_info.barline_xs);
            const bool barline_usable =
                top_infos[index].barline_xs.size() >= 2 && complete_info.barline_xs.size() >= 2;
            if (barline_usable && barline_score < 0.60) {
                continue;
            }
            coverage_ncc[partial_index] = ncc;
            coverage_barline[partial_index] = barline_score;
            record_covered(partial_index, partial, RowRef{complete.frame, complete.band});
            break;
        }
    }

    // ---- Phase 4：只对 residual partial 生成候选（帧序/邻域剪枝，禁止全帧 n²）----
    std::vector<std::size_t> residual_bottoms;
    std::vector<std::size_t> residual_tops;
    for (std::size_t index = 0; index < bottom_fragments.size(); ++index) {
        if (!covered_flags[index]) {
            residual_bottoms.push_back(index);
        }
    }
    for (std::size_t index = 0; index < top_fragments.size(); ++index) {
        if (!covered_flags[bottom_fragments.size() + index]) {
            residual_tops.push_back(index);
        }
    }
    const auto order_position = [&](std::size_t frame) {
        for (std::size_t index = 0; index < frame_order.size(); ++index) {
            if (frame_order[index] == static_cast<int>(frame)) {
                return static_cast<int>(index);
            }
        }
        return -1;
    };
    struct PairCandidate {
        std::size_t bottom_index{0};
        std::size_t top_index{0};
        RowCandidate row;
        double score{0.0};
        double barline_score{0.0};
        double layout_score{0.0};
        double frame_order_score{0.0};
        double quality_score{0.0};
        double ui_penalty{0.0};
    };
    std::vector<PairCandidate> pair_candidates;
    int candidate_edges = 0;
    constexpr int kMaxGraphDistance = 2;   // overlap graph 路径长度（结构距离，非帧号差）
    constexpr double kMinCandidateScore = 0.32;
    for (std::size_t bottom_slot = 0; bottom_slot < residual_bottoms.size(); ++bottom_slot) {
        const std::size_t bottom_index = residual_bottoms[bottom_slot];
        const RowRef& bottom = bottom_fragments[bottom_index];
        const SystemBand& bottom_band = frames[bottom.frame].bands[bottom.band];
        if (bottom_band.tab_lines >= complete_tab_lines) {
            continue;
        }
        const int bottom_position = order_position(bottom.frame);
        for (std::size_t top_slot = 0; top_slot < residual_tops.size(); ++top_slot) {
            const std::size_t top_index = residual_tops[top_slot];
            const RowRef& top = top_fragments[top_index];
            const SystemBand& top_band = frames[top.frame].bands[top.band];
            if (top.frame == bottom.frame || top_band.staff_lines >= 4) {
                continue;
            }
            // 方向 + overlap graph 路径长度约束（替代固定帧号窗口/相邻帧台阶分）。
            if (bottom_position < 0) {
                continue;
            }
            const int top_position = order_position(top.frame);
            if (top_position <= bottom_position) {
                continue;
            }
            const int graph_distance =
                (bottom.frame < graph_dist.size() && top.frame < graph_dist.size())
                    ? graph_dist[bottom.frame][top.frame]
                    : (1 << 20);
            if (graph_distance < 1 || graph_distance > kMaxGraphDistance) {
                continue;
            }
            const double frame_order_score = 1.0 / static_cast<double>(graph_distance);
            const FragmentInfo& bottom_info = bottom_infos[bottom_index];
            const FragmentInfo& top_info = top_infos[top_index];
            if (bottom_info.ui_ratio > 0.5 || top_info.ui_ratio > 0.5) {
                continue;
            }
            ensure_gray(bottom.frame);
            ensure_gray(top.frame);
            std::optional<RowCandidate> merged = plan_partial_merge(
                frames, images, grays, bottom.frame, bottom.band, top.frame, top.band, prior);
            if (!merged) {
                continue;
            }
            ++candidate_edges;
            PairCandidate candidate;
            candidate.bottom_index = bottom_index;
            candidate.top_index = top_index;
            candidate.barline_score = merged->confidence;
            candidate.layout_score = 1.0;   // plan_partial_merge 已校验线数/弦距/行高
            candidate.frame_order_score = frame_order_score;
            candidate.quality_score = std::min(bottom_info.quality, top_info.quality);
            candidate.ui_penalty = 0.5 * (bottom_info.ui_ratio + top_info.ui_ratio);
            const double number_evidence =
                std::min(1.0, static_cast<double>(bottom_info.number_ink) / 200.0);
            const double barline_score = barline_x_match_score(bottom_info.barline_xs,
                                                               top_info.barline_xs);
            candidate.barline_score =
                std::clamp(0.5 * merged->confidence + 0.5 * barline_score, 0.0, 1.0);
            candidate.score = 0.35 * candidate.barline_score +
                              0.20 * candidate.frame_order_score +
                              0.20 * candidate.quality_score +
                              0.15 * candidate.layout_score +
                              0.10 * number_evidence -
                              0.20 * candidate.ui_penalty;
            candidate.row = std::move(*merged);
            if (candidate.score >= kMinCandidateScore) {
                pair_candidates.push_back(std::move(candidate));
            }
        }
    }

    // ---- Phase 5/6：结构打分 + Hungarian 最大权分配（不贪心，允许 unmatched）----
    std::vector<int> residual_bottom_slot(bottom_fragments.size(), -1);
    std::vector<int> residual_top_slot(top_fragments.size(), -1);
    for (std::size_t slot = 0; slot < residual_bottoms.size(); ++slot) {
        residual_bottom_slot[residual_bottoms[slot]] = static_cast<int>(slot);
    }
    for (std::size_t slot = 0; slot < residual_tops.size(); ++slot) {
        residual_top_slot[residual_tops[slot]] = static_cast<int>(slot);
    }
    std::vector<std::vector<double>> weight(
        residual_bottoms.size(), std::vector<double>(residual_tops.size(), 0.0));
    std::vector<std::vector<int>> candidate_at(
        residual_bottoms.size(), std::vector<int>(residual_tops.size(), -1));
    for (std::size_t index = 0; index < pair_candidates.size(); ++index) {
        const int bottom_slot = residual_bottom_slot[pair_candidates[index].bottom_index];
        const int top_slot = residual_top_slot[pair_candidates[index].top_index];
        if (bottom_slot < 0 || top_slot < 0) {
            continue;
        }
        if (pair_candidates[index].score > weight[static_cast<std::size_t>(bottom_slot)]
                                              [static_cast<std::size_t>(top_slot)]) {
            weight[static_cast<std::size_t>(bottom_slot)][static_cast<std::size_t>(top_slot)] =
                pair_candidates[index].score;
            candidate_at[static_cast<std::size_t>(bottom_slot)]
                        [static_cast<std::size_t>(top_slot)] = static_cast<int>(index);
        }
    }
    const std::vector<int> assignment = hungarian_max_assignment(weight);
    std::vector<bool> used(bottom_fragments.size() + top_fragments.size(), false);
    std::vector<RowCandidate> merged_rows;
    std::vector<std::string> merged_warnings;
    int matched_pairs = 0;
    int synthesis_duplicates = 0;
    for (std::size_t bottom_slot = 0; bottom_slot < assignment.size(); ++bottom_slot) {
        const int top_slot = assignment[bottom_slot];
        if (top_slot < 0) {
            continue;
        }
        const int candidate_index = candidate_at[bottom_slot][static_cast<std::size_t>(top_slot)];
        if (candidate_index < 0) {
            continue;
        }
        const PairCandidate& candidate = pair_candidates[static_cast<std::size_t>(candidate_index)];
        RowCandidate& merged = pair_candidates[static_cast<std::size_t>(candidate_index)].row;
        // ---- Phase 7：合成验证（线数/号行已由 plan 校验；再与权威完整行去重）----
        if (synthetic_duplicates_complete(merged, authoritative_complete, frames)) {
            ++synthesis_duplicates;
            assembly_decisions.push_back(
                {{"decision", "duplicate"},
                 {"fragment", {{"frame", static_cast<int>(merged.frame)},
                               {"band", static_cast<int>(merged.band)},
                               {"observation_id", observation_id_of(merged.frame, merged.band)}}},
                 {"partner", {{"frame", static_cast<int>(merged.lower_frame)},
                              {"band", static_cast<int>(merged.lower_band)},
                              {"observation_id",
                               observation_id_of(merged.lower_frame, merged.lower_band)}}},
                 {"evidence", {{"reason", "synthetic row duplicates authoritative complete"}}}});
            record_covered(residual_bottoms[bottom_slot],
                           bottom_fragments[residual_bottoms[bottom_slot]],
                           RowRef{merged.lower_frame, merged.lower_band});
            record_covered(residual_tops[static_cast<std::size_t>(top_slot)],
                           top_fragments[residual_tops[static_cast<std::size_t>(top_slot)]],
                           RowRef{merged.frame, merged.band});
            used[residual_bottoms[bottom_slot]] = true;
            used[bottom_fragments.size() + residual_tops[static_cast<std::size_t>(top_slot)]] =
                true;
            continue;
        }
        ++matched_pairs;
        used[residual_bottoms[bottom_slot]] = true;
        used[bottom_fragments.size() + residual_tops[static_cast<std::size_t>(top_slot)]] = true;
        assembly_decisions.push_back(
            {{"decision", "merged"},
             {"fragment_a", {{"frame", static_cast<int>(merged.frame)},
                             {"band", static_cast<int>(merged.band)},
                             {"observation_id", observation_id_of(merged.frame, merged.band)}}},
             {"fragment_b", {{"frame", static_cast<int>(merged.lower_frame)},
                             {"band", static_cast<int>(merged.lower_band)},
                             {"observation_id",
                              observation_id_of(merged.lower_frame, merged.lower_band)}}},
             {"seam", {{"kind", "upper_frame_bottom"},
                        {"upper_row0", merged.upper_y0},
                        {"lower_end", merged.lower_end},
                        {"shift", merged.lower_shift}}},
             {"score", {{"total", candidate.score},
                         {"barline", candidate.barline_score},
                         {"frame_order", candidate.frame_order_score},
                         {"quality", candidate.quality_score},
                         {"layout", candidate.layout_score},
                         {"ui_penalty", candidate.ui_penalty}}},
             {"confidence", merged.confidence}});
        merged_warnings.push_back(
            "row mode: merged partial row frame " + std::to_string(merged.frame) + " band " +
            std::to_string(merged.band) + " [row " + std::to_string(merged.upper_y0) + "," +
            std::to_string(images[merged.frame].height) + ") + frame " +
            std::to_string(merged.lower_frame) + " band " + std::to_string(merged.lower_band) +
            " [1," + std::to_string(merged.lower_end) + "); staff lines 1-5, TAB strings 1-" +
            std::to_string(prior.tab_lines) + ", seam at upper frame bottom, shift=" +
            std::to_string(merged.lower_shift) + ", confidence=" +
            std::to_string(merged.confidence) + ", score=" + std::to_string(candidate.score) +
            " (barline=" + std::to_string(candidate.barline_score) +
            ", frame_order=" + std::to_string(candidate.frame_order_score) +
            ", quality=" + std::to_string(candidate.quality_score) + ")");
        merged_rows.push_back(std::move(merged));
    }
    // 未被分配/未参与的 residual partial：保持 unmerged（不硬拼）。
    for (const std::size_t bottom_index : residual_bottoms) {
        if (used[bottom_index]) {
            continue;
        }
        record_unmerged(bottom_index, bottom_fragments[bottom_index],
                        "no complete row with matching content; and no complementary TAB half "
                        "passed structural thresholds (frame-order/local window/barline/layout/"
                        "quality)");
    }
    for (const std::size_t top_index : residual_tops) {
        const std::size_t partial_index = bottom_fragments.size() + top_index;
        if (used[partial_index]) {
            continue;
        }
        record_unmerged(partial_index, top_fragments[top_index],
                        "no complete row with matching content; and no complementary staff half "
                        "passed structural thresholds (frame-order/local window/barline/layout/"
                        "quality)");
    }
    for (const std::string& message : merged_warnings) {
        PurifyWarning warning;
        warning.code = "row_partial_merged";
        warning.message = message;
        warning.where = std::nullopt;
        out.warnings.push_back(std::move(warning));
    }
    for (PurifyWarning& warning : partial_warnings) {
        out.warnings.push_back(std::move(warning));
    }
    // 汇总给 assembly report 用。
    const int residual_total = static_cast<int>(residual_bottoms.size() + residual_tops.size());
    const int assembly_candidate_edges = candidate_edges;
    const int assembly_matched = matched_pairs;
    const int assembly_duplicates = synthesis_duplicates;
    if (complete_rows.empty() && merged_rows.empty()) {
        PurifyWarning warning;
        warning.code = "row_mode_fallback";
        warning.message =
            "row mode: no complete rows detected; falling back to ordered system stitching";
        warning.where = std::nullopt;
        out.warnings.push_back(std::move(warning));
        return stitch_systems_ordered(images, masks, options);
    }

    // 3) 完整行 + 合并行一起做内容去重。
    std::vector<RowCandidate> candidates;
    candidates.reserve(complete_rows.size() + merged_rows.size());
    for (const RowRef& ref : complete_rows) {
        RowCandidate candidate;
        candidate.frame = ref.frame;
        candidate.band = ref.band;
        candidates.push_back(std::move(candidate));
    }
    for (RowCandidate& merged : merged_rows) {
        candidates.push_back(std::move(merged));
    }
    std::vector<std::pair<RowRef, RowRef>> duplicate_pairs;
    std::vector<double> duplicate_nccs;
    const std::vector<RowCandidate> rows = dedupe_rows(
        frames, candidates, out.warnings, nullptr, &duplicate_pairs, &duplicate_nccs,
        prior.staff_spacing);
    // 输出行是否有号行：单帧行用号行条墨迹率（FragmentInfo.number_ink），
    // 合并行用样本顶部 1/4 条带的墨迹率；不再用“任意一个墨点”判定。
    // 输出行序按内容帧序（frame_order 是内容驱动顺序，与输入文件名顺序无关）：
    // 先帧序位置，再 band；合并行取两帧较小位置。行序不依赖输入顺序。
    std::vector<const RowCandidate*> ordered_rows;
    ordered_rows.reserve(rows.size());
    for (const RowCandidate& row : rows) {
        ordered_rows.push_back(&row);
    }
    const auto row_frame_position = [&](const RowCandidate& row) {
        int position = order_position(row.frame);
        if (row.merged) {
            const int lower_position = order_position(row.lower_frame);
            if (position < 0) {
                position = lower_position;
            } else if (lower_position >= 0) {
                position = std::min(position, lower_position);
            }
        }
        return position;
    };
    std::sort(ordered_rows.begin(), ordered_rows.end(),
              [&](const RowCandidate* left, const RowCandidate* right) {
                  const int left_position = row_frame_position(*left);
                  const int right_position = row_frame_position(*right);
                  if (left_position != right_position) {
                      return left_position < right_position;
                  }
                  if (left->band != right->band) {
                      return left->band < right->band;
                  }
                  return left->frame < right->frame;
              });
    const auto output_row_has_number = [&](const RowCandidate& row) {
        if (row.merged) {
            return merged_row_has_number_strip(row.sample, row.meta.y1, row.meta.top_ink);
        }
        for (const FragmentInfo& info : complete_fragments) {
            if (info.frame != row.frame || info.band != row.band) {
                continue;
            }
            const SystemBand& band = frames[row.frame].bands[row.band];
            const int strip_rows = band.first_line_centers.empty()
                                       ? 0
                                       : std::max(0, band.first_line_centers.front() - band.y0);
            return number_row_strip_ink_present(frames[row.frame].samples[row.band],
                                                strip_rows, info.number_ink);
        }
        return false;
    };
    for (std::size_t index = 0; index < duplicate_pairs.size(); ++index) {
        const RowRef& dropped = duplicate_pairs[index].first;
        const RowRef& kept = duplicate_pairs[index].second;
        assembly_decisions.push_back(
            {{"decision", "duplicate"},
             {"fragment", {{"frame", static_cast<int>(dropped.frame)},
                           {"band", static_cast<int>(dropped.band)},
                           {"observation_id", observation_id_of(dropped.frame, dropped.band)}}},
             {"partner", {{"frame", static_cast<int>(kept.frame)},
                          {"band", static_cast<int>(kept.band)},
                          {"observation_id", observation_id_of(kept.frame, kept.band)}}},
             {"evidence",
              {{"content_ncc", index < duplicate_nccs.size() ? duplicate_nccs[index] : -1.0}}}});
    }
    {
        std::string provenance;
        std::string no_number;
        for (const RowCandidate* row_ptr : ordered_rows) {
            const RowCandidate& row = *row_ptr;
            std::string entry;
            if (row.merged) {
                entry = "f" + std::to_string(row.frame) + "b" + std::to_string(row.band) +
                        "+f" + std::to_string(row.lower_frame) + "b" +
                        std::to_string(row.lower_band) + "(merged)";
            } else {
                entry = "f" + std::to_string(row.frame) + "b" + std::to_string(row.band);
            }
            if (!provenance.empty()) {
                provenance += ",";
            }
            provenance += entry;
            const bool has_number_row = output_row_has_number(row);
            if (!has_number_row) {
                if (!no_number.empty()) {
                    no_number += ",";
                }
                no_number += entry;
            }
        }
        std::string unmerged_list;
        for (std::size_t index = 0; index < unmerged_reasons.size(); ++index) {
            if (unmerged_reasons[index].empty()) {
                continue;
            }
            const bool is_bottom = index < bottom_fragments.size();
            const RowRef& ref = is_bottom
                                    ? bottom_fragments[index]
                                    : top_fragments[index - bottom_fragments.size()];
            if (!unmerged_list.empty()) {
                unmerged_list += ",";
            }
            unmerged_list += "f" + std::to_string(ref.frame) + "b" + std::to_string(ref.band);
        }
        PurifyWarning report;
        report.code = "row_assembly_report";
        report.message =
            "row mode assembly: " + std::to_string(images.size()) + " frames, " +
            std::to_string(complete_rows.size()) + " complete observation(s), " +
            std::to_string(authoritative_count) + " authoritative, " +
            std::to_string(partial_total) + " partial(s) -> covered " +
            std::to_string(covered_count) + ", pairing pool " + std::to_string(residual_total) +
            ", candidate edges " + std::to_string(assembly_candidate_edges) +
            ", hungarian matched " + std::to_string(assembly_matched) +
            ", synthesis duplicates " + std::to_string(assembly_duplicates) +
            ", merged " + std::to_string(merged_rows.size()) + ", unmerged " +
            std::to_string(unmerged_count) + "; unique rows " + std::to_string(rows.size()) +
            "; sources=" + provenance +
            (no_number.empty() ? "" : "; no-number-row=" + no_number) +
            (unmerged_list.empty() ? "" : "; unmerged=" + unmerged_list);
        report.where = std::nullopt;
        out.warnings.push_back(std::move(report));
    }


    // 4) 打包成页：行间留 kBandGapPx，页高受 max_side_px 限制。
    StitchedPage page;
    page.image.width = page_width;
    page.image.channels = 3;
    const auto flush_page = [&]() {
        if (page.image.height <= 0) {
            return;
        }
        if (page.mask.height != page.image.height) {
            page.mask = make_mask(page_width, page.image.height);
        }
        out.pages.push_back(std::move(page));
        page = StitchedPage{};
        page.image.width = page_width;
        page.image.channels = 3;
    };
    const auto append_band_image = [&](const common::Image& band_image, const Mask& band_mask,
                                       int source_frame, int secondary_source_frame,
                                       const std::vector<MergePart>& merged_from,
                                       double confidence) {
        const int band_height = band_image.height;
        if (band_height <= 0) {
            return;
        }
        if (page.image.height > 0 &&
            page.image.height + kBandGapPx + band_height > max_stitch_height) {
            flush_page();
        }
        const bool first_on_page = page.image.height == 0;
        const int gap = first_on_page ? 0 : kBandGapPx;
        const int old_height = page.image.height;
        const int new_height = old_height + gap + band_height;
        common::Image merged;
        merged.width = page_width;
        merged.height = new_height;
        merged.channels = 3;
        merged.pixels.assign(merged.byte_size(), 255);
        for (int y = 0; y < old_height; ++y) {
            std::copy(page.image.row(y), page.image.row(y) + page_width * 3, merged.row(y));
        }
        for (int y = 0; y < band_height; ++y) {
            std::copy(band_image.row(y), band_image.row(y) + page_width * 3,
                      merged.row(old_height + gap + y));
        }
        Mask merged_mask = make_mask(page_width, new_height);
        for (int y = 0; y < old_height && y < page.mask.height; ++y) {
            std::copy(page.mask.bits.data() + page.mask.index(0, y),
                      page.mask.bits.data() + page.mask.index(0, y) + page_width,
                      merged_mask.bits.data() + merged_mask.index(0, y));
        }
        for (int y = 0; y < band_height && y < band_mask.height; ++y) {
            std::copy(band_mask.bits.data() + band_mask.index(0, y),
                      band_mask.bits.data() + band_mask.index(0, y) + page_width,
                      merged_mask.bits.data() + merged_mask.index(0, old_height + gap + y));
        }
        page.image = std::move(merged);
        page.mask = std::move(merged_mask);
        if (page.sources.empty() || page.sources.back() != source_frame) {
            page.sources.push_back(source_frame);
        }
        if (secondary_source_frame >= 0 && secondary_source_frame != source_frame &&
            (page.sources.empty() || page.sources.back() != secondary_source_frame)) {
            page.sources.push_back(secondary_source_frame);
        }
        if (!merged_from.empty()) {
            SystemOrigin origin;
            origin.band = common::Rect{0, old_height + gap, page_width, band_height};
            origin.merged_from = merged_from;
            origin.merge_confidence = confidence;
            page.system_origins.push_back(std::move(origin));
        }
    };

    for (const RowCandidate* row_ptr : ordered_rows) {
        const RowCandidate& row = *row_ptr;
        if (!row.merged) {
            const FrameBands& frame = frames[row.frame];
            const SystemBand& band = frame.bands[row.band];
            const common::Image& source_image = images[row.frame];
            const int source_height = source_image.height;
            const int extra_top = band_extra_top(source_height);
            const int extra_bottom = band_extra_bottom(source_height);
            int out_y0 = std::max(0, band.y0 - extra_top);
            int out_y1 = std::min(source_height, band.y1 + extra_bottom);
            if (row.band > 0) {
                out_y0 = std::max(out_y0, frame.bands[row.band - 1].y1);
            }
            if (row.band + 1 < frame.bands.size()) {
                out_y1 = std::min(out_y1, frame.bands[row.band + 1].y0);
            }
            if (out_y1 <= out_y0) {
                out_y0 = band.y0;
                out_y1 = band.y1;
            }
            SystemBand crop_band;
            crop_band.y0 = out_y0;
            crop_band.y1 = out_y1;
            common::Image band_image = crop_band_image(source_image, crop_band, page_width);
            Mask band_mask =
                row.frame < masks.size()
                    ? crop_band_mask(masks[row.frame], crop_band, page_width)
                    : make_mask(page_width, band_image.height);
            append_band_image(band_image, band_mask, static_cast<int>(row.frame), -1, {}, 1.0);
            continue;
        }
        // 合并行：上帧 [upper_y0, 上帧高) + 下帧 [0, lower_end)，两帧之间可能留白。
        const common::Image& upper_image = images[row.frame];
        const common::Image& lower_image = images[row.lower_frame];
        const int merged_height = row.meta.y1;
        common::Image band_image;
        band_image.width = page_width;
        band_image.height = merged_height;
        band_image.channels = 3;
        band_image.pixels.assign(band_image.byte_size(), 255);
        const Mask empty_mask;
        const Mask& upper_mask = row.frame < masks.size() ? masks[row.frame] : empty_mask;
        const Mask& lower_mask =
            row.lower_frame < masks.size() ? masks[row.lower_frame] : empty_mask;
        Mask band_mask = make_mask(page_width, merged_height);
        for (int offset = 0; offset < merged_height; ++offset) {
            const int coordinate = row.upper_y0 + offset;
            const common::Image* source_image = nullptr;
            const Mask* source_mask = nullptr;
            int source_row = 0;
            if (coordinate >= 0 && coordinate < upper_image.height) {
                source_image = &upper_image;
                source_mask = &upper_mask;
                source_row = coordinate;
            } else {
                const int lower_row = coordinate - row.lower_shift;
                if (lower_row >= 0 && lower_row < lower_image.height) {
                    source_image = &lower_image;
                    source_mask = &lower_mask;
                    source_row = lower_row;
                }
            }
            if (source_image == nullptr) {
                continue;
            }
            const int copy_width = std::min(page_width, source_image->width);
            std::copy(source_image->row(source_row),
                      source_image->row(source_row) +
                          static_cast<std::size_t>(copy_width) * source_image->channels,
                      band_image.row(offset));
            if (!source_mask->empty() && source_mask->width == page_width &&
                source_row < source_mask->height) {
                std::copy(source_mask->bits.data() + source_mask->index(0, source_row),
                          source_mask->bits.data() + source_mask->index(0, source_row) +
                              copy_width,
                          band_mask.bits.data() + band_mask.index(0, offset));
            }
        }
        append_band_image(band_image, band_mask, static_cast<int>(row.frame),
                          static_cast<int>(row.lower_frame), row.merged_from, row.confidence);
    }
    flush_page();
    if (row_count != nullptr) {
        *row_count = static_cast<int>(rows.size());
    }
    const OrderedInputCheck order_check =
        check_input_order(images, effective_min_overlap(options.min_overlap));
    PurifyWarning summary;
    summary.code = "row_mode_packed";
    summary.message = "row mode: " + std::to_string(images.size()) + " frames -> " +
                      std::to_string(complete_rows.size()) + " complete rows + " +
                      std::to_string(merged_rows.size()) + " merged partial rows + " +
                      std::to_string(covered_count) + " covered partials (" +
                      std::to_string(partial_total) + " partials, " +
                      std::to_string(unmerged_count) + " unmerged, " +
                      std::to_string(candidates.size() - rows.size()) +
                      " duplicates) -> " + std::to_string(rows.size()) + " unique rows on " +
                      std::to_string(out.pages.size()) + " page(s); input order check=" +
                      std::to_string(order_check.matched) +
                      "/" + std::to_string(order_check.pairs);
    summary.where = std::nullopt;
    out.warnings.push_back(std::move(summary));
    if (out.pages.empty()) {
        PurifyWarning warning;
        warning.code = "system_stitch_failed";
        warning.message = "row mode: system stitching produced no page";
        warning.where = std::nullopt;
        out.warnings.push_back(std::move(warning));
    }

    // ---- M1 assembly：output_rows + metrics + 顶层 JSON（只读诊断，不改输出）----
    common::Json assembly_output_rows = common::Json::array();
    int rows_without_number = 0;
    for (std::size_t index = 0; index < ordered_rows.size(); ++index) {
        const RowCandidate& row = *ordered_rows[index];
        common::Json entry;
        entry["index"] = static_cast<int>(index);
        entry["kind"] = row.merged ? "merged" : "complete";
        common::Json sources = common::Json::array();
        if (row.merged) {
            entry["row_key"] = "f" + std::to_string(row.frame) + "b" +
                               std::to_string(row.band) + "+f" +
                               std::to_string(row.lower_frame) + "b" +
                               std::to_string(row.lower_band);
            sources.push_back({{"frame", static_cast<int>(row.frame)},
                               {"band", static_cast<int>(row.band)},
                               {"part", "staff_partial"},
                               {"observation_id", observation_id_of(row.frame, row.band)}});
            sources.push_back({{"frame", static_cast<int>(row.lower_frame)},
                               {"band", static_cast<int>(row.lower_band)},
                               {"part", "tab_partial"},
                               {"observation_id",
                                observation_id_of(row.lower_frame, row.lower_band)}});
        } else {
            entry["row_key"] = "f" + std::to_string(row.frame) + "b" +
                               std::to_string(row.band);
            sources.push_back({{"frame", static_cast<int>(row.frame)},
                               {"band", static_cast<int>(row.band)},
                               {"part", "complete"},
                               {"observation_id", observation_id_of(row.frame, row.band)}});
        }
        entry["sources"] = std::move(sources);
        entry["merged"] = row.merged;
        entry["confidence"] = row.confidence;
        const bool has_number_row = output_row_has_number(row);
        entry["no_number_row"] = !has_number_row;
        rows_without_number += has_number_row ? 0 : 1;
        assembly_output_rows.push_back(std::move(entry));
    }
    common::Json assembly_metrics;
    assembly_metrics["frames"] = static_cast<int>(images.size());
    assembly_metrics["fragments"] = static_cast<int>(assembly_fragments.size());
    assembly_metrics["complete_observations"] = static_cast<int>(complete_rows.size());
    assembly_metrics["authoritative_rows"] = static_cast<int>(authoritative_count);
    assembly_metrics["partials"] = static_cast<int>(partial_total);
    assembly_metrics["covered"] = covered_count;
    assembly_metrics["merged"] = static_cast<int>(merged_rows.size());
    assembly_metrics["unmerged"] = unmerged_count;
    assembly_metrics["candidate_edges"] = assembly_candidate_edges;
    assembly_metrics["hungarian_matched"] = assembly_matched;
    assembly_metrics["synthesis_duplicates"] = assembly_duplicates;
    assembly_metrics["duplicates_dropped"] = static_cast<int>(duplicate_pairs.size());
    assembly_metrics["unique_rows"] = static_cast<int>(rows.size());
    assembly_metrics["output_pages"] = static_cast<int>(out.pages.size());
    assembly_metrics["rows_without_number"] = rows_without_number;
    common::Json assembly;
    assembly["schema_version"] = 1;
    assembly["layer"] = "purify_stitch_assembly";
    assembly["domain"] = "video_row";
    assembly["declared"] = {{"staff_lines", kRowCompleteStaffLines},
                            {"tab_strings", complete_tab_lines},
                            {"source", "layout_prior"}};
    assembly["fragments"] = std::move(assembly_fragments);
    assembly["authoritative_rows"] = std::move(assembly_authoritative);
    assembly["decisions"] = std::move(assembly_decisions);
    assembly["output_rows"] = std::move(assembly_output_rows);
    assembly["metrics"] = std::move(assembly_metrics);
    out.assembly_json = common::write_json_string(assembly);
    out.assembly_json = common::write_json_string(assembly);
    return out;
}

// 相邻帧“画面重叠”得分（与 order.cpp 的 order_score 同口径，但先做行投影粗搜）：
// 1) 行墨迹投影做 1D 互相关，取几个候选重叠行数；
// 2) 每个候选用列抽样（保留原始行分辨率）算 2D NCC，取最大。
// 直接对行数做 2D 全搜索太贵；行投影能把候选缩到几个，且不受“按宽高等比缩放会抹平
// 谱线/音符”的影响。视频截图按捕获顺序相邻时内容连续 → 分高；乱序/反向 → 分低。
// 该判据不依赖 V 系统带检测是否成功（帧顶切在 TAB 的截图 V 带会错配）。
}  // namespace aiaomr::purify::detail
