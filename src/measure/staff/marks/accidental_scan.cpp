#include "accidental_scan.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

#include "aiaomr/common/glyph_match/clef_acc_match.hpp"
#include "../../internal/rest_glyph.hpp"
#include "../staff_common.hpp"

// 小节内临时记号（♯/♭/♮）：先在整个 staff 图里找“像临时记号的字形”（只用于
// 后续关联 + 符头白环豁免），再按“符头左侧 + 音高锚点”关联到符头。
// 关联输出才是 accidentals；预处理找到的字形不直接当结果。
namespace aiaomr::measure::detail::staff {
namespace {

namespace gm = aiaomr::common::glyph_match;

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

// 擦细加线时记录被清零的像素（含原值），函数返回前恢复：调用方的字形墨图是借用的工作图，
// 附点仍要用未擦版本，避免为此再整帧 clone 一份。
struct ErasedPixel {
    int y{0};
    int x{0};
    uint8_t value{0};
};

// BLSME 临时记号模板门（T22，2026-12-23）：初值来自 T01 合成验证集（BLSME 5 字体×5 尺度×
// mild 条件 clean/noise/blur_08/dilate/jpeg/rotate；LOO held-out-font 是未见字体下界；
// erode/blur_15 等 stress 不作门校准依据）。T24 负责 measured/derivation 登记与 freeze。
// proposal 只做召回：closed moderate 正样本 proposal 最低 coverage .660 / precision .734 /
// F1 .714（flat .660、natural .734/.714），故取 .60/.65/.68。
constexpr double kAccidentalProposalMinCoverage = 0.60;
constexpr double kAccidentalProposalMinPrecision = 0.65;
constexpr double kAccidentalProposalMinScore = 0.68;
// verify 全原型取 max：LOO mild 正样本最低 coverage .811（flat）/ precision .858（natural）/
// F1 .874（flat）/ top-vs-second margin .031（natural）；取 .80/.80/.85/.025。
// 旧值 .82/.78/.86/.02 不复用；真实页无 synthetic 同分布，只做回归与失败分析。
constexpr double kAccidentalVerifyMinCoverage = 0.80;
constexpr double kAccidentalVerifyMinPrecision = 0.80;
constexpr double kAccidentalVerifyMinScore = 0.85;
constexpr double kAccidentalVerifyMinMargin = 0.025;
// 保留旧 ♭/八分休止复判：rest 模板分 ≥ top + .02 时当休止。T01 硬负：flat 银行在
// eighth-rest 上 F1 ≤ .525，同条件 flat 正样本 ≥ .940；新门已能分开，复判仍作形状保护。
constexpr double kAccidentalRestOutscoreMargin = 0.02;

// T22：T01 银行 5 原型顺序 sharp(1)/flat(2)/natural(2)；与 kAccidentalCandidateKinds 同步。
constexpr std::array<AccidentalKind, 3> kAccidentalKindByCandidate = {
    AccidentalKind::kSharp, AccidentalKind::kFlat, AccidentalKind::kNatural};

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
    const double aspect =
        static_cast<double>(component.box.width) / std::max(1, component.box.height);
    return aspect >= options.aspect_min && aspect <= options.aspect_max;
}

gm::BinaryImageView binary_view(const cv::Mat& binary) {
    return gm::BinaryImageView{binary.ptr<std::uint8_t>(), binary.cols, binary.rows,
                               static_cast<int>(binary.step)};
}

// 原型按 deg 锁定尺寸（不再拉伸到候选 bbox）；候选 bbox 只提供字形中心。
TemplateHit score_prototype(const gm::BinaryImageView& binary, const gm::BinaryTemplate& tmpl,
                            AccidentalKind kind, const common::Rect& box) {
    TemplateHit hit;
    hit.kind = kind;
    if (box.width < 3 || box.height < 4 || tmpl.empty() || tmpl.width > binary.width ||
        tmpl.height > binary.height) {
        return hit;
    }
    const int tx =
        std::clamp(static_cast<int>(std::lround(box.x + box.width / 2.0 - tmpl.width / 2.0)), 0,
                   binary.width - tmpl.width);
    const int ty =
        std::clamp(static_cast<int>(std::lround(box.y + box.height / 2.0 - tmpl.height / 2.0)), 0,
                   binary.height - tmpl.height);
    const gm::TemplateScore score = gm::score_binary_at(binary, tmpl, tx, ty);
    hit.coverage = score.coverage;
    hit.precision = score.precision;
    hit.score = score.score;
    return hit;
}

bool proposal_passes(const TemplateHit& hit) {
    return hit.coverage >= kAccidentalProposalMinCoverage &&
           hit.precision >= kAccidentalProposalMinPrecision &&
           hit.score >= kAccidentalProposalMinScore;
}

bool verify_passes(const TemplateHit& hit) {
    return hit.coverage >= kAccidentalVerifyMinCoverage &&
           hit.precision >= kAccidentalVerifyMinPrecision && hit.score >= kAccidentalVerifyMinScore;
}

double anchor_y(const common::Rect& box, AccidentalKind kind, double deg,
                const StaffSymbolOptions::Accidentals& options) {
    if (kind == AccidentalKind::kFlat) {
        return static_cast<double>(box.y1()) - options.flat_bottom_offset_deg * deg;
    }
    return box.y + box.height / 2.0;
}

double dy_limit(AccidentalKind kind, const StaffSymbolOptions::Accidentals& options) {
    return kind == AccidentalKind::kFlat ? options.flat_dy_max_deg : options.notehead_dy_max_deg;
}

// 高/低加线也是一条细横线（不在五线谱线行上，pure_staff_line_mask 不擦）。它会把加线附近的
// ♯/♮ 与符头/符干连成一个大连通块、整块被尺寸闸拒掉（gallery bar76 的 ♯ 就是这样丢的）。
// 这里只擦“长且薄”的横线：长度 >=1.3deg 且竖向厚度 <=2px；♯ 自己的横笔长度只有 ~0.8–1.1deg、
// 厚度更大，不会被误删。
void remove_thin_ledger_lines(cv::Mat& ink, double deg, int max_line_thickness_px,
                              std::vector<ErasedPixel>& erased) {
    // 长度阈值按 deg 比例（1.3deg）；原 10px 下限改为“防 0”下限 2px（M-74）。
    const int min_len = std::max(2, static_cast<int>(std::lround(1.3 * deg)));
    // 谱线 run 上限用实测线厚；测不到时回退 0.2deg（约 3px@15deg）而不是固定 3px。
    const int fallback_thickness = std::max(1, static_cast<int>(std::lround(0.2 * deg)));
    const int max_thickness = std::max(fallback_thickness, max_line_thickness_px);
    const int walk_limit = std::max(2, max_thickness);
    std::vector<uint8_t> removable;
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
            // 加线穿过 ♯/♮ 的笔画时，那一列的竖向 run 会变厚；不能因此整条保留，
            // 否则字形仍与符头/符干连成一块。按列局部判定：薄列擦掉，厚列保留（属于字形）。
            // 只需判定“<=2（整体薄）”与“<=max_thickness（该列薄）”，走到上限即可停。
            removable.assign(static_cast<std::size_t>(x - start), 0);
            bool all_thin = true;
            for (int column = start; column < x; ++column) {
                int count = 1;
                for (int top = y - 1;
                     top >= 0 && count <= walk_limit && ink.at<uint8_t>(top, column) != 0; --top) {
                    ++count;
                }
                for (int bottom = y + 1; bottom < ink.rows && count <= walk_limit &&
                                         ink.at<uint8_t>(bottom, column) != 0;
                     ++bottom) {
                    ++count;
                }
                if (count > 2) {
                    all_thin = false;
                }
                removable[static_cast<std::size_t>(column - start)] =
                    count <= max_thickness ? 1 : 0;
            }
            for (int column = start; column < x; ++column) {
                if (all_thin || removable[static_cast<std::size_t>(column - start)] != 0) {
                    erased.push_back(ErasedPixel{y, column, row[column]});
                    row[column] = 0;
                }
            }
        }
    }
}

} // namespace

