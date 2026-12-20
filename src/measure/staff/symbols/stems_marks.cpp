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

// 和弦按 x 分组：输入 heads 必须已按 cx 非降序排列（同 cx 按 cy，由 refine_noteheads 保证）。
// 排序后新组一旦在末尾建立，旧组与后续 x 只会更远、不再命中；故只比当前组末成员即可
// 等价替代旧 first-fit。输出组顺序 = 首成员出现顺序；组内下标升序（与旧 first-fit 一致）。
std::vector<std::vector<int>> group_chord_heads(const std::vector<NoteHead>& heads,
                                                double group_x_tol_deg, double deg) {
    const double tol = group_x_tol_deg * deg;
    std::vector<std::vector<int>> groups;
    float group_last_cx = 0.0f;
    for (std::size_t i = 0; i < heads.size(); ++i) {
        const bool joins_group = !groups.empty() && std::abs(heads[i].cx - group_last_cx) <= tol;
        if (!joins_group) {
            groups.push_back({});
        }
        groups.back().push_back(static_cast<int>(i));
        group_last_cx = heads[i].cx;
    }
    return groups;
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
    const std::vector<std::vector<int>> groups =
        group_chord_heads(result.noteheads, options.stems.group_x_tol_deg, deg);

    for (const std::vector<int>& members : groups) {
        // Otsu 对低对比符干可能只留下上半段；用已算好的 hysteresis 二值图重试同一套 Stems 门，
        // 不合成几何。真实 V 裁片中下半段未过 Otsu 的符干在 hysteresis 图上连续成带。
        StemCandidate candidate =
            find_stem_for_group(ink_full, result.noteheads, members, deg, options.stems);
        if (candidate.length <= 0.0) {
            candidate =
                find_stem_for_group(ink_rich, result.noteheads, members, deg, options.stems);
        }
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
