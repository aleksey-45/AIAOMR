#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

#include "rest_decision.hpp"
#include "rest_template_data.inc"
#include "../../internal/rest_glyph.hpp"
#include "../rest_internal.hpp"

// measure/staff：休止符模板路径（BLSME 统计原型）。模板是“纯谱线像素已擦、字形跨线厚笔保留”
// 的真实字形；模板只按 deg/17 等比缩放并缓存（禁止自由拉伸拟合候选框），目标用原始二值
// （不擦谱线），1px 容差内做形状评分。初筛每类 1 个 proposal，候选再对同类 2–3 个原型
// 复核取最高分；quarter/eighth/16th/32nd 都由这里产出。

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

std::span<const common::glyph_match::BinaryTemplate> rest_templates_for_deg(double deg) {
    // 原型以 deg=17 的源尺寸存放；运行时只按 deg/17 等比缩放，模板长宽比锁定。
    // 缓存按 deg 取整到 0.001，模板为 flat BinaryTemplate，避免每候选 rows↔flat 反复分配。
    static std::map<int,
                    std::array<common::glyph_match::BinaryTemplate, blsme::kRestPrototypeCount>>
        cache;
    static std::mutex cache_mutex;
    const int key = static_cast<int>(std::lround(deg * 1000.0));
    std::lock_guard<std::mutex> lock(cache_mutex);
    const auto found = cache.find(key);
    if (found != cache.end()) {
        return std::span<const common::glyph_match::BinaryTemplate>(found->second.data(),
                                                                    found->second.size());
    }
    const double scale = static_cast<double>(deg) / 17.0;
    std::array<common::glyph_match::BinaryTemplate, blsme::kRestPrototypeCount> bank;
    for (std::size_t index = 0; index < bank.size(); ++index) {
        const blsme::RestPrototypeRecord& record = blsme::kRestPrototypes[index];
        std::vector<const char*> rows(static_cast<std::size_t>(record.height));
        for (int y = 0; y < record.height; ++y) {
            rows[static_cast<std::size_t>(y)] = record.data + y * record.width;
        }
        const int width = std::max(3, static_cast<int>(std::lround(record.width * scale)));
        const int height = std::max(3, static_cast<int>(std::lround(record.height * scale)));
        bank[index] = common::glyph_match::resample_binary_rows(rows.data(), record.width,
                                                                record.height, width, height);
    }
    return std::span<const common::glyph_match::BinaryTemplate>(
        cache.emplace(key, std::move(bank)).first->second.data(), blsme::kRestPrototypeCount);
}

// rest_glyph.hpp 的 deg 锁定 eighth proposal 访问器（marks/accidental_scan 用）。
const common::glyph_match::BinaryTemplate& eighth_rest_template_for_deg(double deg) {
    static const common::glyph_match::BinaryTemplate empty;
    const auto bank = rest_templates_for_deg(deg);
    return bank.size() > blsme::kEighthRestBegin ? bank[blsme::kEighthRestBegin] : empty;
}

