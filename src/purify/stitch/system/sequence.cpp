#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/purify/api.hpp"
#include "../system_internal.hpp"

namespace aiaomr::purify::detail {
namespace {

// 把一帧的系统带按顺序追加到输出序列。
void append_frame_bands(std::vector<BandRef>* sequence, const std::vector<FrameBands>& frames,
                        std::size_t frame, std::size_t first_band) {
    for (std::size_t band_index = first_band; band_index < frames[frame].bands.size();
         ++band_index) {
        sequence->push_back(BandRef{});
        sequence->back().frame = frame;
        sequence->back().band = band_index;
        sequence->back().page_group = frame;
    }
}

// 相邻帧系统带对不上（overlap==0）时的告警，以及 detect_systems 下的 P2.5 跨帧合并尝试。
FrameMerge plan_frame_bridge(OrderedStitchContext& ctx, std::size_t frame_index,
                             std::vector<BandRef>* sequence) {
    PurifyWarning warning;
    warning.code = "stitched_without_overlap";
    warning.message = "system bands: no overlap between frame " + std::to_string(frame_index - 1) +
                      " and " + std::to_string(frame_index) + "; concatenated in input order";
    warning.where = std::nullopt;
    ctx.out.warnings.push_back(std::move(warning));
    FrameMerge merge;
    // P2.5：系统带对不上但帧缝可能切在同一系统中间，尝试跨帧补齐缺失带。
    if (!ctx.options.detect_systems) {
        return merge;
    }
    merge = plan_frame_merge(ctx.images, ctx.frames, frame_index - 1, frame_index);
    if (merge.merged) {
        for (auto ref = sequence->rbegin(); ref != sequence->rend(); ++ref) {
            if (ref->frame != frame_index - 1 ||
                ref->band + 1 != ctx.frames[frame_index - 1].bands.size()) {
                continue;
            }
            ref->clamp_y1 = merge.clamp_upper_y1;
            break;
        }
        PurifyWarning merged_warning;
        merged_warning.code = "system_merged_across_frames";
        merged_warning.message =
            "system bands: frame " + std::to_string(frame_index - 1) + " missing strip [" +
            std::to_string(merge.prefix_y0) + "," + std::to_string(merge.prefix_y1) + ") + frame " +
            std::to_string(frame_index) + " first band from row " + std::to_string(merge.skip) +
            " merged across frame seam (overlap=" + std::to_string(merge.overlap_rows) +
            ", residual=" + std::to_string(merge.line_residual) +
            "px, deg=" + std::to_string(merge.deg) + ", ncc=" + std::to_string(merge.pixel_ncc) +
            ", confidence=" + std::to_string(merge.confidence) + ")";
        merged_warning.where = std::nullopt;
        ctx.out.warnings.push_back(std::move(merged_warning));
    } else if (merge.candidate) {
        PurifyWarning uncertain;
        uncertain.code = "system_merge_uncertain";
        uncertain.message = "system bands: frame " + std::to_string(frame_index - 1) + "/" +
                            std::to_string(frame_index) +
                            " seam may cut a system but merge was not applied (" + merge.reason +
                            "); kept separate bands";
        uncertain.where = std::nullopt;
        ctx.out.warnings.push_back(std::move(uncertain));
    }
    return merge;
}

// 相邻帧重叠带的版本取舍：下一帧更完整时替换，并产出重复带告警 / 号行补回证据。
void replace_duplicate_bands(OrderedStitchContext& ctx, std::size_t frame_index, int overlap,
                             std::vector<BandRef>* sequence) {
    const std::size_t overlap_count = static_cast<std::size_t>(overlap);
    const std::size_t previous_bands = ctx.frames[frame_index - 1].bands.size();
    for (std::size_t pair = 0; pair < overlap_count; ++pair) {
        const std::size_t upper_band = previous_bands - overlap_count + pair;
        for (auto ref = sequence->rbegin(); ref != sequence->rend(); ++ref) {
            if (ref->frame != frame_index - 1 || ref->band != upper_band) {
                continue;
            }
            const SystemBand& upper_band_data = ctx.frames[frame_index - 1].bands[upper_band];
            const SystemBand& lower_band_data = ctx.frames[frame_index].bands[pair];
            const bool lower_preferred = lower_band_preferred(upper_band_data, lower_band_data);
            if (lower_preferred) {
                ref->frame = frame_index;
                ref->band = pair;
                // 版本被替换后，之前挂的跨帧合并证据不再成立。
                ref->merge_frame = -1;
                ref->merge_confidence = 0.0;
                ref->merged_from.clear();
            }
            if (ctx.options.detect_systems) {
                PurifyWarning duplicate;
                duplicate.code = "system_duplicate_dropped";
                duplicate.message =
                    "system bands: frame " + std::to_string(frame_index - 1) + " band " +
                    std::to_string(upper_band) + " and frame " + std::to_string(frame_index) +
                    " band " + std::to_string(pair) + " are duplicates; kept frame " +
                    std::to_string(lower_preferred ? frame_index : frame_index - 1) + " band " +
                    std::to_string(lower_preferred ? pair : upper_band);
                duplicate.where = std::nullopt;
                ctx.out.warnings.push_back(std::move(duplicate));
            }
            // 下一帧的首带贴帧顶被切（y0 很小）而上一帧同一条带完整：把上一帧的
            // 小节号行补回（号被帧顶切掉会读成 0，用上帧补回）。
            // 只按线网格对齐后补：本帧 band 被裁掉的顶部由上一帧同一行区间填充，缝落在
            // 同一条系统上；两帧线网格对不上就不补（宁可不补号行，也不补出重复线）。
            if (ref->frame == frame_index && lower_band_data.y0 <= 4 && upper_band_data.y0 > 4 &&
                upper_band_data.y1 > upper_band_data.y0) {
                const double spacing = band_line_spacing(lower_band_data);
                const int drop_rows = std::max(0, lower_band_data.first_line - 6);
                const int strip_height =
                    std::min(drop_rows, std::max(8, static_cast<int>(std::lround(spacing * 3.0))));
                const std::optional<int> shift =
                    align_band_shift(ctx.images[frame_index - 1], ctx.images[frame_index],
                                     upper_band_data, lower_band_data);
                if (shift && strip_height >= 8) {
                    int strip_top = std::max(0, *shift);
                    int strip_bottom = std::min(upper_band_data.first_line, *shift + strip_height);
                    // 条内若有上一帧上一条系统的 TAB 尾巴（整行暗条），从它下面开始取，
                    // 别把别的小节的线带进来。
                    const GrayImage upper_gray = to_gray(ctx.images[frame_index - 1]);
                    for (int y = strip_top; y < strip_bottom && y < upper_gray.height; ++y) {
                        int dark = 0;
                        for (int x = 0; x < upper_gray.width; ++x) {
                            dark += upper_gray.at(x, y) < 200 ? 1 : 0;
                        }
                        if (static_cast<double>(dark) / upper_gray.width > 0.60) {
                            strip_top = y + 1;
                        }
                    }
                    if (strip_bottom - strip_top >= 8 &&
                        strip_bottom <= ctx.images[frame_index - 1].height) {
                        ref->prepend_frame = static_cast<int>(frame_index - 1);
                        ref->prepend_y0 = strip_top;
                        ref->prepend_y1 = strip_bottom;
                    }
                }
            }
            break;
        }
    }
}

// 把 P2.5 跨帧合并证据挂到本帧首带 ref 上（只在没有重叠带、且本帧确有新带时）。
void attach_merge_evidence(std::vector<BandRef>* sequence, std::size_t first_new_ref,
                           const FrameMerge& merge, std::size_t frame_index,
                           std::size_t overlap_count) {
    if (!merge.merged || overlap_count != 0 || sequence->size() <= first_new_ref) {
        return;
    }
    BandRef& ref = (*sequence)[first_new_ref];
    ref.merge_frame = merge.prefix_frame;
    ref.merge_prefix_y0 = merge.prefix_y0;
    ref.merge_prefix_y1 = merge.prefix_y1;
    ref.merge_skip = merge.skip;
    ref.merge_confidence = merge.confidence;
    ref.merged_from.push_back(MergePart{merge.prefix_frame, merge.prefix_y0, merge.prefix_y1});
    ref.merged_from.push_back(MergePart{static_cast<int>(frame_index), merge.skip, merge.lower_y1});
}

} // namespace

// 同一条系统在上下两帧的 y 偏移（upper_row = lower_row + shift）。
// 两帧各自检出的五线只是 5 根里的一部分、缺的还不一定是同一根，所以不能按数组下标
// 对减：先用“任意一根上帧线对上任意一根下帧线”的偏移做候选，再用交叠区灰度 NCC 消歧
// （错一根线距时号/音符整体错位，NCC 会明显低）。返回 nullopt=对不上，调用方不补号行。
std::optional<int> align_band_shift(const common::Image& upper_image,
                                    const common::Image& lower_image, const SystemBand& upper_band,
                                    const SystemBand& lower_band) {
    const std::vector<int>& upper_grid = upper_band.first_line_centers;
    const std::vector<int>& lower_grid = lower_band.first_line_centers;
    if (upper_grid.size() < 2 || lower_grid.size() < 2) {
        return std::nullopt;
    }
    const double spacing = band_line_spacing(lower_band);
    if (!(spacing > 0.0)) {
        return std::nullopt;
    }
    const int tol = std::max(2, static_cast<int>(std::lround(spacing * 0.20)));
    std::vector<int> candidates;
    candidates.reserve(upper_grid.size() * lower_grid.size());
    for (const int upper : upper_grid) {
        for (const int lower : lower_grid) {
            candidates.push_back(upper - lower);
        }
    }
    std::sort(candidates.begin(), candidates.end());
    candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
    const int width = std::min(upper_image.width, lower_image.width);
    const int lower_top = std::max(0, lower_grid.front() - static_cast<int>(std::lround(spacing)));
    const int lower_bottom = std::min(
        lower_image.height, lower_grid.back() + static_cast<int>(std::lround(3.0 * spacing)));
    const int rows = lower_bottom - lower_top;
    if (width < 8 || rows < 8) {
        return std::nullopt;
    }
    const GrayImage upper_gray = to_gray(upper_image);
    const GrayImage lower_gray = to_gray(lower_image);
    std::optional<int> best;
    double best_ncc = -1.0;
    for (const int shift : candidates) {
        if (shift <= 0) {
            continue;
        }
        int matches = 0;
        for (const int lower : lower_grid) {
            for (const int upper : upper_grid) {
                if (std::abs(lower + shift - upper) <= tol) {
                    ++matches;
                    break;
                }
            }
        }
        if (matches < 2) {
            continue;
        }
        const int upper_row = lower_top + shift;
        if (upper_row < 0 || upper_row + rows > upper_image.height) {
            continue;
        }
        const double ncc = region_ncc(upper_gray, upper_row, lower_gray, lower_top, width, rows);
        if (ncc > best_ncc + 1e-6) {
            best_ncc = ncc;
            best = shift;
        }
    }
    if (!best || best_ncc < 0.60) {
        return std::nullopt;
    }
    return best;
}

// 先把所有帧的系统带排成一条输出序列，再做重叠去重与选帧。
// 必须延迟输出：重叠带的完整版本可能在下一帧，要等两帧都检测完才能选；
// 序列里的条目在下一帧出现同内容版本且更完整时会被替换（内容只保留一份）。
std::vector<BandRef> build_band_sequence(OrderedStitchContext& ctx) {
    std::vector<BandRef> sequence;
    append_frame_bands(&sequence, ctx.frames, 0, 0);
    for (std::size_t frame_index = 1; frame_index < ctx.frames.size(); ++frame_index) {
        const int overlap =
            overlap_band_count(ctx.frames[frame_index - 1], ctx.frames[frame_index]);
        FrameMerge merge;
        if (overlap == 0) {
            merge = plan_frame_bridge(ctx, frame_index, &sequence);
        }
        replace_duplicate_bands(ctx, frame_index, overlap, &sequence);
        const std::size_t overlap_count = static_cast<std::size_t>(overlap);
        const std::size_t first_new_ref = sequence.size();
        append_frame_bands(&sequence, ctx.frames, frame_index, overlap_count);
        attach_merge_evidence(&sequence, first_new_ref, merge, frame_index, overlap_count);
    }
    return sequence;
}

// 旧路径的相邻带去重对“帧缝切半/跳帧”输入可能不足（帧缝切半/跳帧输入会留下重复行，
// 49 systems vs 42 unique）。在输出前对整个序列做一次行级内容去重：行结构一致 +
// 行内容 NCC + 号行 NCC，保留更完整的一份。本来就无重复的有序单元，
// 这一步不改变它们的序列 → 输出与基线逐字节一致。
std::vector<BandRef> dedupe_band_sequence(OrderedStitchContext& ctx,
                                          const std::vector<BandRef>& sequence) {
    const std::vector<FrameBands>& frames = ctx.frames;
    const bool debug_dedupe = std::getenv("AIAOMR_DEBUG_DEDUPE") != nullptr;
    const auto row_better = [&frames](const BandRef& candidate, const BandRef& kept) {
        const SystemBand& candidate_band = frames[candidate.frame].bands[candidate.band];
        const SystemBand& kept_band = frames[kept.frame].bands[kept.band];
        const int candidate_completeness = row_band_completeness(candidate_band);
        const int kept_completeness = row_band_completeness(kept_band);
        if (candidate_completeness != kept_completeness) {
            return candidate_completeness > kept_completeness;
        }
        const long candidate_ink = candidate_band.top_ink + candidate_band.bottom_ink;
        const long kept_ink = kept_band.top_ink + kept_band.bottom_ink;
        if (candidate_ink != kept_ink) {
            return candidate_ink > kept_ink;
        }
        // 同等完整度下优先号行没被帧边切的版本（band 顶离帧顶更远）。
        return candidate_band.y0 > kept_band.y0;
    };
    const auto drop_warning = [&ctx](const BandRef& dropped, const BandRef& kept, double content) {
        PurifyWarning warning;
        warning.code = "system_duplicate_dropped";
        warning.message = "system bands: frame " + std::to_string(dropped.frame) + " band " +
                          std::to_string(dropped.band) + " duplicate of frame " +
                          std::to_string(kept.frame) + " band " + std::to_string(kept.band) +
                          " (content_ncc=" + std::to_string(content) +
                          "); kept the more complete copy";
        warning.where = std::nullopt;
        ctx.out.warnings.push_back(std::move(warning));
    };
    std::vector<BandRef> deduped_sequence;
    deduped_sequence.reserve(sequence.size());
    for (const BandRef& ref : sequence) {
        // 带跨帧合并/prepend 证据的 ref 不参与去重，避免破坏已确认的接缝结构。
        const bool has_merge_evidence = ref.merging() || ref.prepend_frame >= 0 ||
                                        ref.clamp_y1 >= 0 || !ref.merged_from.empty();
        bool handled = false;
        if (!has_merge_evidence) {
            const FrameBands& candidate_frame = frames[ref.frame];
            if (ref.band < candidate_frame.samples.size()) {
                for (BandRef& kept : deduped_sequence) {
                    if (kept.frame == ref.frame || kept.merging() || kept.prepend_frame >= 0 ||
                        kept.clamp_y1 >= 0 || !kept.merged_from.empty()) {
                        continue;
                    }
                    const FrameBands& kept_frame = frames[kept.frame];
                    if (kept.band >= kept_frame.samples.size()) {
                        continue;
                    }
                    if (!row_structure_compatible(candidate_frame.bands[ref.band],
                                                  kept_frame.bands[kept.band])) {
                        continue;
                    }
                    const double content = row_content_ncc(
                        candidate_frame.samples[ref.band], candidate_frame.bands[ref.band],
                        kept_frame.samples[kept.band], kept_frame.bands[kept.band]);
                    const double number = row_number_ncc(
                        candidate_frame.samples[ref.band], candidate_frame.bands[ref.band],
                        candidate_frame.bands[ref.band].y0 >
                            row_top_glue_px(candidate_frame.bands[ref.band].y1 -
                                            candidate_frame.bands[ref.band].y0),
                        kept_frame.samples[kept.band], kept_frame.bands[kept.band],
                        kept_frame.bands[kept.band].y0 >
                            row_top_glue_px(kept_frame.bands[kept.band].y1 -
                                            kept_frame.bands[kept.band].y0));
                    const bool matched =
                        number < 0.0 ? content >= 0.93 : (content >= 0.90 && number >= 0.82);
                    if (debug_dedupe) {
                        const SystemBand& a = candidate_frame.bands[ref.band];
                        const SystemBand& b = kept_frame.bands[kept.band];
                        std::fprintf(stderr,
                                     "dedupe cand f%zu b%zu [%d,%d) line=%d sl=%d tl=%d "
                                     "kept f%zu b%zu [%d,%d) line=%d sl=%d tl=%d "
                                     "content=%.4f number=%.4f matched=%d\n",
                                     ref.frame, ref.band, a.y0, a.y1, a.first_line, a.staff_lines,
                                     a.tab_lines, kept.frame, kept.band, b.y0, b.y1, b.first_line,
                                     b.staff_lines, b.tab_lines, content, number,
                                     static_cast<int>(matched));
                    }
                    if (!matched) {
                        continue;
                    }
                    if (row_better(ref, kept)) {
                        // 替换只换内容版本，页归属保留首次出现的位置（见 BandRef::page_group）。
                        const std::size_t page_group = kept.page_group;
                        drop_warning(kept, ref, content);
                        kept = ref;
                        kept.page_group = page_group;
                    } else {
                        drop_warning(ref, kept, content);
                    }
                    handled = true;
                    break;
                }
            }
        }
        if (!handled) {
            deduped_sequence.push_back(ref);
        }
    }
    return deduped_sequence;
}

} // namespace aiaomr::purify::detail