std::vector<Accidental> find_accidental_glyphs(const cv::Mat& binary, cv::Mat& glyph_ink,
                                               double deg, int max_line_thickness_px,
                                               const StaffSymbolOptions::Accidentals& options) {
    std::vector<Accidental> glyphs;
    if (binary.empty() || deg <= 0.0) {
        return glyphs;
    }
    std::vector<ErasedPixel> erased;
    remove_thin_ledger_lines(glyph_ink, deg, max_line_thickness_px, erased);
    // 作用域退出（含提前 return）时恢复被擦像素：调用方图保持原样，后续附点读未擦版本。
    struct RestoreErased {
        cv::Mat& ink;
        const std::vector<ErasedPixel>& pixels;
        ~RestoreErased() {
            for (const ErasedPixel& pixel : pixels) {
                ink.at<uint8_t>(pixel.y, pixel.x) = pixel.value;
            }
        }
    } restore{glyph_ink, erased};

    // 连通域只需覆盖有墨的紧 bbox；空白边距不产生组件，裁掉后组件顺序/坐标不变。
    const common::Rect ink_bounds = ink_bounding_rect(glyph_ink);
    if (ink_bounds.empty()) {
        return glyphs;
    }
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const cv::Rect roi(ink_bounds.x, ink_bounds.y, ink_bounds.width, ink_bounds.height);
    const int count =
        cv::connectedComponentsWithStats(glyph_ink(roi), labels, stats, centroids, 8, CV_32S);
    const auto bank = gm::clef_acc_binary_prototypes_for_deg(deg);
    if (bank.empty()) {
        return glyphs;
    }
    const gm::BinaryImageView binary_image = binary_view(binary);
    for (int index = 1; index < count; ++index) {
        ComponentBox component;
        component.box = common::Rect{ink_bounds.x + stats.at<int>(index, cv::CC_STAT_LEFT),
                                     ink_bounds.y + stats.at<int>(index, cv::CC_STAT_TOP),
                                     stats.at<int>(index, cv::CC_STAT_WIDTH),
                                     stats.at<int>(index, cv::CC_STAT_HEIGHT)};
        component.area = stats.at<int>(index, cv::CC_STAT_AREA);
        if (!size_accepted(component, deg, options)) {
            continue;
        }
        // BLSME 5 原型：每类 proposal（0 号）先做召回初筛，再对同类全部原型取 max verify；
        // 跨候选 kind 取 top/second 得 margin（sharp 1 / flat 2 / natural 2）。
        static_assert(gm::kAccidentalCandidateKinds.size() == kAccidentalKindByCandidate.size());
        constexpr std::size_t kNoKind = gm::kAccidentalCandidateKinds.size();
        std::array<TemplateHit, kNoKind> kind_hits{};
        std::array<bool, kNoKind> kind_active{};
        for (std::size_t candidate = 0; candidate < kNoKind; ++candidate) {
            const gm::ClefAccKind kind = gm::kAccidentalCandidateKinds[candidate];
            const AccidentalKind accidental_kind = kAccidentalKindByCandidate[candidate];
            const int begin = common::glyph_templates::clef_acc_kind_begin(kind);
            const int prototype_count = common::glyph_templates::clef_acc_kind_count(kind);
            if (prototype_count <= 0) {
                continue;
            }
            TemplateHit best = score_prototype(binary_image, bank[static_cast<std::size_t>(begin)],
                                               accidental_kind, component.box);
            if (!proposal_passes(best)) {
                continue;
            }
            for (int offset = 1; offset < prototype_count; ++offset) {
                const TemplateHit hit =
                    score_prototype(binary_image, bank[static_cast<std::size_t>(begin + offset)],
                                    accidental_kind, component.box);
                if (hit.score > best.score) {
                    best = hit;
                }
            }
            kind_hits[candidate] = best;
            kind_active[candidate] = true;
        }
        std::size_t top_index = kNoKind;
        std::size_t second_index = kNoKind;
        for (std::size_t candidate = 0; candidate < kNoKind; ++candidate) {
            if (!kind_active[candidate]) {
                continue;
            }
            if (top_index == kNoKind || kind_hits[candidate].score > kind_hits[top_index].score) {
                second_index = top_index;
                top_index = candidate;
            } else if (second_index == kNoKind ||
                       kind_hits[candidate].score > kind_hits[second_index].score) {
                second_index = candidate;
            }
        }
        if (top_index == kNoKind) {
            continue;
        }
        const TemplateHit& top = kind_hits[top_index];
        if (!verify_passes(top)) {
            continue;
        }
        const double second = second_index == kNoKind ? 0.0 : kind_hits[second_index].score;
        if (top.score - second < kAccidentalVerifyMinMargin) {
            continue;
        }
        // ♭ 与八分休止字形相近：休止模板按同一 deg 锁定尺寸、按中心对齐比较，不拉伸到框。
        const gm::BinaryTemplate& rest_tmpl = rest::eighth_rest_template_for_deg(deg);
        if (!rest_tmpl.empty() && rest_tmpl.width <= binary_image.width &&
            rest_tmpl.height <= binary_image.height) {
            const int rx = std::clamp(
                static_cast<int>(std::lround(component.box.x + component.box.width / 2.0 -
                                             rest_tmpl.width / 2.0)),
                0, binary_image.width - rest_tmpl.width);
            const int ry = std::clamp(
                static_cast<int>(std::lround(component.box.y + component.box.height / 2.0 -
                                             rest_tmpl.height / 2.0)),
                0, binary_image.height - rest_tmpl.height);
            const gm::TemplateScore rest_score =
                gm::score_binary_at(binary_image, rest_tmpl, rx, ry);
            if (rest_score.score >= top.score + kAccidentalRestOutscoreMargin) {
                continue;
            }
        }
        Accidental glyph;
        glyph.box = component.box;
        glyph.kind = top.kind;
        glyph.notehead_index = -1;
        glyph.center_x = component.box.x + component.box.width / 2.0f;
        glyph.center_y = component.box.y + component.box.height / 2.0f;
        glyph.confidence = static_cast<float>(top.score);
        glyphs.push_back(glyph);
    }
    std::stable_sort(
        glyphs.begin(), glyphs.end(),
        [](const Accidental& left, const Accidental& right) { return left.box.x < right.box.x; });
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
    std::stable_sort(
        accidentals.begin(), accidentals.end(),
        [](const Accidental& left, const Accidental& right) { return left.box.x < right.box.x; });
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
            const NoteHead& head = noteheads[static_cast<std::size_t>(accidental.notehead_index)];
            const bool chain = left_zone.size() >= 2;
            const bool far =
                static_cast<double>(head.cx) - static_cast<double>(accidental.box.x1()) > 2.5 * deg;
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

} // namespace aiaomr::measure::detail::staff
