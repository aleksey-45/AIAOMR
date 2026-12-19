#include "internal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "../beam/beam_scan.hpp"
#include "../marks/connector_scan.hpp"
#include "../marks/slide_scan.hpp"
#include "flag_scan.hpp"
#include "staff_symbols_extra.hpp"
#include "stem_scan.hpp"

namespace aiaomr::measure::detail::staff {
namespace {

// 梁的一端悬空（只挂到 1 根 stem）而另一端正对某个无符干符头的顶点时，补一根符干：
// 有梁必有干；V 视频帧低对比度会把灰符干二值化漏掉，这里用梁端几何补回，不补音符。
void synthesize_dangling_beam_stems(double deg, const StaffSymbolOptions::Stems& options,
                                    const std::vector<NoteHead>& heads, std::vector<Stem>& stems,
                                    std::vector<BeamMark>& beams) {
    std::vector<uint8_t> head_has_stem(heads.size(), false);
    for (const Stem& stem : stems) {
        for (int index : stem.notehead_indices) {
            if (index >= 0 && static_cast<std::size_t>(index) < head_has_stem.size()) {
                head_has_stem[static_cast<std::size_t>(index)] = true;
            }
        }
    }
    const double x_tol = options.rescue_x_tol_deg * deg;
    const double min_len = options.rescue_min_len_deg * deg;
    // 救援路径没有实测干宽：仅按中心列 ±1px（含抗锯齿）写框，不参与候选判定。
    const int rescue_stem_width_px = 3;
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
        const double target_y = up ? (dangling_right ? beam.quad[1].y : beam.quad[0].y)
                                   : (dangling_right ? beam.quad[2].y : beam.quad[3].y);
        int best = -1;
        double best_distance = x_tol + 1.0;
        for (std::size_t index = 0; index < heads.size(); ++index) {
            if (head_has_stem[index]) {
                continue;
            }
            const NoteHead& head = heads[index];
            const HeadVertex head_vertex = head_stem_vertex(head, deg, up);
            const common::PointF vertex{static_cast<float>(head_vertex.x),
                                        static_cast<float>(head_vertex.y)};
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
        const HeadVertex head_vertex = head_stem_vertex(head, deg, up);
        const common::PointF vertex{static_cast<float>(head_vertex.x),
                                    static_cast<float>(head_vertex.y)};
        Stem stem;
        const int x = static_cast<int>(std::lround(vertex.x));
        const int y_a = static_cast<int>(std::lround(target_y));
        const int y_b = static_cast<int>(std::lround(vertex.y));
        stem.box = common::Rect{x - rescue_stem_width_px / 2, std::min(y_a, y_b),
                                rescue_stem_width_px, std::max(1, std::abs(y_b - y_a))};
        stem.x = vertex.x;
        stem.y_top = static_cast<float>(std::min(y_a, y_b));
        stem.y_bottom = static_cast<float>(std::max(y_a, y_b));
        stem.up = up;
        stem.length_deg = static_cast<float>(std::abs(y_b - y_a) / deg);
        stem.notehead_indices = {best};
        stem.beam_layers = std::max(1, beam.layer);
        // 救援干未经正常检测链确认：固定低置信，仅写入产物、不参与判定。
        stem.confidence = 0.5f;
        const int new_index = static_cast<int>(stems.size());
        stems.push_back(std::move(stem));
        head_has_stem[static_cast<std::size_t>(best)] = true;
        beam.stems.push_back(new_index);
        std::sort(beam.stems.begin(), beam.stems.end());
    }
}

} // namespace

void read_stems_and_marks(const skeleton::MeasureInput& crop, double deg,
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
                             result.noteheads[i].cx) <= options.stems.group_x_tol_deg * deg) {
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
        const StemCandidate candidate =
            find_stem_for_group(ink_full, result.noteheads, members, deg, options.stems);
        if (candidate.length <= 0.0) {
            continue;
        }
        Stem stem;
        const int x = static_cast<int>(std::lround(candidate.x));
        const int width = std::max(1, static_cast<int>(std::lround(candidate.width)));
        stem.box = common::Rect{
            x - width / 2, static_cast<int>(std::lround(candidate.y_top)), width,
            std::max(1, static_cast<int>(std::lround(candidate.y_bottom - candidate.y_top)))};
        stem.x = static_cast<float>(candidate.x);
        stem.y_top = static_cast<float>(candidate.y_top);
        stem.y_bottom = static_cast<float>(candidate.y_bottom);
        stem.up = candidate.up;
        stem.length_deg = static_cast<float>(candidate.length / deg);
        stem.notehead_indices = members;
        stem.confidence = 0.8f;
        result.stems.push_back(std::move(stem));
    }
    result.timings.stems =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_stems_start)
            .count();

    const auto t_beams_start = std::chrono::steady_clock::now();
    if (std::getenv("AIAOMR_DEBUG_BEAM") != nullptr) {
        std::fprintf(stderr, "[cell] index=%d stems=%zu\n", crop.index, result.stems.size());
    }
    detect_beams(ink_full, ink.ink_float, deg, crop.staff_lines, result.stems, options.beams,
                 result.beams);
    result.timings.beams =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_beams_start)
            .count();
    synthesize_dangling_beam_stems(deg, options.stems, result.noteheads, result.stems,
                                   result.beams);
    const auto t_flags_start = std::chrono::steady_clock::now();
    detect_flags(ink_full, deg, crop.staff_lines, result.stems, options.flags, result.flags);
    result.timings.flags =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_flags_start)
            .count();
    // 小节内临时记号（♯/♭/♮）与附点：用预处理字形做关联，附点独立识别。
    detect_measure_signatures(ink_rich, deg, crop.staff_lines, options, result, accidental_glyphs);
    // staff 侧滑线先检，再把它从连音弧输入里抹掉：滑线与 slur 常在符头处粘连，
    // 不先分离会把整条弧的连通域撑粗，tie/slur 的厚度/填充率闸会误拒。
    const auto t_connectors_start = std::chrono::steady_clock::now();
    detect_staff_slides(ink_full, deg, crop.staff_lines, result.noteheads, result.stems,
                        result.beams, result.flags, options.slides, result.slides);
    cv::Mat connector_source = ink_full.clone();
    for (const StaffSlide& slide : result.slides) {
        const cv::Rect box(
            std::max(0, slide.box.x - 1), std::max(0, slide.box.y - 1),
            std::min(connector_source.cols, slide.box.x1() + 1) - std::max(0, slide.box.x - 1),
            std::min(connector_source.rows, slide.box.y1() + 1) - std::max(0, slide.box.y - 1));
        if (box.width > 0 && box.height > 0) {
            connector_source(box).setTo(0);
        }
    }
    std::vector<uint8_t> connector_ink;
    {
        const cv::Mat continuous =
            connector_source.isContinuous() ? connector_source : connector_source.clone();
        connector_ink.assign(continuous.data, continuous.data + continuous.total());
    }
    // tie/slur 连音弧：去纯谱线与符干/梁/尾框后找细弧，两端关联符头；无模型、纯几何。
    detect_connectors(connector_ink, ink_full.cols, ink_full.rows, deg, crop.staff_lines,
                      result.noteheads, result.stems, result.beams, result.flags,
                      options.connectors, result.connectors);
    result.timings.connectors = std::chrono::duration<double, std::milli>(
                                    std::chrono::steady_clock::now() - t_connectors_start)
                                    .count();
}

} // namespace aiaomr::measure::detail::staff
