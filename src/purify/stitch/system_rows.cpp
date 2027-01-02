#include "system_internal.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../internal/image_ops.hpp"
#include "row/row_assembler.hpp"
#include "row/row_model.hpp"

// ---- 行模式（row_mode）：切出系统行（完整行 + 跨帧 partial 上下合并），去重后打包成页 ----
// 只输出“完整行”：staff 五线齐全且 TAB 块存在（容忍高亮压浅导致漏 1 根 TAB 弦）。被帧顶/
// 底切半的行先作为 partial 收集：按行布局先验（staff1→tab1 距离、TAB 弦距）把“上帧 staff
// 半行 + 下帧 TAB 半行”跨帧配对，再用竖线（小节线）x 对齐校验，能补成完整行的合并输出
// （row_partial_merged）；没合上但同内容已在别的帧完整出现时记 row_partial_covered，否则记
// row_partial_unmerged。完整行与合并行一起做内容去重；
// 输出行顺序按首次出现的帧序，保证确定性（skeleton 会按印刷小节号重排）。

namespace aiaomr::purify::detail {
namespace {

std::uint16_t line_id_mask(int count) {
    if (count <= 0) {
        return 0;
    }
    return static_cast<std::uint16_t>((1u << std::min(count, 16)) - 1u);
}
} // namespace

bool RowAssembler::collect() {
    frames.clear();
    frames.reserve(images.size());
    const int declared_staff_rows =
        options.declared_staff_lines > 0 ? options.declared_staff_lines / kStaffLineCount : 0;
    for (std::size_t index = 0; index < images.size(); ++index) {
        FrameBands bands = extract_bands_structured(images[index], declared_staff_rows);
        if (!bands.ok) {
            PurifyWarning warning;
            warning.code = "system_stitch_failed";
            warning.message =
                "row mode: video frame " + std::to_string(index) + " has no usable system bands";
            warning.where = std::nullopt;
            out.warnings.push_back(std::move(warning));
            out.pages.clear();
            return false;
        }
        frames.push_back(std::move(bands));
    }
    page_width = images.front().width;
    for (const common::Image& image : images) {
        page_width = std::min(page_width, image.width);
    }
    if (page_width < 2) {
        return false;
    }
    max_stitch_height = effective_page_max_side(options);

    // 帧灰度按需构建（只有存在 partial 的帧 / 其配对候选帧才需要）。
    grays.assign(frames.size(), GrayImage{});
    gray_ready.assign(frames.size(), false);

    // 纯 staff 页（无 TAB：钢琴双谱表等）：完整行 = 一个 system 的 staff 块 ≥2。判据只在
    // 全帧没有任何 TAB 证据时启用，带 TAB 的 V 页（bass 等）行为不变。
    bool pure_staff_page = options.declared_tab_strings == 0;
    for (const FrameBands& frame : frames) {
        for (const SystemBand& band : frame.bands) {
            if (band.tab_lines > 0) {
                pure_staff_page = false;
            }
        }
    }
    // 1) 收集完整行与帧顶/帧底切半的 partial 行。
    complete_rows.clear();
    bottom_fragments.clear();
    top_fragments.clear();
    for (std::size_t frame_index = 0; frame_index < frames.size(); ++frame_index) {
        const FrameBands& frame = frames[frame_index];
        const int frame_height = images[frame_index].height;
        for (std::size_t band_index = 0; band_index < frame.bands.size(); ++band_index) {
            const SystemBand& band = frame.bands[band_index];
            if (band_is_complete_row(band, pure_staff_page)) {
                complete_rows.push_back(RowRef{frame_index, band_index});
                continue;
            }
            const bool touches_bottom = band.y1 >= frame_height - 8;
            const bool touches_top = band.y0 <= row_top_glue_px(band.y1 - band.y0);
            if (touches_bottom && band.staff_lines >= 4) {
                bottom_fragments.push_back(RowRef{frame_index, band_index});
            } else if (touches_top && band.staff_lines < 4 && band.tab_lines >= 1) {
                top_fragments.push_back(RowRef{frame_index, band_index});
            }
        }
    }
    partial_total = bottom_fragments.size() + top_fragments.size();
    prior = estimate_row_prior(frames, complete_rows);
    // 弦数：recognition 声明优先（options.declared_tab_strings），否则 fragment 统计；
    // 未知=0，不猜（不再默认 4 弦）。
    complete_tab_lines = options.declared_tab_strings > 0 ? options.declared_tab_strings
                                                          : (prior.valid ? prior.tab_lines : 0);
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

    complete_fragments.clear();
    complete_fragments.reserve(complete_rows.size());
    for (const RowRef& ref : complete_rows) {
        complete_fragments.push_back(build_fragment(ref, FragmentInfo::Kind::kComplete));
    }
    bottom_infos.clear();
    bottom_infos.reserve(bottom_fragments.size());
    for (const RowRef& ref : bottom_fragments) {
        bottom_infos.push_back(build_fragment(ref, FragmentInfo::Kind::kStaffPartial));
    }
    top_infos.clear();
    top_infos.reserve(top_fragments.size());
    for (const RowRef& ref : top_fragments) {
        top_infos.push_back(build_fragment(ref, FragmentInfo::Kind::kTabPartial));
    }
    // ---- M1 assembly：fragments JSON（只读诊断；不参与任何判定）----
    assembly_fragments = common::Json::array();
    observation_ids.clear();
    const auto append_fragment_json = [&](const FragmentInfo& info) {
        const SystemBand& band = frames[info.frame].bands[info.band];
        const char* kind_text =
            info.kind == FragmentInfo::Kind::kComplete
                ? "complete"
                : (info.kind == FragmentInfo::Kind::kStaffPartial ? "staff_partial"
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
        const FrameBands& frame = frames[info.frame];
        const BandCompleteness completeness =
            band_completeness(band, frame.samples[info.band], frame.sample_offsets.at(info.band));
        entry["barline_count"] = completeness.barline_count;
        entry["complete_measures"] = completeness.complete_measures;
        entry["edge_clipped"] = completeness.edge_clipped;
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

    return true;
}

const GrayImage& RowAssembler::ensure_gray(std::size_t frame_index) {
    if (!gray_ready[frame_index]) {
        grays[frame_index] = to_gray(images[frame_index]);
        gray_ready[frame_index] = true;
    }
    return grays[frame_index];
}

std::string RowAssembler::observation_id_of(std::size_t frame, std::size_t band) {
    const auto found = observation_ids.find(std::make_pair(frame, band));
    if (found != observation_ids.end()) {
        return found->second;
    }
    return "f" + std::to_string(frame) + "b" + std::to_string(band);
}

void RowAssembler::authority() {
    complete_candidates.clear();
    complete_candidates.reserve(complete_rows.size());
    for (const RowRef& ref : complete_rows) {
        RowCandidate candidate;
        candidate.frame = ref.frame;
        candidate.band = ref.band;
        complete_candidates.push_back(std::move(candidate));
    }
    std::vector<PurifyWarning> authoritative_probe;
    std::vector<std::vector<RowRef>> authoritative_groups;
    authoritative_complete =
        dedupe_rows(frames, complete_candidates, authoritative_probe, &authoritative_groups,
                    nullptr, nullptr, prior.staff_spacing);
    authoritative_count = authoritative_complete.size();
    assembly_authoritative = common::Json::array();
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
}

StitchOutput RowAssembler::run() {
    if (images.empty()) {
        return out;
    }
    if (!collect()) {
        return out;
    }

    // ---- Phase 2：完整行权威（union-find 去重，保留更完整的一份）----
    authority();

    coverage();

    generate_residual_candidates();
    if (auto fallback = merge_residual_candidates()) {
        return std::move(*fallback);
    }

    dedupe_and_order();

    write_assembly_json();
    return out;
}

StitchOutput stitch_systems_rows(std::span<const common::Image> images, std::span<const Mask> masks,
                                 const PurifyOptions& options, int* row_count) {
    RowAssembler assembler(images, masks, options, row_count);
    return assembler.run();
}
} // namespace aiaomr::purify::detail
