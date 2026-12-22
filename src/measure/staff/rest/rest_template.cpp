#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

#include "rest_decision.hpp"
#include "rest_template_data.inc"
#include "../../internal/rest_glyph.hpp"
#include "../../internal/template_match.hpp"
#include "../rest_internal.hpp"

// measure/staff：休止符模板路径（BLSME 统计原型）。模板是“纯谱线像素已擦、字形跨线厚笔保留”
// 的真实字形；目标用原始二值（不擦谱线），1px 容差内做形状评分。初筛每类 1 个 proposal，
// 候选再对同类 2–3 个原型复核取最高分；quarter/eighth/16th/32nd 都由这里产出。

namespace aiaomr::measure::detail::rest {

namespace {

std::array<RestGlyphTemplate, blsme::kRestPrototypeCount> make_rest_bank() {
    // compact 导出是 flat row-major；resample/score 仍按 rows[sy][sx] 索引，这里把每原型
    // 切成持久行指针（行宽=width，无 NUL 需求）。row_storage 与 kBank 同生命周期。
    static std::array<std::vector<const char*>, blsme::kRestPrototypeCount> row_storage;
    std::array<RestGlyphTemplate, blsme::kRestPrototypeCount> bank{};
    for (std::size_t index = 0; index < bank.size(); ++index) {
        const blsme::RestPrototypeRecord& record = blsme::kRestPrototypes[index];
        std::vector<const char*>& rows = row_storage[index];
        rows.resize(static_cast<std::size_t>(record.height));
        for (int y = 0; y < record.height; ++y) {
            rows[static_cast<std::size_t>(y)] = record.data + y * record.width;
        }
        bank[index] = RestGlyphTemplate{record.width, record.height, rows.data()};
    }
    return bank;
}

} // namespace

std::span<const RestGlyphTemplate> rest_prototypes(RestKind kind) {
    static const std::array<RestGlyphTemplate, blsme::kRestPrototypeCount> kBank = make_rest_bank();
    const std::span<const RestGlyphTemplate> bank(kBank);
    switch (kind) {
    case RestKind::kQuarter:
        return bank.subspan(blsme::kQuarterRestBegin, blsme::kQuarterRestCount);
    case RestKind::kEighth:
        return bank.subspan(blsme::kEighthRestBegin, blsme::kEighthRestCount);
    case RestKind::kSixteenth:
        return bank.subspan(blsme::kSixteenthRestBegin, blsme::kSixteenthRestCount);
    case RestKind::kThirtySecond:
        return bank.subspan(blsme::kThirtySecondRestBegin, blsme::kThirtySecondRestCount);
    default:
        return {};
    }
}

const RestGlyphTemplate& eighth_rest_glyph() {
    // marks/accidental_scan 兼容：eighth proposal（库内第一原型的紧 bbox 行）。
    return rest_prototypes(RestKind::kEighth).front();
}

namespace {

// 形状门（coverage / precision / score，均 0..1）：proposal 只负责召回，必须比 verify 松。
// 16/32 整字形跨 2–4 条谱线，precision/score 档低于 quarter/eighth；但 16/32 的 coverage
// 单列 ≥0.90：低 scale/旋转下被截断的 16th 假命中 0.851–0.884，5 单元真 16/32 最低 0.922。
// BLSME 的 eighth 原型在低 DPI×1.40（deg20）的真 8th 上 score 0.8756–0.878 / precision
// 0.779–0.783（旧 GP8 模板 0.885–0.891）；eighth 单独复核门取 0.873/0.775：低于真 8th 观测
// 下界，且拒绝同低 DPI 条件新增的假 8th（score 0.8709）；真 8th 其余 score ≥0.88。
constexpr double kRestProposalMinCoverage = 0.80;
constexpr double kRestProposalMinPrecisionRatio = 0.62;
constexpr double kRestProposalMinScore = 0.78;
constexpr double kRestVerifyMinCoverage = 0.85;
constexpr double kRestVerifyMinPrecisionRatio = 0.78;
constexpr double kRestVerifyMinScore = 0.88;
constexpr double kRestEighthVerifyMinPrecisionRatio = 0.775;
constexpr double kRestEighthVerifyMinScore = 0.873;
constexpr double kRestShortVerifyMinCoverage = 0.90;
constexpr double kRestShortVerifyMinPrecisionRatio = 0.66;
constexpr double kRestShortVerifyMinScore = 0.80;
constexpr templ::ShapeGate kRestProposalGate{kRestProposalMinCoverage,
                                             kRestProposalMinPrecisionRatio, kRestProposalMinScore};
constexpr templ::ShapeGate kRestVerifyGate{kRestVerifyMinCoverage, kRestVerifyMinPrecisionRatio,
                                           kRestVerifyMinScore};
constexpr templ::ShapeGate kRestEighthVerifyGate{
    kRestVerifyMinCoverage, kRestEighthVerifyMinPrecisionRatio, kRestEighthVerifyMinScore};
constexpr templ::ShapeGate kRestShortVerifyGate{
    kRestShortVerifyMinCoverage, kRestShortVerifyMinPrecisionRatio, kRestShortVerifyMinScore};

// 某类：bank[0] 单模板初筛 -> 候选框内全部原型重采样到同一框评分、取最高分复核。
std::vector<StaffRest> match_rest_class(const cv::Mat& binary, const std::vector<float>& lines,
                                        double deg, RestKind kind, int line_index,
                                        bool center_anchor) {
    std::vector<StaffRest> out;
    const std::span<const RestGlyphTemplate> prototypes = rest_prototypes(kind);
    if (prototypes.empty() || line_index < 0 ||
        static_cast<std::size_t>(line_index) >= lines.size()) {
        return out;
    }
    const double scale = static_cast<double>(deg) / 17.0;
    const RestGlyphTemplate& proposal = prototypes.front();
    const auto proposal_rows = templ::resample_template(
        proposal.rows, proposal.width, proposal.height,
        std::max(3, static_cast<int>(std::lround(proposal.width * scale))),
        std::max(3, static_cast<int>(std::lround(proposal.height * scale))));
    const bool short_rest = kind == RestKind::kSixteenth || kind == RestKind::kThirtySecond;
    const templ::ShapeGate& verify = short_rest                  ? kRestShortVerifyGate
                                     : kind == RestKind::kEighth ? kRestEighthVerifyGate
                                                                 : kRestVerifyGate;
    const int anchor_y = static_cast<int>(std::lround(lines[static_cast<std::size_t>(line_index)]));
    for (const templ::TemplateScore& hit :
         templ::scan_line(binary, proposal_rows, anchor_y, center_anchor, kRestProposalGate)) {
        templ::TemplateScore best;
        for (const RestGlyphTemplate& prototype : prototypes) {
            const auto rows = templ::resample_template(prototype.rows, prototype.width,
                                                       prototype.height, hit.w, hit.h);
            const templ::TemplateScore score = templ::score_at(binary, rows, hit.x, hit.y);
            if (score.score > best.score) {
                best = score;
            }
        }
        if (!templ::passes(best, verify)) {
            continue;
        }
        StaffRest rest;
        rest.kind = kind;
        rest.box = common::Rect{hit.x, hit.y, hit.w, hit.h};
        rest.x_ratio =
            binary.cols > 0 ? static_cast<float>((hit.x + hit.w / 2.0) / binary.cols) : 0.0f;
        rest.line_index = nearest_line_index(hit.y + hit.h / 2.0, lines);
        rest.confidence = best.score;
        out.push_back(std::move(rest));
    }
    return out;
}

} // namespace

std::vector<StaffRest> match_rest_templates(const skeleton::MeasureInput& crop,
                                            const StaffSymbols* symbols, const cv::Mat& ink_rich) {
    std::vector<StaffRest> rests;
    if (crop.image.empty() || crop.deg <= 0.0f || crop.staff_lines.size() < 5 || ink_rich.empty()) {
        return rests;
    }
    // 调用方传入的 hysteresis 墨图（强墨 + 连通弱墨）；这里只复制一份后擦已检出的
    // 符头/符干/梁框，不修改共享基础墨图。
    cv::Mat binary = ink_rich.clone();
    // 匹配时保留谱线：模板是“纯谱线像素已擦除”的版本，目标里的谱线只会作为少量
    // 额外墨迹降低 precision（每格 2–3 行 × 模板宽），不改变形状判据；
    // 因此不需要在目标侧抹谱线，避免把跨线字形切坏。
    if (symbols != nullptr) {
        const auto clear = [&binary](const common::Rect& box) {
            const cv::Rect roi = cv::Rect(box.x, box.y, box.width, box.height) &
                                 cv::Rect(0, 0, binary.cols, binary.rows);
            if (!roi.empty()) {
                binary(roi).setTo(0);
            }
        };
        for (const NoteHead& head : symbols->noteheads) {
            clear(head.box);
        }
        for (const Stem& stem : symbols->stems) {
            clear(stem.box);
        }
        for (const BeamMark& beam : symbols->beams) {
            const int min_x = static_cast<int>(std::lround(
                std::min({beam.quad[0].x, beam.quad[1].x, beam.quad[2].x, beam.quad[3].x})));
            const int max_x = static_cast<int>(std::lround(
                std::max({beam.quad[0].x, beam.quad[1].x, beam.quad[2].x, beam.quad[3].x})));
            const int min_y = static_cast<int>(std::lround(
                std::min({beam.quad[0].y, beam.quad[1].y, beam.quad[2].y, beam.quad[3].y})));
            const int max_y = static_cast<int>(std::lround(
                std::max({beam.quad[0].y, beam.quad[1].y, beam.quad[2].y, beam.quad[3].y})));
            clear(common::Rect{min_x, min_y, max_x - min_x + 1, max_y - min_y + 1});
        }
    }
    const std::vector<float>& lines = crop.staff_lines;
    const int middle = static_cast<int>(lines.size() / 2);
    const int second_lowest = static_cast<int>(lines.size() - 2);
    const int lowest = static_cast<int>(lines.size() - 1);
    // 长休止先入列：32nd 压制 16th，16/32 压制 quarter/eighth。短模板的 precision 不计
    // 框外墨迹，长字形上短原型仍可能高分，不能只靠 confidence 排序。
    std::vector<common::Rect> longer_boxes;
    const auto append = [&rests, &longer_boxes](std::vector<StaffRest> candidates,
                                                bool track_longer) {
        for (StaffRest& item : candidates) {
            if (template_suppressed_by_longer_rest(item.box, longer_boxes)) {
                continue;
            }
            if (track_longer) {
                longer_boxes.push_back(item.box);
            }
            rests.push_back(std::move(item));
        }
    };
    append(match_rest_class(binary, lines, crop.deg, RestKind::kThirtySecond, lowest, false), true);
    append(match_rest_class(binary, lines, crop.deg, RestKind::kSixteenth, lowest, false), true);
    append(match_rest_class(binary, lines, crop.deg, RestKind::kQuarter, middle, true), false);
    append(match_rest_class(binary, lines, crop.deg, RestKind::kEighth, second_lowest, false),
           false);
    std::sort(rests.begin(), rests.end(), [](const StaffRest& left, const StaffRest& right) {
        if (left.box.x != right.box.x) {
            return left.box.x < right.box.x;
        }
        return left.box.y < right.box.y;
    });
    return rests;
}

void merge_template_rests(std::vector<StaffRest>& rests, const skeleton::MeasureInput& crop,
                          const StaffSymbols* symbols, const cv::Mat& ink_rich) {
    std::vector<StaffRest> templated = match_rest_templates(crop, symbols, ink_rich);
    // 高分候选先入列；模板合并 guard（同位置同类型替换 / 异类型重叠阻断）在 rest decision 中判定。
    order_template_candidates(templated);
    merge_template_candidates(rests, templated);
}

} // namespace aiaomr::measure::detail::rest
