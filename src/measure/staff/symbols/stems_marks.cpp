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
#include "../marks/accidental_scan.hpp"
#include "../marks/connector_scan.hpp"
#include "../marks/geometry.hpp"
#include "../marks/mark_ink.hpp"
#include "../marks/slide_scan.hpp"
#include "../staff_common.hpp"
#include "../../internal/dot_scan.hpp"
#include "flag_scan.hpp"
#include "stem_scan.hpp"

namespace aiaomr::measure::detail::staff {

namespace {

// 擦除滑线中心线窄带的半宽（deg）：约等于滑线实测墨厚量级，避免削到邻近的 legato 弧。
constexpr double kSlideEraseHalfWidthDeg = 0.5;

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

// 谱面音级（半线距步进）：线上 = 2*line_index，间 = 2*space_index + 1；相邻线/间差 1。
// 只用作“错位二度”的音级判据，不参与音高计算。
int staff_pitch_step(const NoteHead& head) {
    return head.position == NoteHeadPosition::kOnLine ? 2 * head.line_index
                                                      : 2 * head.space_index + 1;
}

// 错位二度候选：两头音级相邻（二度）且横向中心错位不超过一个符头宽（错位二度为避免
// 重叠会分列共享符干两侧，bbox 可重叠/错开至约一个头宽）。是否同和弦仍由符干证据决定。
bool staggered_second_pair(const NoteHead& left, const NoteHead& right) {
    if (std::abs(staff_pitch_step(left) - staff_pitch_step(right)) != 1) {
        return false;
    }
    const double head_width = static_cast<double>(std::max(left.box.width, right.box.width));
    return std::abs(left.cx - right.cx) <= head_width;
}

StemCandidate stem_for_members(const cv::Mat& ink_full, const cv::Mat& ink_rich,
                               const std::vector<NoteHead>& heads, const std::vector<int>& members,
                               double deg, const StaffSymbolOptions::Stems& options) {
    // 与主循环同序：Otsu 找不到时用 hysteresis 重试同一套门。
    StemCandidate candidate = find_stem_for_group(ink_full, heads, members, deg, options);
    if (candidate.length <= 0.0) {
        candidate = find_stem_for_group(ink_rich, heads, members, deg, options);
    }
    return candidate;
}

bool same_stem(const StemCandidate& left, const StemCandidate& right) {
    return left.length > 0.0 && right.length > 0.0 && left.up == right.up &&
           static_cast<int>(std::lround(left.x)) == static_cast<int>(std::lround(right.x));
}

// 错位二度和弦合并：初始同 x 簇只按 cx 容差，这里把相邻两簇在“二度错位 + 共享符干”
// 证据下并成一组。两簇各自已有不同符干（方向不同或 x 不同）时是同 x/近 x 双声部
// （M32 类），保持独立；两簇都无独立符干时要求合并后确实找到共享符干，避免凭空造和弦。
bool can_merge_staggered(const std::vector<int>& group, const std::vector<int>& next,
                         const std::vector<NoteHead>& heads, const cv::Mat& ink_full,
                         const cv::Mat& ink_rich, double deg,
                         const StaffSymbolOptions::Stems& options) {
    bool staggered = false;
    for (const int left : group) {
        for (const int right : next) {
            if (staggered_second_pair(heads[static_cast<std::size_t>(left)],
                                      heads[static_cast<std::size_t>(right)])) {
                staggered = true;
                break;
            }
        }
        if (staggered) {
            break;
        }
    }
    if (!staggered) {
        return false;
    }
    const StemCandidate group_stem =
        stem_for_members(ink_full, ink_rich, heads, group, deg, options);
    const StemCandidate next_stem = stem_for_members(ink_full, ink_rich, heads, next, deg, options);
    if (group_stem.length > 0.0 && next_stem.length > 0.0 && !same_stem(group_stem, next_stem)) {
        return false;
    }
    std::vector<int> combined = group;
    combined.insert(combined.end(), next.begin(), next.end());
    const StemCandidate shared =
        stem_for_members(ink_full, ink_rich, heads, combined, deg, options);
    if (shared.length <= 0.0) {
        return false;
    }
    if (group_stem.length > 0.0 && !same_stem(shared, group_stem)) {
        return false;
    }
    if (next_stem.length > 0.0 && !same_stem(shared, next_stem)) {
        return false;
    }
    return true;
}

// 相邻 x 簇逐个尝试错位二度合并；合并成员按 y 升序（同 stem 的 notehead_indices 按 y，
// 同 x 簇原本即 y 序），未合并簇保持原顺序。合并后组顺序 = 首簇出现顺序。
std::vector<std::vector<int>> merge_staggered_chords(const std::vector<std::vector<int>>& clusters,
                                                     const std::vector<NoteHead>& heads,
                                                     const cv::Mat& ink_full,
                                                     const cv::Mat& ink_rich, double deg,
                                                     const StaffSymbolOptions::Stems& options) {
    std::vector<std::vector<int>> groups;
    for (const std::vector<int>& cluster : clusters) {
        if (!groups.empty() &&
            can_merge_staggered(groups.back(), cluster, heads, ink_full, ink_rich, deg, options)) {
            groups.back().insert(groups.back().end(), cluster.begin(), cluster.end());
            std::sort(groups.back().begin(), groups.back().end(), [&heads](int left, int right) {
                const NoteHead& a = heads[static_cast<std::size_t>(left)];
                const NoteHead& b = heads[static_cast<std::size_t>(right)];
                if (a.cy != b.cy) {
                    return a.cy < b.cy;
                }
                return a.cx < b.cx;
            });
            continue;
        }
        groups.push_back(cluster);
    }
    return groups;
}

void detect_measure_signatures(const cv::Mat& dot_glyph_ink, double deg,
                               const StaffSymbolOptions& options, StaffSymbols& symbols,
                               const std::vector<Accidental>& glyphs) {
    const auto accidentals_start = std::chrono::steady_clock::now();
    associate_accidentals(glyphs, deg, symbols.noteheads, options.accidentals, symbols.accidentals);
    symbols.timings.accidentals = std::chrono::duration<double, std::milli>(
                                      std::chrono::steady_clock::now() - accidentals_start)
                                      .count();

    const auto dots_start = std::chrono::steady_clock::now();
    const std::vector<DotCandidate> dot_candidates =
        collect_dot_candidates_from_ink(dot_glyph_ink, deg, options.dots);
    detect_dots(dot_candidates, deg, symbols.noteheads, symbols.stems, options.dots, symbols.dots);
    symbols.timings.dots =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - dots_start)
            .count();
}

} // namespace

