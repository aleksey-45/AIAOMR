#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "row_assembler.hpp"
#include "row_model.hpp"
#include "row_pack.hpp"

namespace aiaomr::purify::detail {

void RowAssembler::dedupe_and_order() {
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
    duplicate_pairs.clear();
    std::vector<double> duplicate_nccs;
    rows = dedupe_rows(frames, candidates, out.warnings, nullptr, &duplicate_pairs, &duplicate_nccs,
                       prior.staff_spacing);
    // 输出行是否有号行：单帧行用号行条墨迹率（FragmentInfo.number_ink），
    // 合并行用样本顶部 1/4 条带的墨迹率；不再用“任意一个墨点”判定。
    // 行序：内容键全局排序——行内容 hash + 线数/竖线序列/弦距结构证据，与输入帧序无关；
    // 同内容行已在上游去重，key 相同则保持稳定相对位置（无号行不因排序丢上下文）。
    const auto row_content_key = [&](const RowCandidate& row) {
        const GrayImage& sample = row.merged ? row.sample : frames[row.frame].samples[row.band];
        std::string key = hex8(content_hash_bytes(sample.pixels));
        key += "|" + std::to_string(sample.width) + "x" + std::to_string(sample.height);
        const SystemBand& band = frames[row.frame].bands[row.band];
        key += "|s" + std::to_string(band.staff_lines) + "t" + std::to_string(band.tab_lines);
        key += row.merged ? "|m" : "|c";
        return key;
    };
    // 预算 key 再排序，避免比较器里 O(n log n) 次重复扫全图像素。
    std::vector<std::string> content_keys;
    content_keys.reserve(rows.size());
    for (const RowCandidate& row : rows) {
        content_keys.push_back(row_content_key(row));
    }
    std::vector<std::size_t> order(rows.size());
    for (std::size_t index = 0; index < order.size(); ++index) {
        order[index] = index;
    }
    std::stable_sort(order.begin(), order.end(),
                     [&content_keys](std::size_t left, std::size_t right) {
                         return content_keys[left] < content_keys[right];
                     });
    std::vector<RowCandidate> sorted_rows;
    sorted_rows.reserve(rows.size());
    for (const std::size_t index : order) {
        sorted_rows.push_back(std::move(rows[index]));
    }
    rows = std::move(sorted_rows);
    for (std::size_t index = 0; index < duplicate_pairs.size(); ++index) {
        const RowRef& dropped = duplicate_pairs[index].first;
        const RowRef& kept = duplicate_pairs[index].second;
        assembly_decisions.push_back(
            {{"decision", "duplicate"},
             {"fragment",
              {{"frame", static_cast<int>(dropped.frame)},
               {"band", static_cast<int>(dropped.band)},
               {"observation_id", observation_id_of(dropped.frame, dropped.band)}}},
             {"partner",
              {{"frame", static_cast<int>(kept.frame)},
               {"band", static_cast<int>(kept.band)},
               {"observation_id", observation_id_of(kept.frame, kept.band)}}},
             {"evidence",
              {{"content_ncc", index < duplicate_nccs.size() ? duplicate_nccs[index] : -1.0}}}});
    }
    {
        std::string provenance;
        std::string no_number;
        for (const RowCandidate& row : rows) {
            std::string entry;
            if (row.merged) {
                entry = "f" + std::to_string(row.frame) + "b" + std::to_string(row.band) + "+f" +
                        std::to_string(row.lower_frame) + "b" + std::to_string(row.lower_band) +
                        "(merged)";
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
            const RowRef& ref = is_bottom ? bottom_fragments[index]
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
            ", hungarian matched " + std::to_string(assembly_matched) + ", synthesis duplicates " +
            std::to_string(assembly_duplicates) + ", merged " + std::to_string(merged_rows.size()) +
            ", unmerged " + std::to_string(unmerged_count) + "; unique rows " +
            std::to_string(rows.size()) + "; sources=" + provenance +
            (no_number.empty() ? "" : "; no-number-row=" + no_number) +
            (unmerged_list.empty() ? "" : "; unmerged=" + unmerged_list);
        report.where = std::nullopt;
        out.warnings.push_back(std::move(report));
    }

    RowPackStats pack_stats;
    pack_stats.complete_rows = complete_rows.size();
    pack_stats.merged_rows = merged_rows.size();
    pack_stats.covered = static_cast<std::size_t>(covered_count);
    pack_stats.partial_total = partial_total;
    pack_stats.unmerged = static_cast<std::size_t>(unmerged_count);
    pack_stats.candidates = candidates.size();
    pack_stats.rows = rows.size();
    pack_rows_to_pages(rows, frames, images, masks, page_width, max_stitch_height, pack_stats, out,
                       row_count);
}

bool RowAssembler::output_row_has_number(const RowCandidate& row) {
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
        return number_row_strip_ink_present(frames[row.frame].samples[row.band], strip_rows,
                                            info.number_ink);
    }
    return false;
}

void RowAssembler::write_assembly_json() {
    // ---- M1 assembly：output_rows + metrics + 顶层 JSON（只读诊断，不改输出）----
    common::Json assembly_output_rows = common::Json::array();
    int rows_without_number = 0;
    for (std::size_t index = 0; index < rows.size(); ++index) {
        const RowCandidate& row = rows[index];
        common::Json entry;
        entry["index"] = static_cast<int>(index);
        entry["kind"] = row.merged ? "merged" : "complete";
        common::Json sources = common::Json::array();
        if (row.merged) {
            entry["row_key"] = "f" + std::to_string(row.frame) + "b" + std::to_string(row.band) +
                               "+f" + std::to_string(row.lower_frame) + "b" +
                               std::to_string(row.lower_band);
            sources.push_back({{"frame", static_cast<int>(row.frame)},
                               {"band", static_cast<int>(row.band)},
                               {"part", "staff_partial"},
                               {"observation_id", observation_id_of(row.frame, row.band)}});
            sources.push_back(
                {{"frame", static_cast<int>(row.lower_frame)},
                 {"band", static_cast<int>(row.lower_band)},
                 {"part", "tab_partial"},
                 {"observation_id", observation_id_of(row.lower_frame, row.lower_band)}});
        } else {
            entry["row_key"] = "f" + std::to_string(row.frame) + "b" + std::to_string(row.band);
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
    const int declared_staff_lines =
        options.declared_staff_lines > 0 ? options.declared_staff_lines : kRowCompleteStaffLines;
    assembly["declared"] = {
        {"staff_lines", declared_staff_lines},
        {"tab_strings", complete_tab_lines},
        {"source", options.declared_tab_strings > 0 || options.declared_staff_lines > 0
                       ? "recognition_declared"
                       : "fragment_statistics"}};
    assembly["fragments"] = std::move(assembly_fragments);
    assembly["authoritative_rows"] = std::move(assembly_authoritative);
    assembly["decisions"] = std::move(assembly_decisions);
    assembly["output_rows"] = std::move(assembly_output_rows);
    assembly["metrics"] = std::move(assembly_metrics);
    out.assembly_json = common::write_json_string(assembly);
}
} // namespace aiaomr::purify::detail
