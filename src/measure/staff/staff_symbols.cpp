#include "aiaomr/measure/api.hpp"

#include "aiaomr/common/api.hpp"

#include "../internal.hpp"
#include "head_scan.hpp"
#include "beam_scan.hpp"
#include "accidental_scan.hpp"
#include "flag_scan.hpp"
#include "connector_scan.hpp"
#include "staff_common.hpp"
#include "staff_grid.hpp"
#include "staff_symbols_extra.hpp"
#include "stem_scan.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

// measure/staff：符头先于符干。符头只允许线上/线间；符干只在已检出符头的上下搜索。
// 注意：清理细竖线只是为了先把符头从“符头+符干”连通块里分离，不产出符干结果。
// 低层工具在 staff_common，符干扫描在 stem_scan；本文件保留 read_staff_symbols 编排与符头后处理。
namespace aiaomr::measure {
namespace {

struct GridHit {
    int index{-1};
    double distance{1e9};
};

GridHit nearest_grid(float y, const std::vector<float>& positions,
                     const std::vector<int>& indices) {
    GridHit hit;
    for (std::size_t i = 0; i < positions.size(); ++i) {
        const double distance = std::abs(static_cast<double>(y) - positions[i]);
        if (distance < hit.distance) {
            hit.distance = distance;
            hit.index = indices[i];
        }
    }
    return hit;
}

void dedup_noteheads(std::vector<NoteHead>& heads, double median_width, double tol_deg) {
    std::vector<NoteHead> kept;
    for (const NoteHead& head : heads) {
        bool duplicate = false;
        for (NoteHead& existing : kept) {
            const double dx = std::abs(existing.cx - head.cx);
            const double dy = std::abs(existing.cy - head.cy);
            if (dx <= median_width * tol_deg && dy <= median_width * tol_deg) {
                if (head.confidence > existing.confidence) {
                    existing = head;
                }
                duplicate = true;
                break;
            }
        }
        if (!duplicate) {
            kept.push_back(head);
        }
    }
    heads = std::move(kept);
}


// 符干顶点：与 stem_scan 的 head_vertex 同口径（a=半宽，θ=符头角）。
common::PointF beam_stem_vertex(const NoteHead& head, bool up, double deg) {
    const double a = 0.5 * static_cast<double>(head.width_deg) * deg;
    const double theta = static_cast<double>(head.angle_deg) * 3.14159265358979323846 / 180.0;
    const double sign = up ? 1.0 : -1.0;
    return common::PointF{
        static_cast<float>(static_cast<double>(head.cx) + sign * a * std::cos(theta)),
        static_cast<float>(static_cast<double>(head.cy) + sign * a * std::sin(theta))};
}

// 梁的一端悬空（只挂到 1 根 stem）而另一端正对某个无符干符头的顶点时，补一根符干：
// 有梁必有干；V 视频帧低对比度会把灰符干二值化漏掉，这里用梁端几何补回，不补音符。
void synthesize_dangling_beam_stems(const cv::Mat& ink, double deg,
                                    const std::vector<NoteHead>& heads,
                                    std::vector<Stem>& stems,
                                    std::vector<BeamMark>& beams) {
    std::vector<bool> head_has_stem(heads.size(), false);
    for (const Stem& stem : stems) {
        for (int index : stem.notehead_indices) {
            if (index >= 0 && static_cast<std::size_t>(index) < head_has_stem.size()) {
                head_has_stem[static_cast<std::size_t>(index)] = true;
            }
        }
    }
    const double x_tol = 1.0 * deg;
    const double min_len = 1.5 * deg;
    for (BeamMark& beam : beams) {
        if (beam.stems.size() != 1) {
            continue;
        }
        const int existing = beam.stems.front();
        if (existing < 0 || static_cast<std::size_t>(existing) >= stems.size()) {
            continue;
        }
        const Stem& source = stems[static_cast<std::size_t>(existing)];
        const double base_x = static_cast<double>(source.x);
        const double left_x = beam.quad[0].x;
        const double right_x = beam.quad[1].x;
        const bool dangling_right = std::abs(base_x - left_x) <= std::abs(base_x - right_x);
        const double target_x = dangling_right ? right_x : left_x;
        const bool up = source.up;
        const double target_y = up
            ? (dangling_right ? beam.quad[1].y : beam.quad[0].y)
            : (dangling_right ? beam.quad[2].y : beam.quad[3].y);
        int best = -1;
        double best_distance = x_tol + 1.0;
        for (std::size_t index = 0; index < heads.size(); ++index) {
            if (head_has_stem[index]) {
                continue;
            }
            const NoteHead& head = heads[index];
            const common::PointF vertex = beam_stem_vertex(head, up, deg);
            const double dx = std::abs(static_cast<double>(vertex.x) - target_x);
            if (dx > x_tol) {
                continue;
            }
            const double dy = up ? static_cast<double>(vertex.y) - target_y
                                 : target_y - static_cast<double>(vertex.y);
            if (dy < min_len) {
                continue;
            }
            if (dx < best_distance) {
                best_distance = dx;
                best = static_cast<int>(index);
            }
        }
        if (best < 0) {
            continue;
        }
        const NoteHead& head = heads[static_cast<std::size_t>(best)];
        const common::PointF vertex = beam_stem_vertex(head, up, deg);
        Stem stem;
        const int x = static_cast<int>(std::lround(vertex.x));
        const int y_a = static_cast<int>(std::lround(target_y));
        const int y_b = static_cast<int>(std::lround(vertex.y));
        stem.box = common::Rect{x - 1, std::min(y_a, y_b), 3, std::max(1, std::abs(y_b - y_a))};
        stem.x = vertex.x;
        stem.y_top = static_cast<float>(std::min(y_a, y_b));
        stem.y_bottom = static_cast<float>(std::max(y_a, y_b));
        stem.up = up;
        stem.length_deg = static_cast<float>(std::abs(y_b - y_a) / deg);
        stem.notehead_indices = {best};
        stem.beam_layers = std::max(1, beam.layer);
        stem.confidence = 0.5f;
        const int new_index = static_cast<int>(stems.size());
        stems.push_back(std::move(stem));
        head_has_stem[static_cast<std::size_t>(best)] = true;
        beam.stems.push_back(new_index);
        std::sort(beam.stems.begin(), beam.stems.end());
    }
    (void)ink;
}

}  // namespace

namespace {

// 预处理产物：浮点/二值/富墨三张图 + 临时记号字形 + 符头白环豁免区（后续两段共用）。
struct StaffInk {
    cv::Mat ink_float;
    cv::Mat ink_full;
    cv::Mat ink_rich;
    cv::Mat ring_exemption;
    std::vector<Accidental> accidental_glyphs;
};

StaffInk prepare_staff_ink(const skeleton::MeasureCrop& crop, const common::Image& staff_image,
                           double deg, const StaffSymbolOptions& options,
                           StaffSymbols& result) {
    const auto t_pre_start = std::chrono::steady_clock::now();
    StaffInk ink;
    cv::Mat gray = detail::staff::to_gray(staff_image);
    cv::Mat gray_float;
    gray.convertTo(gray_float, CV_32F, 1.0 / 255.0);
    ink.ink_float = 1.0 - gray_float;
    ink.ink_full = detail::staff::binary_ink(gray);
    // 拍号排除区（系统内变更字形）：从二值/浮点墨图中抹掉，避免被当成符头/符干。
    for (const common::Rect& exclusion : crop.glyph_exclusions) {
        const int left = std::clamp(exclusion.x, 0, gray.cols);
        const int top = std::clamp(exclusion.y, 0, gray.rows);
        const int right = std::clamp(exclusion.x1(), 0, gray.cols);
        const int bottom = std::clamp(exclusion.y1(), 0, gray.rows);
        if (right <= left || bottom <= top) {
            continue;
        }
        const cv::Rect roi(left, top, right - left, bottom - top);
        ink.ink_full(roi).setTo(0);
        ink.ink_float(roi).setTo(0.0f);
    }
    // 临时记号先检出：① 后续符头检测把字形区域从白环统计豁免；② 最终只做关联。
    ink.ink_rich = detail::staff::binary_ink_hysteresis(gray, 0.4);
    ink.accidental_glyphs = detail::staff::find_accidental_glyphs(
        ink.ink_rich, deg, crop.staff_lines, options.accidentals);
    ink.ring_exemption = cv::Mat::zeros(ink.ink_full.rows, ink.ink_full.cols, CV_8U);
    for (const Accidental& glyph : ink.accidental_glyphs) {
        cv::rectangle(ink.ring_exemption,
                      cv::Rect(glyph.box.x - 1, glyph.box.y - 1, glyph.box.width + 2,
                               glyph.box.height + 2),
                      cv::Scalar(255), cv::FILLED);
    }
    result.timings.preprocess = std::chrono::duration<double, std::milli>(
                                    std::chrono::steady_clock::now() - t_pre_start)
                                    .count();
    return ink;
}

// 符头完成后的符干/梁/符尾/临时记号/附点/连音弧；只消费 StaffInk，不再碰预处理。
void read_stems_and_marks(const skeleton::MeasureCrop& crop, double deg,
                          const StaffSymbolOptions& options, const StaffInk& ink,
                          StaffSymbols& result) {
    const cv::Mat& ink_full = ink.ink_full;
    const cv::Mat& ink_rich = ink.ink_rich;
    const std::vector<Accidental>& accidental_glyphs = ink.accidental_glyphs;
    // 所有符头完成之后，才进入符干。和弦按 x 分组；一个 stem 挂组内所有符头。
    // notehead_indices 以 result.noteheads 为下标，避免指向被形状门筛掉的候选。
    const auto t_stems_start = std::chrono::steady_clock::now();
    std::vector<std::vector<int>> groups;
    for (std::size_t i = 0; i < result.noteheads.size(); ++i) {
        int group = -1;
        for (std::size_t g = 0; g < groups.size(); ++g) {
            for (int member : groups[g]) {
                if (std::abs(result.noteheads[static_cast<std::size_t>(member)].cx -
                             result.noteheads[i].cx) <=
                    options.stems.group_x_tol_deg * deg) {
                    group = static_cast<int>(g);
                    break;
                }
            }
            if (group >= 0) {
                break;
            }
        }
        if (group < 0) {
            groups.push_back({});
            group = static_cast<int>(groups.size()) - 1;
        }
        groups[static_cast<std::size_t>(group)].push_back(static_cast<int>(i));
    }

    for (const std::vector<int>& members : groups) {
        const detail::staff::StemCandidate candidate = detail::staff::find_stem_for_group(
            ink_full, result.noteheads, members, deg, options.stems);
        if (candidate.length <= 0.0) {
            continue;
        }
        Stem stem;
        const int x = static_cast<int>(std::lround(candidate.x));
        const int width = std::max(1, static_cast<int>(std::lround(candidate.width)));
        stem.box = common::Rect{x - width / 2, static_cast<int>(std::lround(candidate.y_top)),
                                width,
                                std::max(1, static_cast<int>(std::lround(
                                               candidate.y_bottom - candidate.y_top)))};
        stem.x = static_cast<float>(candidate.x);
        stem.y_top = static_cast<float>(candidate.y_top);
        stem.y_bottom = static_cast<float>(candidate.y_bottom);
        stem.up = candidate.up;
        stem.length_deg = static_cast<float>(candidate.length / deg);
        stem.notehead_indices = members;
        stem.confidence = 0.8f;
        result.stems.push_back(std::move(stem));
    }
    result.timings.stems = std::chrono::duration<double, std::milli>(
                               std::chrono::steady_clock::now() - t_stems_start)
                               .count();

    const auto t_beams_start = std::chrono::steady_clock::now();
    if (std::getenv("AIAOMR_DEBUG_BEAM") != nullptr) {
        std::fprintf(stderr, "[cell] index=%d stems=%zu\n", crop.index, result.stems.size());
    }
    detail::staff::detect_beams(ink_full, deg, result.stems, options.beams, result.beams);
    result.timings.beams = std::chrono::duration<double, std::milli>(
                               std::chrono::steady_clock::now() - t_beams_start)
                               .count();
    synthesize_dangling_beam_stems(ink_full, deg, result.noteheads, result.stems,
                                   result.beams);
    const auto t_flags_start = std::chrono::steady_clock::now();
    detail::staff::detect_flags(ink_full, deg, crop.staff_lines, result.stems, options.flags,
                                result.flags);
    result.timings.flags = std::chrono::duration<double, std::milli>(
                               std::chrono::steady_clock::now() - t_flags_start)
                               .count();
    // 小节内临时记号（♯/♭/♮）与附点：用预处理字形做关联，附点独立识别。
    detail::staff::detect_measure_signatures(ink_rich, deg, crop.staff_lines, options, result,
                                             accidental_glyphs);
    // tie/slur 连音弧：去纯谱线与符干/梁/尾框后找细弧，两端关联符头；无模型、纯几何。
    const auto t_connectors_start = std::chrono::steady_clock::now();
    std::vector<uint8_t> connector_ink;
    {
        const cv::Mat continuous = ink_full.isContinuous() ? ink_full : ink_full.clone();
        connector_ink.assign(continuous.data, continuous.data + continuous.total());
    }
    detail::staff::detect_connectors(connector_ink, ink_full.cols, ink_full.rows, deg,
                                     crop.staff_lines, result.noteheads, result.stems,
                                     result.beams, result.flags, options.connectors,
                                     result.connectors);
    result.timings.connectors = std::chrono::duration<double, std::milli>(
                                    std::chrono::steady_clock::now() - t_connectors_start)
                                    .count();
}

// 多行系统（如 staff+staff）：逐 staff 行读符号，再把框换算回裁片坐标合并。
Result<StaffSymbols> merge_staff_rows(const skeleton::MeasureCrop& crop,
                                      const StaffSymbolOptions& options) {
    std::vector<const skeleton::MeasureRow*> staff_rows;
    for (const skeleton::MeasureRow& row : crop.rows) {
        if (row.kind == skeleton::RowKind::kStaff && !row.image.empty() &&
            row.lines.size() >= 2) {
            staff_rows.push_back(&row);
        }
    }
    StaffSymbols merged;
    merged.index = crop.index;
    for (const skeleton::MeasureRow* row : staff_rows) {
        skeleton::MeasureCrop sub;
        sub.index = crop.index;
        sub.deg = crop.deg;
        // 行裁片可能缺席（keep_crop_sub_images=false）：按 local_box 从整格现裁。
        common::Image row_scratch;
        sub.image = detail::row_input(crop, *row, row_scratch);
        sub.staff_lines = row->lines;
        const int dx_row = row->local_box.x;
        const int dy_row = row->local_box.y;
        for (const common::Rect& exclusion : crop.glyph_exclusions) {
            sub.glyph_exclusions.push_back(
                common::Rect{exclusion.x - dx_row, exclusion.y - dy_row, exclusion.width,
                             exclusion.height});
        }
        auto read = read_staff_symbols(sub, options);
        if (!read) {
            return read.error();
        }
        const StaffSymbols& part = read.value();
        const float dx = static_cast<float>(row->local_box.x);
        const float dy = static_cast<float>(row->local_box.y);
        const int head_base = static_cast<int>(merged.noteheads.size());
        const int stem_base = static_cast<int>(merged.stems.size());
        for (NoteHead head : part.noteheads) {
            head.box.x += static_cast<int>(dx);
            head.box.y += static_cast<int>(dy);
            head.cx += dx;
            head.cy += dy;
            merged.noteheads.push_back(head);
        }
        for (Stem stem : part.stems) {
            stem.box.x += static_cast<int>(dx);
            stem.box.y += static_cast<int>(dy);
            stem.x += dx;
            stem.y_top += dy;
            stem.y_bottom += dy;
            merged.stems.push_back(stem);
        }
        for (BeamMark beam : part.beams) {
            for (common::PointF& point : beam.quad) {
                point.x += dx;
                point.y += dy;
            }
            for (int& stem_index : beam.stems) {
                stem_index += stem_base;
            }
            merged.beams.push_back(std::move(beam));
        }
        for (FlagMark flag : part.flags) {
            for (common::PointF& point : flag.centerline) {
                point.x += dx;
                point.y += dy;
            }
            for (common::PointF& point : flag.ink) {
                point.x += dx;
                point.y += dy;
            }
            flag.box.x += static_cast<int>(dx);
            flag.box.y += static_cast<int>(dy);
            flag.stem_index += stem_base;
            merged.flags.push_back(std::move(flag));
        }
        for (ConnectorMark connector : part.connectors) {
            connector.box.x += static_cast<int>(dx);
            connector.box.y += static_cast<int>(dy);
            for (common::PointF& point : connector.points) {
                point.x += dx;
                point.y += dy;
            }
            if (connector.from_head >= 0) {
                connector.from_head += head_base;
            }
            if (connector.to_head >= 0) {
                connector.to_head += head_base;
            }
            merged.connectors.push_back(std::move(connector));
        }
        detail::staff::append_shifted_extras(merged, part, static_cast<int>(dx),
                                             static_cast<int>(dy));
        merged.timings += part.timings;
        merged.counts.thresholded += part.counts.thresholded;
        merged.counts.local_max += part.counts.local_max;
        merged.counts.verified += part.counts.verified;
        merged.counts.hollow_checked += part.counts.hollow_checked;
        merged.evidence.insert(merged.evidence.end(), part.evidence.begin(),
                               part.evidence.end());
        merged.warnings.insert(merged.warnings.end(), part.warnings.begin(),
                               part.warnings.end());
    }
    return merged;
}

// 精修后再做一次“裁片顶缘梁残片”几何过滤（用最终 box，不用候选预估值）：
// 谱表上方 + 贴裁片顶部 + 高<0.80deg + 宽高比>1.30 → 梁/连音线残片。
void filter_top_edge_fragments(const skeleton::MeasureCrop& crop, double deg,
                               StaffSymbols& result) {
    std::vector<NoteHead> filtered;
    filtered.reserve(result.noteheads.size());
    for (NoteHead& note_head : result.noteheads) {
        const double height_deg = static_cast<double>(note_head.box.height) / deg;
        const double width_deg = static_cast<double>(note_head.box.width) / deg;
        const double aspect = std::max(height_deg, width_deg) /
                              std::max(1e-6, std::min(height_deg, width_deg));
        const double cy = static_cast<double>(note_head.box.y) + note_head.box.height / 2.0;
        const bool above_staff =
            cy < static_cast<double>(crop.staff_lines.front()) - 0.25 * deg;
        if (above_staff && note_head.box.y < 0.20 * crop.image.height &&
            height_deg < 0.80 && aspect > 1.30) {
            result.evidence.push_back(
                {"notehead_top_edge_fragment", note_head.box, 0.0,
                 "beam/slur fragment at crop top edge"});
            continue;
        }
        filtered.push_back(note_head);
    }
    result.noteheads = std::move(filtered);
}

}  // namespace

Result<StaffSymbols> read_staff_symbols(const skeleton::MeasureCrop& crop,
                                        const StaffSymbolOptions& options) {
    common::Image staff_scratch;
    const common::Image& image = detail::staff_input(crop, staff_scratch);
    if (image.empty()) {
        return common::make_error(common::ErrorCode::kMeasureFailed,
                                  "measure/staff: empty crop image");
    }
    // score_split_no_blank 兜底：staff/TAB 间找不到整行空白时 skeleton 不给子裁片，
    // staff_input 会退回含 staff+TAB 两行的整格图；TAB 弦线/数字会把符头模板扫描压成
    // 0 候选（整格 heads=0 或只剩 1）。按已知 tab_lines 切出
    // staff 带再读符号；row 多行系统路径不受影响（staff_local_box 已给出）。
    common::Image band_scratch;
    const common::Image* staff_image = &image;
    if (crop.staff_image.empty() && crop.staff_local_box.empty() && !crop.tab_lines.empty()) {
        int first_tab_row = image.height;
        for (const float y : crop.tab_lines) {
            first_tab_row = std::min(first_tab_row, static_cast<int>(std::lround(y)));
        }
        const int band_bottom = std::min(image.height, first_tab_row - 2);
        if (band_bottom > 8) {
            band_scratch =
                common::crop_region(image, common::Rect{0, 0, image.width, band_bottom});
            staff_image = &band_scratch;
        }
    }
    if (!(crop.deg > 0.0f)) {
        return common::make_error(common::ErrorCode::kMeasureFailed,
                                  "measure/staff: invalid deg");
    }
    if (crop.staff_lines.size() < 2) {
        return common::make_error(common::ErrorCode::kMeasureFailed,
                                  "measure/staff: need at least 2 staff lines");
    }
    // 多行系统（如 staff+staff）：逐 staff 行读符号，再把框换算回裁片坐标合并。
    for (const skeleton::MeasureRow& row : crop.rows) {
        if (row.kind == skeleton::RowKind::kStaff && !row.image.empty() &&
            row.lines.size() >= 2) {
            return merge_staff_rows(crop, options);
        }
    }

    const double deg = crop.deg;
    StaffSymbols result;
    result.index = crop.index;
    const StaffInk ink = prepare_staff_ink(crop, *staff_image, deg, options, result);
    const cv::Mat& ink_float = ink.ink_float;
    const cv::Mat& ink_full = ink.ink_full;
    const cv::Mat& ring_exemption = ink.ring_exemption;

    // 旧版路线：椭圆模板 NCC 扫描；不擦谱线，不做连通域分割。
    detail::headscan::HeadScanStats scan_stats;
    detail::headscan::HeadScanScratch scan_scratch;
    const auto t_scan_start = std::chrono::steady_clock::now();
    const std::vector<detail::headscan::RawNoteHead> raw =
        detail::headscan::find_template_noteheads(ink_float, ink_full, deg, crop.staff_lines,
                                                 options.noteheads, &scan_stats, &scan_scratch,
                                                 &ring_exemption);
    result.timings.prefilter = scan_stats.prefilter_ms;
    result.timings.template_solid = scan_stats.solid_ms;
    result.timings.template_hollow_small = scan_stats.hollow_small_ms;
    result.timings.template_hollow_large = scan_stats.hollow_large_ms;
    result.timings.candidates = scan_stats.candidates_ms;
    result.counts.thresholded = scan_stats.thresholded;
    result.counts.local_max = scan_stats.local_max;
    result.counts.verified = scan_stats.verified;
    result.counts.hollow_checked = scan_stats.hollow_checked;

    const auto t_post_start = std::chrono::steady_clock::now();
    // 线/间位置网格：五线内用真实线坐标，五线外用边缘间距外推（见 staff_grid）。
    const detail::staff::NoteGrid grid =
        detail::staff::build_note_grid(crop.staff_lines, deg, staff_image->height);
    const std::vector<float>& grid_y = grid.y;
    const std::vector<int>& grid_steps = grid.steps;
    if (grid_y.empty()) {
        return result;
    }

    std::vector<NoteHead> heads;
    for (const detail::headscan::RawNoteHead& candidate : raw) {
        const GridHit hit = nearest_grid(candidate.cy, grid_y, grid_steps);
        const bool on_line = (hit.index % 2) == 0;
        double tolerance = on_line ? options.noteheads.line_tol_deg
                                   : options.noteheads.space_tol_deg;
        // 合法谱线外符头（上方/下方延伸音）：网格外推位附近、且 WZNCC 证据够强时用更松容差
        // （加线上/下延伸音）；离谱外线超过 max_gap 的不放宽。
        const int grid_step =
            hit.index >= 0 && hit.index < static_cast<int>(grid_steps.size())
                ? grid_steps[static_cast<std::size_t>(hit.index)]
                : 0;
        if (grid_step < -1 || grid_step > 9) {
            const double gap_deg =
                grid_step < 0
                    ? (static_cast<double>(crop.staff_lines.front()) - candidate.cy) / deg
                    : (candidate.cy - static_cast<double>(crop.staff_lines.back())) / deg;
            if (candidate.weighted_ncc >= options.noteheads.off_staff_min_evidence &&
                gap_deg <= options.noteheads.off_staff_max_gap_deg) {
                tolerance = std::max(tolerance, options.noteheads.off_staff_tol_deg);
            }
        }
        if (hit.distance / deg > tolerance) {
            result.evidence.push_back({"notehead_off_staff", candidate.box, 0.0,
                                       "notehead_off_staff"});
            continue;
        }
        NoteHeadPosition position = on_line ? NoteHeadPosition::kOnLine
                                           : NoteHeadPosition::kInSpace;
        const int line_index = on_line ? 2 + hit.index / 2 : -1;
        const int space_index = on_line ? -1 : 2 + (hit.index - 1) / 2;
        // M-78：贴裁片顶部、在当前谱表上方且宽扁的候选（高<0.80deg、宽高比>1.30）是
        // 裁片顶缘带入的梁/连音线残片；真实谱线外头（yuai/stay ≥0.786deg）不满足该组合。
        const double head_aspect =
            std::max(candidate.width_deg, candidate.height_deg) /
            std::max(1e-6, std::min(candidate.width_deg, candidate.height_deg));
        const bool above_staff =
            candidate.cy < static_cast<double>(crop.staff_lines.front()) - 0.25 * deg;
        if (above_staff && candidate.box.y < 0.20 * crop.image.height &&
            candidate.height_deg < 0.80 && head_aspect > 1.30) {
            continue;
        }
        NoteHead head;
        head.box = candidate.box;
        head.cx = candidate.cx;
        head.cy = candidate.cy;
        head.line_index = line_index;
        head.space_index = space_index;
        head.position = position;
        head.fill = candidate.fill_kind;
        head.width_deg = static_cast<float>(candidate.width_deg);
        head.height_deg = static_cast<float>(candidate.height_deg);
        head.angle_deg = static_cast<float>(candidate.angle_deg);
        head.ellipse_width_deg = static_cast<float>(candidate.template_width_deg);
        head.ellipse_height_deg = static_cast<float>(candidate.template_height_deg);
        head.ellipse_angle_deg = static_cast<float>(candidate.angle_deg);
        head.aspect = static_cast<float>(candidate.aspect);
        head.confidence = static_cast<float>(std::clamp(
            0.5 + 0.5 * candidate.circularity, 0.0, 1.0));
        if (candidate.rescued) {
            // 救援符头的 WZNCC/raw 分数进 evidence，便于复核相对门是否合理（M4 诊断）。
            char label[96];
            std::snprintf(label, sizeof(label), "raw=%.3f wz=%.3f", candidate.raw_ncc,
                          candidate.weighted_ncc);
            result.evidence.push_back(
                {"notehead_score", candidate.box, candidate.weighted_ncc, label});
        }
        heads.push_back(head);
    }

    if (!heads.empty()) {
        std::vector<double> widths;
        widths.reserve(heads.size());
        for (const NoteHead& head : heads) {
            widths.push_back(head.width_deg);
        }
        dedup_noteheads(heads, detail::staff::median(widths), options.noteheads.dedup_dist_ratio);
    }

    std::sort(heads.begin(), heads.end(), [](const NoteHead& left, const NoteHead& right) {
        if (left.cx != right.cx) {
            return left.cx < right.cx;
        }
        return left.cy < right.cy;
    });
    std::vector<NoteHead> shaped;
    shaped.reserve(heads.size());
    for (NoteHead head : heads) {
        if (!detail::staff::refine_head(ink_full, crop.staff_lines, deg, head)) {
            result.evidence.push_back({"notehead_flat_shape", head.box, 0.0,
                                       "notehead_flat_shape"});
            continue;
        }
        shaped.push_back(head);
    }
    result.noteheads = std::move(shaped);
    filter_top_edge_fragments(crop, deg, result);
    result.timings.postprocess = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t_post_start)
                                     .count();

    read_stems_and_marks(crop, deg, options, ink, result);
    return result;
}

}  // namespace aiaomr::measure