void read_stems_and_marks(const skeleton::MeasureInput& crop, double deg,
                          const StaffSymbolOptions& options, StaffInk& ink, StaffSymbols& result) {
    const cv::Mat& ink_full = ink.ink_full;
    const cv::Mat& ink_rich = ink.ink_rich;
    const std::vector<Accidental>& accidental_glyphs = ink.accidental_glyphs;
    // 所有符头完成之后，才进入符干。和弦按 x 分组；一个 stem 挂组内所有符头。
    // notehead_indices 以 result.noteheads 为下标，避免指向被形状门筛掉的候选。
    const auto t_stems_start = std::chrono::steady_clock::now();
    const std::vector<std::vector<int>> x_clusters =
        group_chord_heads(result.noteheads, options.stems.group_x_tol_deg, deg);
    const std::vector<std::vector<int>> groups = merge_staggered_chords(
        x_clusters, result.noteheads, ink_full, ink_rich, deg, options.stems);
    const auto push_stem = [&](const StemCandidate& candidate, std::vector<int> members) {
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
        stem.notehead_indices = std::move(members);
        stem.confidence = 0.8f;
        result.stems.push_back(std::move(stem));
    };

    for (const std::vector<int>& members : groups) {
        // Otsu 对低对比符干可能只留下上半段；用已算好的 hysteresis 二值图重试同一套 Stems 门，
        // 不合成几何。真实 V 裁片中下半段未过 Otsu 的符干在 hysteresis 图上连续成带。
        StemCandidate candidate =
            find_stem_for_group(ink_full, result.noteheads, members, deg, options.stems);
        if (candidate.length <= 0.0) {
            candidate =
                find_stem_for_group(ink_rich, result.noteheads, members, deg, options.stems);
        }
        if (candidate.length > 0.0) {
            push_stem(candidate, members);
            continue;
        }
        // 同 x 的两个声部各自有独立符干：整组“共干和弦”找不到时，按单个符头再找。
        // 同 x 的另一个符头可能属于另一根方向相反的 stem（m31-33 实测）；也可能两个
        // 符头各自找到同一根 stem（真和弦），按 (x, up) 合并 notehead_indices。
        std::vector<Stem> split_stems;
        for (const int member : members) {
            const std::vector<int> single{member};
            StemCandidate one =
                find_stem_for_group(ink_full, result.noteheads, single, deg, options.stems);
            if (one.length <= 0.0) {
                one = find_stem_for_group(ink_rich, result.noteheads, single, deg, options.stems);
            }
            if (one.length <= 0.0) {
                continue;
            }
            bool merged = false;
            for (Stem& stem : split_stems) {
                if (stem.up == one.up &&
                    static_cast<int>(std::lround(stem.x)) == static_cast<int>(std::lround(one.x))) {
                    stem.notehead_indices.push_back(member);
                    merged = true;
                    break;
                }
            }
            if (!merged) {
                Stem stem;
                const int x = static_cast<int>(std::lround(one.x));
                const int width = std::max(1, static_cast<int>(std::lround(one.width)));
                stem.box = common::Rect{
                    x - width / 2, static_cast<int>(std::lround(one.y_top)), width,
                    std::max(1, static_cast<int>(std::lround(one.y_bottom - one.y_top)))};
                stem.x = static_cast<float>(one.x);
                stem.y_top = static_cast<float>(one.y_top);
                stem.y_bottom = static_cast<float>(one.y_bottom);
                stem.up = one.up;
                stem.length_deg = static_cast<float>(one.length / deg);
                stem.notehead_indices = single;
                stem.confidence = 0.8f;
                split_stems.push_back(std::move(stem));
            }
        }
        for (Stem& stem : split_stems) {
            result.stems.push_back(std::move(stem));
        }
    }
    result.timings.stems =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_stems_start)
            .count();
    // 符干 fallback 是 ink_rich 的最后使用点；横梁/符尾/记号都不再读它。
    ink.ink_rich.release();

    const auto t_beams_start = std::chrono::steady_clock::now();
    if (std::getenv("AIAOMR_DEBUG_BEAM") != nullptr) {
        std::fprintf(stderr, "[cell] index=%d stems=%zu\n", crop.index, result.stems.size());
    }
    detect_beams(ink_full, ink.ink_float, deg, crop.staff_lines, result.stems, options.beams,
                 result.beams);
    result.timings.beams =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_beams_start)
            .count();
    // 浮点墨图只用于横梁灰度剖面分层；之后只剩二进制/字形图。
    ink.ink_float.release();
    const auto t_flags_start = std::chrono::steady_clock::now();
    detect_flags(ink_full, deg, crop.staff_lines, result.stems, options.flags, result.flags,
                 ink.line_mask);
    result.timings.flags =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_flags_start)
            .count();
    // 小节内临时记号（♯/♭/♮）与附点：用预处理字形做关联，附点独立识别。
    detect_measure_signatures(ink.dot_glyph_ink, deg, options, result, accidental_glyphs);
    // 附点字形图与临时记号字形列表到此用完（后续连音弧读的是 clean 图）。
    ink.dot_glyph_ink.release();
    ink.accidental_glyphs.clear();
    // staff 侧滑线先检，再把它从连音弧输入里抹掉：滑线与 slur 常在符头处粘连，
    // 不先分离会把整条弧的连通域撑粗，tie/slur 的厚度/填充率闸会误拒。
    const auto t_connectors_start = std::chrono::steady_clock::now();
    // 弧和滑线共用一次去谱线/符干/梁/尾的 clean，不再各自重建。
    cv::Mat mark_clean = clean_staff_marks(ink_full, crop.staff_lines, result.stems, result.beams,
                                           result.flags, &ink.line_mask);
    // 纯谱线掩码只在 clean_staff_marks 里用一次；之后用不到，提前释放。
    ink.line_mask.release();
    detect_staff_slides(ink_full, mark_clean, deg, result.noteheads, options.slides, result.slides,
                        result.accidentals);
    // 单侧滑线延长是 ink_full 的最后使用点；桥接/擦滑线/连音弧都只用工作副本。
    ink.ink_full.release();
    // 只抹滑线中心线窄带（不再整框擦）：弧常与滑线框重叠/穿过，整框擦会把 V/tenshi 的
    // legato 弧一起删掉。窄带厚度按滑线实测墨厚量级取 0.5deg，避免削到邻近的弧。
    cv::Mat connector_source = std::move(mark_clean); // 移交所有权，省一次整帧 clone
    bridge_stem_gaps(connector_source, result.stems, deg);
    for (const StaffSlide& slide : result.slides) {
        if (slide.points.size() < 2) {
            continue;
        }
        // 只擦 pair 滑线：单侧短斜线不穿过弧，若把弧端误检成的“单侧斜线”也擦掉会切断弧
        // （v4 bar25 的整条 slur 被擦成 5→6/6→7 两段）；单侧候选在弧检测后再按墨迹重合剔除。
        if (slide.from_head < 0 || slide.to_head < 0 || slide.from_head == slide.to_head) {
            continue;
        }
        const int thickness =
            std::max(1, static_cast<int>(std::lround(kSlideEraseHalfWidthDeg * deg)));
        for (std::size_t index = 1; index < slide.points.size(); ++index) {
            const cv::Point from(static_cast<int>(std::lround(slide.points[index - 1].x)),
                                 static_cast<int>(std::lround(slide.points[index - 1].y)));
            const cv::Point to(static_cast<int>(std::lround(slide.points[index].x)),
                               static_cast<int>(std::lround(slide.points[index].y)));
            cv::line(connector_source, from, to, cv::Scalar(0), thickness, cv::LINE_8);
        }
    }
    // 临时记号字形不参与连音弧：贴着弧的 ♯/♮ 会撑粗弧连通域（厚度/轨迹闸误拒），先抹掉。
    for (const Accidental& accidental : result.accidentals) {
        blank_rect(connector_source,
                   expanded(accidental.box, connector_source.cols, connector_source.rows));
    }
    // tie/slur 连音弧：去纯谱线与符干/梁/尾框后找细弧，两端关联符头；无模型、纯几何。
    detect_connectors(std::move(connector_source), deg, result.noteheads, options.connectors,
                      result.connectors);
    // 弧与滑线都检完后融合：tie/slur 弧 → legato_slide；无弧滑线 → shift_slide；
    // 融合消费的弧从 connectors 移除。
    fuse_staff_slide_pairs(result.slides, result.noteheads, deg, result.connectors,
                           result.slide_pairs, result.warnings);
    result.timings.connectors = std::chrono::duration<double, std::milli>(
                                    std::chrono::steady_clock::now() - t_connectors_start)
                                    .count();
}

} // namespace aiaomr::measure::detail::staff