namespace {

// 形状门（coverage / precision / score，均 0..1）。锚线路径先用严格门，再用实测放宽门；
// 无锚线候选直接按字框分类，使用放宽门（本谱真命中 .850–.867，precision 最低 .762）。
constexpr double kRestVerifyMinCoverage = 0.85;
constexpr double kRestVerifyMinPrecisionRatio = 0.775;
constexpr double kRestVerifyMinScore = 0.873;
constexpr double kRestShortVerifyMinCoverage = 0.90;
constexpr double kRestShortVerifyMinPrecisionRatio = 0.66;
constexpr double kRestShortVerifyMinScore = 0.80;
constexpr common::glyph_match::ShapeGate kRestVerifyGate{
    kRestVerifyMinCoverage, kRestVerifyMinPrecisionRatio, kRestVerifyMinScore};
constexpr common::glyph_match::ShapeGate kRestShortVerifyGate{
    kRestShortVerifyMinCoverage, kRestShortVerifyMinPrecisionRatio, kRestShortVerifyMinScore};
constexpr double kRestAltVerifyMinScore = 0.85;
constexpr double kRestAltVerifyMinPrecision = 0.75;
constexpr common::glyph_match::ShapeGate kRestAltVerifyGate{
    kRestVerifyMinCoverage, kRestAltVerifyMinPrecision, kRestAltVerifyMinScore};

// 锚线初筛只负责召回候选：proposal 模板初筛 -> 同类全部原型在各自 deg 锁定尺寸上复核。
// 这条路径保留用于被符干压住的 rest（m31–34）；无锚线候选是独立的主路径。
using common::glyph_match::BinaryImageView;
using common::glyph_match::BinaryTemplate;
using common::glyph_match::TemplateScore;

BinaryImageView binary_view(const cv::Mat& binary) {
    if (binary.empty()) {
        return {};
    }
    return BinaryImageView{binary.ptr<std::uint8_t>(), binary.cols, binary.rows,
                           static_cast<int>(binary.step)};
}

std::pair<std::size_t, std::size_t> kind_range(RestKind kind) {
    switch (kind) {
    case RestKind::kQuarter:
        return {blsme::kQuarterRestBegin, blsme::kQuarterRestCount};
    case RestKind::kEighth:
        return {blsme::kEighthRestBegin, blsme::kEighthRestCount};
    case RestKind::kSixteenth:
        return {blsme::kSixteenthRestBegin, blsme::kSixteenthRestCount};
    case RestKind::kThirtySecond:
        return {blsme::kThirtySecondRestBegin, blsme::kThirtySecondRestCount};
    default:
        return {0, 0};
    }
}

// 模板只按 deg 锁定尺寸；与候选框尺寸不再一致时按中心对齐，并在图像边界内平移。
void score_at_centered(const cv::Mat& binary, const BinaryTemplate& tmpl, int candidate_x,
                       int candidate_y, int candidate_w, int candidate_h, TemplateScore* best) {
    if (tmpl.width <= 0 || tmpl.height <= 0 || binary.empty() || tmpl.width > binary.cols ||
        tmpl.height > binary.rows) {
        return;
    }
    const int x =
        std::clamp(static_cast<int>(std::lround(candidate_x + (candidate_w - tmpl.width) / 2.0)), 0,
                   binary.cols - tmpl.width);
    const int y =
        std::clamp(static_cast<int>(std::lround(candidate_y + (candidate_h - tmpl.height) / 2.0)),
                   0, binary.rows - tmpl.height);
    const TemplateScore score =
        common::glyph_match::score_binary_at(binary_view(binary), tmpl, x, y);
    if (score.score > best->score) {
        *best = score;
    }
}

std::vector<StaffRest> match_rest_class(const cv::Mat& binary, const std::vector<float>& lines,
                                        double deg, RestKind kind, int line_index,
                                        bool center_anchor) {
    std::vector<StaffRest> out;
    const auto [begin, count] = kind_range(kind);
    if (count == 0 || line_index < 0 || static_cast<std::size_t>(line_index) >= lines.size()) {
        return out;
    }
    const auto cached = rest_templates_for_deg(deg);
    if (cached.size() < begin + count) {
        return out;
    }
    const BinaryTemplate& proposal = cached[begin];
    const bool short_rest = kind == RestKind::kSixteenth || kind == RestKind::kThirtySecond;
    const common::glyph_match::ShapeGate& verify =
        short_rest ? kRestShortVerifyGate : kRestVerifyGate;
    const int anchor_y = static_cast<int>(std::lround(lines[static_cast<std::size_t>(line_index)]));
    const std::vector<TemplateScore> proposal_hits = common::glyph_match::scan_line_binary(
        binary_view(binary), proposal, anchor_y, center_anchor, {0.80, 0.62, 0.78});
    for (const TemplateScore& hit : proposal_hits) {
        TemplateScore best;
        for (std::size_t offset = 0; offset < count; ++offset) {
            score_at_centered(binary, cached[begin + offset], hit.x, hit.y, hit.w, hit.h, &best);
        }
        const bool long_rest = kind == RestKind::kEighth || kind == RestKind::kQuarter;
        const bool verified = common::glyph_match::passes(best, verify) ||
                              (long_rest && common::glyph_match::passes(best, kRestAltVerifyGate));
        if (!verified) {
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
                                            const StaffSymbols* symbols, cv::Mat ink_rich,
                                            const std::vector<Component>& components) {
    std::vector<StaffRest> rests;
    // 调用方（rests.cpp）已按实际读取帧校验图；行读时 crop.image 为空、行图由调用方另行持有，
    // 这里只要求线位/deg/墨图可用。
    if (crop.deg <= 0.0f || crop.staff_lines.size() < 5 || ink_rich.empty()) {
        return rests;
    }
    // 调用方移交的可丢弃 hysteresis 墨图（强墨 + 连通弱墨）：原地擦已检出的符头/符干/梁框，
    // 不再 clone 整帧（调用方此后不再读这张图）。
    cv::Mat binary = std::move(ink_rich);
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
    const int lowest = static_cast<int>(lines.size() - 1);
    std::vector<common::Rect> longer_boxes;
    const auto append = [&](std::vector<StaffRest> candidates, bool track_longer) {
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
    for (int anchor = 0; anchor < static_cast<int>(lines.size()); ++anchor) {
        append(match_rest_class(binary, lines, crop.deg, RestKind::kQuarter, anchor, true), false);
    }
    for (int anchor = 0; anchor < static_cast<int>(lines.size()); ++anchor) {
        append(match_rest_class(binary, lines, crop.deg, RestKind::kEighth, anchor, false), false);
    }
    // 无锚线候选路径：rest_candidates 的连通域候选框按 deg 锁定的字形模板分类，不先假定它
    // 落在某条谱线，也不把模板拉伸到候选框尺寸。候选框只提供中心；tick 约束只在上层做
    // 参考选择。
    const auto cached = rest_templates_for_deg(crop.deg);
    std::vector<StaffRest> component_rests;
    for (const Component& component : components) {
        const common::Rect& box = component.box;
        const double width_deg = box.width / crop.deg;
        const double height_deg = box.height / crop.deg;
        // 贴分析带边的 bbox 是被窄带裁断的局部字形（如跨谱表的高 arpeggio），不是完整 rest。
        if (component.touches_band_edge) {
            continue;
        }
        if (width_deg < 0.45 || width_deg > 1.8 || height_deg < 1.0 || height_deg > 4.0) {
            continue;
        }
        TemplateScore best;
        RestKind best_kind = RestKind::kUnknown;
        for (const RestKind kind : {RestKind::kQuarter, RestKind::kEighth, RestKind::kSixteenth,
                                    RestKind::kThirtySecond}) {
            const auto [begin, count] = kind_range(kind);
            if (cached.size() < begin + count) {
                continue;
            }
            for (std::size_t offset = 0; offset < count; ++offset) {
                const BinaryTemplate& prototype = cached[begin + offset];
                TemplateScore score;
                score_at_centered(binary, prototype, box.x, box.y, box.width, box.height, &score);
                if (score.score > best.score) {
                    best = score;
                    best_kind = kind;
                }
            }
        }
        if (best_kind == RestKind::kUnknown) {
            continue;
        }
        const bool short_rest =
            best_kind == RestKind::kSixteenth || best_kind == RestKind::kThirtySecond;
        const bool verified = common::glyph_match::passes(best, short_rest ? kRestShortVerifyGate
                                                                           : kRestAltVerifyGate);
        if (!verified) {
            continue;
        }
        StaffRest rest;
        rest.kind = best_kind;
        // 输出框用模板几何（best.x/y/w/h），连通域 bbox 只作候选来源：合并碎片后 bbox 会大于
        // 字形，下游（临时记号重叠否决 / audit mask / review）会把它当成更大的墨迹块。
        rest.box = common::Rect{best.x, best.y, best.w, best.h};
        rest.x_ratio = binary.cols > 0
                           ? static_cast<float>((rest.box.x + rest.box.width / 2.0) / binary.cols)
                           : 0.0f;
        rest.line_index = nearest_line_index(rest.box.y + rest.box.height / 2.0, lines);
        rest.confidence = best.score;
        component_rests.push_back(std::move(rest));
    }
    // 整字形连通域候选优先于锚线局部候选；再排除与已接受临时记号重叠的候选
    // （M57 假 8th 完全落在降号框内）。
    rests = drop_anchor_candidates_covered_by_components(std::move(rests), component_rests);
    if (symbols != nullptr) {
        drop_accidental_candidates(rests, symbols->accidentals);
        drop_accidental_candidates(component_rests, symbols->accidentals);
    }
    rests.insert(rests.end(), component_rests.begin(), component_rests.end());
    std::sort(rests.begin(), rests.end(), [](const StaffRest& left, const StaffRest& right) {
        if (left.box.x != right.box.x) {
            return left.box.x < right.box.x;
        }
        return left.box.y < right.box.y;
    });
    return rests;
}

void merge_template_rests(std::vector<StaffRest>& rests, const skeleton::MeasureInput& crop,
                          const StaffSymbols* symbols, cv::Mat ink_rich,
                          const std::vector<Component>& components) {
    std::vector<StaffRest> templated =
        match_rest_templates(crop, symbols, std::move(ink_rich), components);
    // 高分候选先入列；模板合并 guard（同位置同类型替换 / 异类型重叠阻断）在 rest decision 中判定。
    order_template_candidates(templated);
    merge_template_candidates(rests, templated);
}

} // namespace aiaomr::measure::detail::rest
