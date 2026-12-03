#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "row_model.hpp"

namespace aiaomr::purify::detail {
namespace {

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
} // namespace

// 行去重：任意两行的行结构一致 + 内容 NCC + 号行 NCC 时并成一组，每组保留一版；
// 同一帧的两行不可能同内容，所以一组里不能出现同一帧的两行（含合并行的两帧）。
// 返回按 (帧, 带) 升序的代表行。
std::vector<RowCandidate>
dedupe_rows(const std::vector<FrameBands>& frames, const std::vector<RowCandidate>& rows,
            std::vector<PurifyWarning>& warnings, std::vector<std::vector<RowRef>>* groups_out,
            std::vector<std::pair<RowRef, RowRef>>* duplicate_pairs_out,
            std::vector<double>* duplicate_ncc_out, double staff_spacing) {
    std::vector<std::size_t> parent(rows.size());
    std::vector<std::vector<std::size_t>> group_frames(rows.size());
    for (std::size_t index = 0; index < parent.size(); ++index) {
        parent[index] = index;
        candidate_frames(rows[index], group_frames[index]);
    }
    std::vector<double> best_content(rows.size(), -1.0);
    // 行结构兼容要求 staff 线数相等、TAB 弦数差 ≤1；先按 (staff_lines, tab_lines) 分桶，
    // 只比较相邻 TAB 桶，避免对明显不兼容的 pair 也跑 NCC。
    std::map<std::pair<int, int>, std::vector<std::size_t>> buckets;
    for (std::size_t index = 0; index < rows.size(); ++index) {
        const SystemBand& band = candidate_band(rows[index], frames);
        buckets[std::make_pair(band.staff_lines, band.tab_lines)].push_back(index);
    }
    for (std::size_t first = 0; first < rows.size(); ++first) {
        const SystemBand& band_first = candidate_band(rows[first], frames);
        for (int tab_delta = -1; tab_delta <= 1; ++tab_delta) {
            std::map<std::pair<int, int>, std::vector<std::size_t>>::const_iterator bucket =
                buckets.find(std::make_pair(band_first.staff_lines,
                                            band_first.tab_lines + tab_delta));
            if (bucket == buckets.end()) {
                continue;
            }
            for (const std::size_t second : bucket->second) {
                if (second <= first) {
                    continue;
                }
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
            const bool a_has_number = a.merged || number_row_not_clipped(band_a, staff_spacing);
            const bool b_has_number = b.merged || number_row_not_clipped(band_b, staff_spacing);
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
                              std::to_string(rows[representative].band) +
                              " (content_ncc=" + std::to_string(best_content[member]) +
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
} // namespace aiaomr::purify::detail
