// M3c 编排：五线谱节奏几何。只读节奏（符头/符干/符尾/横梁/休止/附点/连音弧的几何），
// 不读五线谱音高、不接 TAB。顺序：二值化/擦线 -> 符头/休止/符干候选 -> 交叉裁决 ->
// 附着/横梁/符尾/附点/连音弧 -> 事件装配（rhythm_assemble.cpp）。
// 判不准返回 Abstain，明确不支持的记谱返回 Unsupported，不硬读（不补音、不猜时值）。
#include "rhythm.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "internal/rhythm_raster.hpp"
#include "rhythm_internal.hpp"

namespace aiaomr::measure {
namespace detail {
namespace {

namespace rt = rhythm;

using common::Rect;

common::Error measure_failed(std::string message) {
    return common::make_error(common::ErrorCode::kMeasureFailed,
                              "measure: " + std::move(message));
}

// 同 x 附近两支方向相反的符干且都有符头 = 多声部（明确不支持，不硬读成单声部）。
bool detect_multi_voice(const std::vector<StemCandidate>& stems, double deg) {
    for (std::size_t first = 0; first < stems.size(); ++first) {
        for (std::size_t second = first + 1; second < stems.size(); ++second) {
            if (stems[second].x - stems[first].x > rt::kMultiVoiceDxDeg * deg) {
                break;
            }
            if (stems[first].heads.empty() || stems[second].heads.empty() ||
                !stems[first].direction_known || !stems[second].direction_known) {
                continue;
            }
            if (stems[first].direction_up != stems[second].direction_up) {
                return true;
            }
        }
    }
    return false;
}

// 倚音斜线：靠近已附着符头的细直短斜线（装饰斜线）。符尾钩在自由端、离符头远，不会误判。
bool detect_grace_slash(const rt::BinaryImage& no_lines, const StaffContext& staff,
                        const std::vector<HeadCandidate>& heads,
                        const std::vector<StemCandidate>& stems) {
    std::vector<rt::Component> components = rt::connected_components(no_lines, staff.stem_band);
    for (const rt::Component& component : components) {
        if (component.area < 6) {
            continue;
        }
        const double width = static_cast<double>(component.width());
        const double height = static_cast<double>(component.height());
        const double diagonal = std::sqrt(width * width + height * height) / staff.deg;
        if (diagonal < rt::kGraceSlashMinLengthDeg || diagonal > rt::kGraceSlashMaxLengthDeg) {
            continue;
        }
        const double thickness =
            static_cast<double>(component.area) / std::max(1.0, std::hypot(width, height));
        if (thickness > rt::kGraceSlashMaxThicknessDeg * staff.deg) {
            continue;
        }
        // 主轴方向：像素协方差的主方向；细直斜线是唯一主成分。
        double mean_x = 0.0;
        double mean_y = 0.0;
        for (int y = 0; y < component.height(); ++y) {
            for (int x = 0; x < component.width(); ++x) {
                if (component.at(component.x0 + x, component.y0 + y) != 0) {
                    mean_x += static_cast<double>(x);
                    mean_y += static_cast<double>(y);
                }
            }
        }
        mean_x /= static_cast<double>(component.area);
        mean_y /= static_cast<double>(component.area);
        double cov_xx = 0.0;
        double cov_yy = 0.0;
        double cov_xy = 0.0;
        for (int y = 0; y < component.height(); ++y) {
            for (int x = 0; x < component.width(); ++x) {
                if (component.at(component.x0 + x, component.y0 + y) == 0) {
                    continue;
                }
                const double dx = static_cast<double>(x) - mean_x;
                const double dy = static_cast<double>(y) - mean_y;
                cov_xx += dx * dx;
                cov_yy += dy * dy;
                cov_xy += dx * dy;
            }
        }
        const double angle =
            0.5 * std::atan2(2.0 * cov_xy, cov_xx - cov_yy) * 180.0 / std::acos(-1.0);
        if (std::abs(angle) < rt::kGraceSlashAngleMinDeg ||
            std::abs(angle) > rt::kGraceSlashAngleMaxDeg) {
            continue;
        }
        const double slash_x = static_cast<double>(component.x0 + component.x1) / 2.0;
        const double slash_y = static_cast<double>(component.y0 + component.y1) / 2.0;
        for (const StemCandidate& stem : stems) {
            if (stem.heads.empty() || std::abs(slash_x - stem.x) > 1.2 * staff.deg) {
                continue;
            }
            for (const int head_index : stem.heads) {
                const double head_y =
                    rect_center_y(heads[static_cast<std::size_t>(head_index)].box);
                if (std::abs(slash_y - head_y) <= 1.6 * staff.deg) {
                    return true;
                }
            }
        }
    }
    return false;
}

// 该符头几何上会被某根符干附着（与 attach_heads 同一口径，用于裁决前预判）。
bool head_touches_stem(const HeadCandidate& head, const std::vector<StemCandidate>& stems,
                       const StaffContext& staff) {
    const double head_x = rect_center_x(head.box);
    const double head_y = rect_center_y(head.box);
    const double attach_dx = rt::kStemAttachDxDeg * staff.deg;
    const double attach_dy = rt::kStemAttachDyDeg * staff.deg;
    for (const StemCandidate& stem : stems) {
        if (std::abs(stem.x - head_x) <= attach_dx && head_y >= static_cast<double>(stem.top) -
                                                                    attach_dy &&
            head_y <= static_cast<double>(stem.bottom) + attach_dy) {
            return true;
        }
    }
    return false;
}

bool overlaps_any(const Rect& box, const std::vector<RestCandidate>& rests) {
    for (const RestCandidate& rest : rests) {
        if (rects_intersect(box, rest.box)) {
            return true;
        }
    }
    return false;
}

// 符头/休止交叉裁决：真正带符干的符头、宽度达到全音符口径的空心符头优先；其余休止优先
// （八分休止的字形比任何符头都窄）。谱表外侧无符干的"符头"是印刷小节号/计数大字。
void resolve_head_rest_candidates(std::vector<HeadCandidate>& heads,
                                  std::vector<RestCandidate>& rests,
                                  const std::vector<StemCandidate>& stems,
                                  const StaffContext& staff) {
    std::vector<RestCandidate> kept_rests;
    kept_rests.reserve(rests.size());
    for (const RestCandidate& rest : rests) {
        bool strong_head = false;
        if (rest.ambiguous) {
            for (const HeadCandidate& head : heads) {
                if (!rects_intersect(head.box, rest.box)) {
                    continue;
                }
                const bool attached = head_touches_stem(head, stems, staff);
                const bool whole_like =
                    !head.filled &&
                    static_cast<double>(head.box.width) >= rt::kHeadWholeWidthDeg * staff.deg;
                if (attached || whole_like) {
                    strong_head = true;
                    break;
                }
            }
        }
        if (!strong_head) {
            kept_rests.push_back(rest);
        }
    }
    rests = std::move(kept_rests);

    const double outside_top = staff.lines.front() - rt::kRestInsidePadDeg * staff.deg;
    const double outside_bottom = staff.lines.back() + rt::kRestInsidePadDeg * staff.deg;
    std::vector<HeadCandidate> resolved;
    resolved.reserve(heads.size());
    for (const HeadCandidate& head : heads) {
        if (overlaps_any(head.box, rests)) {
            continue;
        }
        const bool outside_staff = static_cast<double>(head.box.y1()) <= outside_top ||
                                   static_cast<double>(head.box.y) >= outside_bottom;
        if (outside_staff && !head_touches_stem(head, stems, staff)) {
            continue;
        }
        resolved.push_back(head);
    }
    heads = std::move(resolved);
}

rt::BinaryImage binarize_without_staff_lines(const common::Image& image,
                                             const StaffContext& staff) {
    const rt::GrayImage gray = rt::to_gray(image);
    rt::BinaryImage binary = rt::binarize(gray, rt::otsu_cut(gray));
    const int line_pad = px_of(rt::kStaffLineErasePadDeg, staff.deg);
    for (const double line : staff.lines) {
        const int row = round_to_int(line);
        rt::erase_rows(binary, row - line_pad, row + line_pad + 1);
    }
    return binary;
}

}  // namespace

}  // namespace detail

Result<RhythmReport> detect_rhythm(const common::Image& image,
                                   const std::vector<float>& staff_lines, float deg,
                                   const MeasureContext& context, const ReadOptions& options) {
    if (image.empty()) {
        return detail::measure_failed("empty crop image");
    }
    if (const auto valid = common::validate_image(image); !valid) {
        return detail::measure_failed("invalid crop image: " + valid.error().message);
    }
    if (!(deg > 0.0f)) {
        return detail::measure_failed("invalid deg for rhythm detection");
    }
    if (staff_lines.size() != 5) {
        return detail::measure_failed("staff_lines must have exactly 5 lines");
    }
    for (std::size_t index = 1; index < staff_lines.size(); ++index) {
        if (!(staff_lines[index] > staff_lines[index - 1])) {
            return detail::measure_failed("staff_lines must be strictly increasing");
        }
    }
    if (context.ticks_per_beat <= 0 || context.beats_per_measure <= 0) {
        return detail::measure_failed("invalid measure context");
    }

    const detail::StaffContext staff =
        detail::make_staff_context(image, staff_lines, deg, context, options);
    const detail::rhythm::BinaryImage no_lines = detail::binarize_without_staff_lines(image, staff);

    std::vector<detail::HeadCandidate> heads = detail::detect_heads(no_lines, staff);
    std::vector<detail::RestCandidate> rests = detail::detect_rests(no_lines, staff);
    std::vector<detail::StemCandidate> stems = detail::detect_stems(no_lines, staff);
    detail::resolve_head_rest_candidates(heads, rests, stems, staff);
    detail::attach_heads(heads, stems, staff);
    const std::vector<detail::BeamSegment> beams = detail::detect_beams(no_lines, staff, stems);
    detail::assign_beam_layers(stems, beams, staff);
    detail::detect_flags(no_lines, staff, stems);
    // 长竖线（>6 格）没有符头/横梁/符尾证据的：不是符干，删掉（避免假事件）。
    {
        const double max_length = detail::rhythm::kStemLengthMaxDeg * staff.deg;
        std::vector<detail::StemCandidate> kept;
        kept.reserve(stems.size());
        for (detail::StemCandidate& stem : stems) {
            const double length = static_cast<double>(stem.bottom - stem.top + 1);
            if (length <= max_length || !stem.heads.empty() || stem.beamed ||
                stem.flag_hooks > 0) {
                kept.push_back(std::move(stem));
            }
        }
        stems = std::move(kept);
    }
    const std::vector<detail::DotCandidate> dots =
        detail::detect_dots(no_lines, staff, heads, rests, stems, beams);

    const bool multi_voice = detail::detect_multi_voice(stems, staff.deg);
    const bool grace = detail::detect_grace_slash(no_lines, staff, heads, stems);
    std::vector<Evidence> slur_evidence;
    const std::vector<detail::TieCandidate> ties =
        detail::detect_tie_candidates(no_lines, staff, heads, slur_evidence);
    return detail::assemble_rhythm(staff, heads, rests, stems, beams, dots, ties,
                                   std::move(slur_evidence), multi_voice, grace);
}

}  // namespace aiaomr::measure
