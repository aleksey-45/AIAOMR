#include "accidental_scan.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

#include "accidental_templates.hpp"
#include "../../internal/rest_glyph.hpp"
#include "../../internal/template_match.hpp"
#include "../staff_common.hpp"

// 小节内临时记号（♯/♭/♮）：先在整个 staff 图里找“像临时记号的字形”（只用于
// 后续关联 + 符头白环豁免），再按“符头左侧 + 音高锚点”关联到符头。
// 关联输出才是 accidentals；预处理找到的字形不直接当结果。
namespace aiaomr::measure::detail::staff {
namespace {

struct ComponentBox {
    common::Rect box;
    int area{0};
};

struct TemplateHit {
    AccidentalKind kind{AccidentalKind::kSharp};
    double coverage{0.0};
    double precision{0.0};
    double score{0.0};
};

bool size_accepted(const ComponentBox& component, double deg,
                   const StaffSymbolOptions::Accidentals& options) {
    const double width_deg = component.box.width / deg;
    const double height_deg = component.box.height / deg;
    if (width_deg < options.width_min_deg || width_deg > options.width_max_deg ||
        height_deg < options.height_min_deg || height_deg > options.height_max_deg) {
        return false;
    }
    if (component.area < options.area_min_deg2 * deg * deg) {
        return false;
    }
    const double aspect = static_cast<double>(component.box.width) /
                          std::max(1, component.box.height);
    return aspect >= options.aspect_min && aspect <= options.aspect_max;
}

TemplateHit match_template(const cv::Mat& binary, const GlyphTemplate& tmpl, AccidentalKind kind,
                           const common::Rect& box) {
    TemplateHit hit;
    hit.kind = kind;
    if (box.width < 3 || box.height < 4) {
        return hit;
    }
    const std::vector<std::vector<uint8_t>> rows =
        templ::resample_template(tmpl.rows, tmpl.width, tmpl.height, box.width, box.height);
    const templ::TemplateScore score = templ::score_at(binary, rows, box.x, box.y);
    hit.coverage = score.coverage;
    hit.precision = score.precision;
    hit.score = score.score;
    return hit;
}

double anchor_y(const common::Rect& box, AccidentalKind kind, double deg,
                const StaffSymbolOptions::Accidentals& options) {
    if (kind == AccidentalKind::kFlat) {
        return static_cast<double>(box.y1()) - options.flat_bottom_offset_deg * deg;
    }
    return box.y + box.height / 2.0;
}

double dy_limit(AccidentalKind kind, const StaffSymbolOptions::Accidentals& options) {
    return kind == AccidentalKind::kFlat ? options.flat_dy_max_deg
                                         : options.notehead_dy_max_deg;
}

// 高/低加线也是一条细横线（不在五线谱线行上，pure_staff_line_mask 不擦）。它会把加线附近的
// ♯/♮ 与符头/符干连成一个大连通块、整块被尺寸闸拒掉（gallery bar76 的 ♯ 就是这样丢的）。
// 这里只擦“长且薄”的横线：长度 >=1.3deg 且竖向厚度 <=2px；♯ 自己的横笔长度只有 ~0.8–1.1deg、
// 厚度更大，不会被误删。
void remove_thin_ledger_lines(cv::Mat& ink, double deg, int max_line_thickness_px) {
    // 长度阈值按 deg 比例（1.3deg）；原 10px 下限改为“防 0”下限 2px（M-74）。
    const int min_len = std::max(2, static_cast<int>(std::lround(1.3 * deg)));
    // 谱线 run 上限用实测线厚；测不到时回退 0.2deg（约 3px@15deg）而不是固定 3px。
    const int fallback_thickness = std::max(1, static_cast<int>(std::lround(0.2 * deg)));
    const int max_thickness = std::max(fallback_thickness, max_line_thickness_px);
    for (int y = 0; y < ink.rows; ++y) {
        uint8_t* row = ink.ptr<uint8_t>(y);
        int x = 0;
        while (x < ink.cols) {
            if (row[x] == 0) {
                ++x;
                continue;
            }
            const int start = x;
            while (x < ink.cols && row[x] != 0) {
                ++x;
            }
            if (x - start < min_len) {
                continue;
            }
            bool thin = true;
            for (int column = start; column < x && thin; ++column) {
                int top = y;
                while (top > 0 && ink.at<uint8_t>(top - 1, column) != 0) {
                    --top;
                }
                int bottom = y;
                while (bottom + 1 < ink.rows && ink.at<uint8_t>(bottom + 1, column) != 0) {
                    ++bottom;
                }
                if (bottom - top + 1 > 2) {
                    thin = false;
                }
            }
            if (thin) {
                for (int column = start; column < x; ++column) {
                    row[column] = 0;
                }
                continue;
            }
            // 加线穿过 ♯/♮ 的笔画时，那一列的竖向 run 会变厚；不能因此整条保留，
            // 否则字形仍与符头/符干连成一块。按列局部判定：薄列擦掉，厚列保留（属于字形）。
            for (int column = start; column < x; ++column) {
                int top = y;
                while (top > 0 && ink.at<uint8_t>(top - 1, column) != 0) {
                    --top;
                }
                int bottom = y;
                while (bottom + 1 < ink.rows && ink.at<uint8_t>(bottom + 1, column) != 0) {
                    ++bottom;
                }
                if (bottom - top + 1 <= max_thickness) {
                    row[column] = 0;
                }
            }
        }
    }
}

}  // namespace

std::vector<Accidental> find_accidental_glyphs(
    const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
    const StaffSymbolOptions::Accidentals& options) {
    std::vector<Accidental> glyphs;
    if (binary.empty() || deg <= 0.0) {
        return glyphs;
    }
    cv::Mat glyph_ink = glyph_ink_without_staff_lines(binary, staff_lines);
    // M-74：复用 task-66 实测线厚（px=0 表示测不到，函数内回退 3px）。
    const StaffLineThickness line_thickness =
        measure_staff_line_thickness_px(binary, staff_lines);
    const StaffLineMaskParams line_params = staff_line_mask_params(line_thickness);
    remove_thin_ledger_lines(glyph_ink, deg, line_params.max_thickness);

    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int count = cv::connectedComponentsWithStats(glyph_ink, labels, stats, centroids, 8,
                                                       CV_32S);
    const rest::RestGlyphTemplate& rest_glyph = rest::eighth_rest_glyph();
    for (int index = 1; index < count; ++index) {
        ComponentBox component;
        component.box = common::Rect{stats.at<int>(index, cv::CC_STAT_LEFT),
                                     stats.at<int>(index, cv::CC_STAT_TOP),
                                     stats.at<int>(index, cv::CC_STAT_WIDTH),
                                     stats.at<int>(index, cv::CC_STAT_HEIGHT)};
        component.area = stats.at<int>(index, cv::CC_STAT_AREA);
        if (!size_accepted(component, deg, options)) {
            continue;
        }
        const TemplateHit sharp =
            match_template(binary, sharp_template(), AccidentalKind::kSharp, component.box);
        const TemplateHit flat =
            match_template(binary, flat_template(), AccidentalKind::kFlat, component.box);
        const TemplateHit natural =
            match_template(binary, natural_template(), AccidentalKind::kNatural, component.box);
        const TemplateHit* top = &sharp;
        for (const TemplateHit* hit : {&flat, &natural}) {
            if (hit->score > top->score) {
                top = hit;
            }
        }
        if (top->coverage < options.coverage_min || top->precision < options.precision_min ||
            top->score < options.score_min) {
            continue;
        }
        double second = 0.0;
        for (const TemplateHit* hit : {&sharp, &flat, &natural}) {
            if (hit != top && hit->score > second) {
                second = hit->score;
            }
        }
        if (top->score - second < options.margin_min) {
            continue;
        }
        // ♭ 与八分休止字形相近：休止模板在同一框内更高分时当休止，不参与符头豁免。
        const std::vector<std::vector<uint8_t>> rest_rows =
            templ::resample_template(rest_glyph.rows, rest_glyph.width, rest_glyph.height,
                                     component.box.width, component.box.height);
        const templ::TemplateScore rest_score =
            templ::score_at(binary, rest_rows, component.box.x, component.box.y);
        if (rest_score.score >= top->score + 0.02) {
            continue;
        }
        Accidental glyph;
        glyph.box = component.box;
        glyph.kind = top->kind;
        glyph.notehead_index = -1;
        glyph.center_x = component.box.x + component.box.width / 2.0f;
        glyph.center_y = component.box.y + component.box.height / 2.0f;
        glyph.confidence = static_cast<float>(top->score);
        glyphs.push_back(glyph);
    }
    std::stable_sort(glyphs.begin(), glyphs.end(),
                     [](const Accidental& left, const Accidental& right) {
                         return left.box.x < right.box.x;
                     });
    return glyphs;
}

void associate_accidentals(const std::vector<Accidental>& glyphs, double deg,
                           std::vector<NoteHead>& noteheads,
                           const StaffSymbolOptions::Accidentals& options,
                           std::vector<Accidental>& accidentals) {
    accidentals.clear();
    if (glyphs.empty() || deg <= 0.0 || noteheads.empty()) {
        return;
    }
    const int left_reach = static_cast<int>(std::lround(options.notehead_dx_max_deg * deg));
    const int right_gap = std::max(1, static_cast<int>(std::lround(0.10 * deg)));
    std::vector<uint8_t> claimed(glyphs.size(), false);
    for (std::size_t head_index = 0; head_index < noteheads.size(); ++head_index) {
        const NoteHead& head = noteheads[head_index];
        if (head.accidental.has_value()) {
            continue;
        }
        const int x1 = static_cast<int>(std::floor(head.cx)) - right_gap;
        const int far_limit = x1 - left_reach;
        double best_score = 0.0;
        std::size_t best_index = glyphs.size();
        for (std::size_t glyph_index = 0; glyph_index < glyphs.size(); ++glyph_index) {
            const Accidental& glyph = glyphs[glyph_index];
            if (claimed[glyph_index]) {
                continue;
            }
            // 只在符头左侧：字形整块在符头右侧边界内，右缘离符头不超过 left_reach。
            if (glyph.box.x1() > x1 || glyph.box.x1() < far_limit) {
                continue;
            }
            if (rect_overlap_ratio(glyph.box, head.box) >= options.notehead_overlap_max) {
                continue;
            }
            const double anchor = anchor_y(glyph.box, glyph.kind, deg, options);
            if (std::abs(anchor - head.cy) > dy_limit(glyph.kind, options) * deg) {
                continue;
            }
            // 跨音符保护：候选与本符头之间若有别的符头且音高也匹配，则它属于更近的符头。
            bool belongs_to_closer = false;
            for (const NoteHead& other : noteheads) {
                if (other.cx > static_cast<float>(glyph.box.x1()) + 1.0f &&
                    other.cx < head.cx - 1.0f &&
                    std::abs(anchor - other.cy) <= dy_limit(glyph.kind, options) * deg) {
                    belongs_to_closer = true;
                    break;
                }
            }
            if (belongs_to_closer) {
                continue;
            }
            if (glyph.confidence > best_score) {
                best_score = glyph.confidence;
                best_index = glyph_index;
            }
        }
        if (best_index == glyphs.size()) {
            continue;
        }
        claimed[best_index] = true;
        Accidental accidental = glyphs[best_index];
        accidental.notehead_index = static_cast<int>(head_index);
        accidentals.push_back(accidental);
        noteheads[head_index].accidental = accidental.kind;
    }
    std::stable_sort(accidentals.begin(), accidentals.end(),
                     [](const Accidental& left, const Accidental& right) {
                         return left.box.x < right.box.x;
                     });
    // 小节线旁的整列记号按调号排除：紧贴小节线（<=5deg）且成列或离符头远，
    // 不是小节内记号。单个且贴符头的仍保留（第一拍临时记号）。
    const int key_zone = static_cast<int>(std::lround(5.0 * deg));
    std::vector<std::size_t> left_zone;
    for (std::size_t index = 0; index < accidentals.size(); ++index) {
        if (accidentals[index].box.x1() <= key_zone) {
            left_zone.push_back(index);
        }
    }
    std::vector<Accidental> kept;
    for (const Accidental& accidental : accidentals) {
        if (accidental.box.x1() <= key_zone) {
            const NoteHead& head =
                noteheads[static_cast<std::size_t>(accidental.notehead_index)];
            const bool chain = left_zone.size() >= 2;
            const bool far =
                static_cast<double>(head.cx) - static_cast<double>(accidental.box.x1()) >
                2.5 * deg;
            if (chain || far) {
                if (head.accidental.has_value()) {
                    noteheads[static_cast<std::size_t>(accidental.notehead_index)]
                        .accidental.reset();
                }
                continue;
            }
        }
        kept.push_back(accidental);
    }
    accidentals = std::move(kept);
}

}  // namespace aiaomr::measure::detail::staff
