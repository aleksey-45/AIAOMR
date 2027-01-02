#include "chain.hpp"

#include "aiaomr/common/glyph_match/glyph_match.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

// S4：单系统内印刷小节号 + 多小节休止计数字形。
// 判据与常量参考旧 Python v0 的印刷号实现（旧版归档已移出本仓库）。
//
// 按新页实测复核：P 页 8192 长边、deg≈20–36px 时印刷号高 0.93–0.94deg、底边离谱线上线
// 0.45–0.51deg；计数字形高 2.4–2.6deg、底边离谱线上线 0.68–0.74deg。
// 所有单位都是 deg=谱线间距；P/V 共用同一套阈值。
// 计数字形额外补了 P 页实测的粗衬线字体软模板（旧 16x24 模板是细字，3/4/5 会互相误读），
// 旧模板仍作为回退。
// 本文件做单系统编排：印刷号读取（尺度/锚定/回填）→ 计数大字 → 号链校验。

namespace aiaomr::skeleton::detail::printed {
namespace {

constexpr int kCountMaxDigits = 2;

// 多小节休止计数的候选字形读数。
struct CountReading {
    int count{0};
    float score{0.0f};
    bool shape_seen{false};
    std::vector<common::Rect> candidate_rects;
};

std::optional<int> anchor_box(const std::vector<common::Rect>& boxes, double center_x, double deg,
                              double tol_deg) {
    int best_index = -1;
    double best_distance = 0.0;
    for (std::size_t index = 0; index < boxes.size(); ++index) {
        const double distance = std::abs(center_x - boxes[index].x);
        if (best_index < 0 || distance < best_distance) {
            best_index = static_cast<int>(index);
            best_distance = distance;
        }
    }
    if (best_index < 0 || best_distance > tol_deg * deg) {
        return std::nullopt;
    }
    return best_index;
}

std::string describe_box_reason(const Token& token, const NumberScale& scale) {
    if (token.gap_deg < scale.band_min_gap_deg || token.gap_deg > scale.band_max_gap_deg) {
        return "number_off_staff";
    }
    if (!token.size_ok) {
        return "number_size_out_of_band";
    }
    if (token.value <= 0) {
        return "number_unreadable";
    }
    return std::string();
}

// 把一组 token 按「① 小节线锚定 + ② 首格弱锚定」填进号链。
// fill_only_empty=true 时只补 printed==0 的格（浅灰号兜底用），已有读数不动。
void apply_tokens(PrintedChain& chain, const std::vector<common::Rect>& boxes,
                  const std::vector<Token>& tokens, double deg, const NumberScale& scale,
                  const SkeletonThresholds& thresholds, bool fill_only_empty) {
    std::vector<std::vector<const Token*>> anchored(boxes.size());
    std::vector<const Token*> leftovers;
    for (const Token& token : tokens) {
        const std::optional<int> index =
            anchor_box(boxes, token.center_x, deg, scale.anchor_tol_deg);
        if (index) {
            anchored[static_cast<std::size_t>(*index)].push_back(&token);
        } else {
            leftovers.push_back(&token);
        }
    }
    std::vector<double> accepted_gaps; // 本系统已锚定号的底边位置，供首格弱锚定对齐
    for (std::size_t box_index = 0; box_index < boxes.size(); ++box_index) {
        BoxPrinted& printed = chain.boxes[box_index];
        if (fill_only_empty && printed.printed > 0) {
            continue;
        }
        const Token* chosen = nullptr;
        const Token* fallback = nullptr;
        for (const Token* token : anchored[box_index]) {
            if (!fallback || token->min_score > fallback->min_score) {
                fallback = token;
            }
            if (token->gap_deg < scale.band_min_gap_deg ||
                token->gap_deg > scale.band_max_gap_deg || !token->size_ok || token->value <= 0) {
                continue;
            }
            if (!chosen || token->min_score > chosen->min_score) {
                chosen = token;
            }
        }
        if (chosen) {
            printed.printed = chosen->value;
            printed.confidence = static_cast<float>(chosen->min_score);
            accepted_gaps.push_back(chosen->gap_deg);
        } else if (fallback && printed.reason.empty()) {
            printed.reason = describe_box_reason(*fallback, scale);
        }
    }

    // ② 首格：号印在 header 右缘而非小节线上（SystemCore 无 header 右缘证据），
    // 用"该格内最可信的合法号"作弱锚定；无法区分时保持 0（不硬猜）。
    // 同系统已读号的底边位置（gap_deg）稳定（P 页实测 0.45–0.51deg）；谱面上方的章节标题/
    // 文字碎片也可能过字号与模板闸、读成单个数字，但底边离谱线上线远得多（实测 2.6deg）。
    // 所以先按与同系统中位 gap 的接近程度选，再按模板分；没有同系统样本时退回模板分。
    if (!chain.boxes.empty() && chain.boxes.front().printed == 0) {
        const double cell_end =
            boxes.size() > 1 ? static_cast<double>(boxes[1].x) : static_cast<double>(boxes[0].x1());
        double median_gap = 0.0;
        const bool has_median_gap = !accepted_gaps.empty();
        if (has_median_gap) {
            std::vector<double> sorted_gaps = accepted_gaps;
            const std::size_t middle = sorted_gaps.size() / 2;
            std::nth_element(sorted_gaps.begin(),
                             sorted_gaps.begin() + static_cast<std::ptrdiff_t>(middle),
                             sorted_gaps.end());
            median_gap = sorted_gaps[middle];
        }
        const Token* chosen = nullptr;
        double chosen_gap_distance = 0.0;
        for (const Token* token : leftovers) {
            if (token->center_x < boxes[0].x + thresholds.printed.first_cell_inset_deg * deg ||
                token->center_x >= cell_end) {
                continue;
            }
            if (token->gap_deg < scale.band_min_gap_deg ||
                token->gap_deg > scale.band_max_gap_deg || !token->size_ok || token->value <= 0) {
                continue;
            }
            const double gap_distance =
                has_median_gap ? std::abs(token->gap_deg - median_gap) : 0.0;
            if (chosen == nullptr ||
                (has_median_gap && gap_distance < chosen_gap_distance - 1e-9) ||
                (std::abs(gap_distance - chosen_gap_distance) <= 1e-9 &&
                 token->min_score > chosen->min_score)) {
                chosen = token;
                chosen_gap_distance = gap_distance;
            }
        }
        if (chosen) {
            chain.boxes.front().printed = chosen->value;
            chain.boxes.front().confidence = static_cast<float>(chosen->min_score);
        }
    }
}

// 印刷号读取（① 小节线锚定 + ② 首格弱锚定）；返回全部候选 token 供诊断证据复用。
// 页级阈值整行一个号都读不出时，再用带内局部阈值补一遍浅灰号（视频截图常见）。
std::vector<Token> read_printed_numbers(const Gray& gray, const SystemCore& system,
                                        const std::vector<common::Rect>& boxes, double cut,
                                        const SkeletonThresholds& thresholds,
                                        const NumberScale& scale, PrintedChain& chain) {
    const double deg = system.deg;
    std::vector<Token> tokens = number_tokens(gray, cut, system, boxes, thresholds);
    apply_tokens(chain, boxes, tokens, deg, scale, thresholds, false);

    const bool any_read = std::any_of(chain.boxes.begin(), chain.boxes.end(),
                                      [](const BoxPrinted& box) { return box.printed > 0; });
    if (!any_read) {
        std::vector<Token> light = number_tokens_light(gray, cut, system, boxes, thresholds);
        if (!light.empty()) {
            apply_tokens(chain, boxes, light, deg, scale, thresholds, true);
            tokens.insert(tokens.end(), light.begin(), light.end());
        }
    }
    return tokens;
}

// 多小节休止计数入口：仅在粗条证据成立后读计数大字（见 count_bar.cpp）。
CountReading read_count_digit(const Gray& gray, double cut, const SystemCore& system,
                              const common::Rect& box, const SkeletonThresholds& thresholds) {
    CountReading reading;
    const SkeletonThresholds::Count& c = thresholds.count;
    const double deg = system.deg;
    const double staff_top = system.staff_lines.front();
    const int y0 = static_cast<int>(std::lround(staff_top - c.band_up_deg * deg));
    const int y1 = static_cast<int>(std::lround(staff_top - c.band_bottom_deg * deg));
    const double segment_cut = cut;
    std::vector<Glyph> glyphs =
        component_glyphs(gray, segment_cut, y0, y1, box.x, box.x1(), system.staff_lines);
    if (glyphs.empty()) {
        return reading;
    }
    const int band_bottom = std::clamp(y1, 0, gray.height);
    struct CountGlyph {
        const Glyph* glyph{nullptr};
        common::glyph_match::GlyphMatch match;
    };
    std::vector<CountGlyph> marked;
    for (const Glyph& glyph : glyphs) {
        const double height_deg = glyph.rect.height / deg;
        const double aspect = static_cast<double>(glyph.rect.width) / glyph.rect.height;
        if (height_deg < c.digit_min_height_deg || height_deg > c.digit_max_height_deg) {
            continue;
        }
        if (aspect < c.digit_min_aspect || aspect > c.digit_max_aspect) {
            continue;
        }
        // 底边贴搜索带下边=字形连着谱线（高音/符干/加线），不是孤立计数大字。
        if (glyph.rect.y + glyph.rect.height >=
            band_bottom - std::max(1, static_cast<int>(std::lround(c.bottom_clear_deg * deg)))) {
            continue;
        }
        CountGlyph item;
        item.glyph = &glyph;
        const common::glyph_match::BinaryImageView mask_view{glyph.mask.ptr<std::uint8_t>(),
                                                             glyph.mask.cols, glyph.mask.rows,
                                                             static_cast<int>(glyph.mask.step)};
        const common::glyph_match::GrayImageView gray_view{glyph.gray.ptr<std::uint8_t>(),
                                                           glyph.gray.cols, glyph.gray.rows,
                                                           static_cast<int>(glyph.gray.step)};
        if (const auto modeled = common::glyph_match::classify_model_digit(gray_view, false)) {
            item.match = *modeled;
        } else {
            item.match = common::glyph_match::classify_count_glyph(
                mask_view, gray_view, c.digit_accept, c.hole_centroid_tol);
        }
        if (std::getenv("AIAOMR_DEBUG_DIGIT_MODEL") != nullptr) {
            std::fprintf(stderr,
                         "[digit-model][count] box=%d,%d,%d,%d backend=%d accepted=%d "
                         "digit=%d score=%.4f margin=%.4f\n",
                         glyph.rect.x, glyph.rect.y, glyph.rect.width, glyph.rect.height,
                         static_cast<int>(common::glyph_match::digit_model_backend()),
                         item.match.accepted ? 1 : 0, item.match.digit, item.match.score,
                         item.match.margin);
        }
        if (item.match.digit >= 0) {
            reading.shape_seen = true;
            reading.candidate_rects.push_back(glyph.rect);
        }
        marked.push_back(item);
    }
    // 两位计数（如 16/12）按底边/字高一致合并；P 页计数都是单字，不受影响。
    const double merge_gap_deg = thresholds.common.merge_gap_deg;
    const double merge_dy_deg = thresholds.common.merge_dy_deg;
    const double merge_dh_ratio = thresholds.common.merge_dh_ratio;
    std::vector<std::vector<const CountGlyph*>> tokens;
    for (const CountGlyph& item : marked) {
        if (!tokens.empty()) {
            const CountGlyph* last = tokens.back().back();
            const CountGlyph* first = tokens.back().front();
            const bool near = static_cast<double>(item.glyph->rect.x - last->glyph->rect.x1()) <=
                              merge_gap_deg * deg;
            const bool same_bottom =
                std::abs((item.glyph->rect.y + item.glyph->rect.height) -
                         (first->glyph->rect.y + first->glyph->rect.height)) <= merge_dy_deg * deg;
            const bool same_height =
                std::abs(item.glyph->rect.height - first->glyph->rect.height) <=
                merge_dh_ratio * first->glyph->rect.height;
            if (near && same_bottom && same_height) {
                tokens.back().push_back(&item);
                continue;
            }
        }
        tokens.push_back({&item});
    }
    int best_value = 0;
    float best_score = 0.0f;
    for (const auto& token : tokens) {
        if (static_cast<int>(token.size()) > kCountMaxDigits) {
            continue;
        }
        bool all_read = true;
        std::string text;
        float min_score = 1.0f;
        for (const CountGlyph* item : token) {
            if (!item->match.accepted) {
                all_read = false;
                break;
            }
            text.push_back(static_cast<char>('0' + item->match.digit));
            min_score = std::min(min_score, static_cast<float>(item->match.score));
        }
        if (!all_read || text.empty() || (text.size() > 1 && text.front() == '0')) {
            continue;
        }
        const auto value = parse_decimal(text);
        if (value.has_value() && *value >= 2 && *value > best_value) {
            best_value = *value;
            best_score = min_score;
        }
    }
    const bool model_backend = common::glyph_match::digit_model_backend() !=
                               common::glyph_match::DigitModelBackend::kBaseline;
    if (best_value > 0 &&
        (model_backend || best_score >= static_cast<float>(c.digit_accept))) {
        reading.count = best_value;
        reading.score = best_score;
    }
    return reading;
}

PrintedChain analyze_system(const Gray& gray, const SystemCore& system,
                            const std::vector<common::Rect>& boxes, double cut,
                            const SkeletonThresholds& thresholds, int first_box_content_left) {
    PrintedChain chain;
    chain.boxes.resize(boxes.size());
    if (gray.empty() || boxes.empty() || system.staff_lines.empty() || system.deg <= 0.0) {
        return chain;
    }
    const NumberScale scale = number_scale(thresholds);
    read_printed_numbers(gray, system, boxes, cut, thresholds, scale, chain);

    // ③ 多小节休止计数大字：只有粗条证据成立时才读（普通音乐格上方的高音符干
    // 会形成同尺寸墨团，粗条闸与"底边不贴搜索带底边"闸共同排除）。
    std::vector<uint8_t> has_bar(boxes.size(), false);
    for (std::size_t box_index = 0; box_index < boxes.size(); ++box_index) {
        has_bar[box_index] = has_multirest_bar(gray, cut, system, boxes[box_index], thresholds,
                                               box_index == 0 ? first_box_content_left : 0);
        if (!has_bar[box_index]) {
            continue;
        }
        const CountReading reading =
            read_count_digit(gray, cut, system, boxes[box_index], thresholds);
        BoxPrinted& printed = chain.boxes[box_index];
        if (reading.count > 1) {
            printed.count_digit = reading.count;
            printed.confidence = std::max(printed.confidence, reading.score);
        } else if (reading.shape_seen && printed.reason.empty()) {
            printed.reason = "count_unreadable";
        }
    }

    validate_printed_chain(chain, has_bar, boxes, system);
    return chain;
}

} // namespace

// 印刷号读取入口：尺度参数映射。
NumberScale number_scale(const SkeletonThresholds& thresholds) {
    const SkeletonThresholds::Printed& p = thresholds.printed;
    NumberScale scale;
    scale.glyph_min_h_deg = p.glyph_min_height_deg;
    scale.glyph_max_h_deg = p.glyph_max_height_deg;
    scale.band_min_gap_deg = p.band_min_deg;
    scale.band_max_gap_deg = p.band_max_deg;
    scale.digit_accept = p.digit_accept;
    scale.merge_gap_deg = thresholds.common.merge_gap_deg;
    scale.merge_dy_deg = thresholds.common.merge_dy_deg;
    scale.merge_dh_ratio = thresholds.common.merge_dh_ratio;
    scale.anchor_tol_deg = p.anchor_tol_deg;
    return scale;
}

// 号链校验：④ 严格递增（孤立大跳变回退，号链断不级联丢整段）+ ④b 计数字形/号差对账 +
// 跳变未解释/号差与计数不一致 warning。只改 chain，不重读图像。
void validate_printed_chain(PrintedChain& chain, const std::vector<uint8_t>& has_bar,
                            const std::vector<common::Rect>& boxes, const SystemCore& system) {
    std::vector<int> kept;
    for (std::size_t box_index = 0; box_index < chain.boxes.size(); ++box_index) {
        if (chain.boxes[box_index].printed <= 0) {
            continue;
        }
        if (!kept.empty() && chain.boxes[box_index].printed <= chain.boxes[kept.back()].printed) {
            bool dropped_previous = false;
            if (kept.size() >= 2) {
                const int previous = chain.boxes[kept.back()].printed;
                const int before_previous = chain.boxes[kept[kept.size() - 2]].printed;
                if (previous > before_previous + 1 &&
                    chain.boxes[box_index].printed > before_previous) {
                    const int dropped = kept.back();
                    kept.pop_back();
                    chain.boxes[static_cast<std::size_t>(dropped)].printed = 0;
                    chain.boxes[static_cast<std::size_t>(dropped)].reason = "number_chain_broken";
                    dropped_previous = true;
                }
            }
            if (!dropped_previous) {
                chain.boxes[box_index].printed = 0;
                chain.boxes[box_index].reason = "number_chain_broken";
                chain.warnings.push_back({"printed_chain_broken",
                                          "printed measure number out of order at box " +
                                              std::to_string(box_index) + " (page " +
                                              std::to_string(system.page) + ")",
                                          boxes[box_index]});
                continue;
            }
        }
        kept.push_back(static_cast<int>(box_index));
    }
    // ④b 计数字形 + 印刷号差对账（plan §5 S6）：只在有“强粗条证据”时，用相邻格号差补全/纠正
    // 计数字形读数（V 视频里两位数常被播放头/高亮边破坏；号差是同格的独立证据）。
    // 号差本身不是证据：has_bar 已收紧为厚度明显大于谱线光栅 + 粗条实心跨度 + 跨度内无字形墨，
    // 谱线光栅/beam/音符簇再也不能冒充粗条（da_shi M18 的 4 行谱线光栅曾骗过旧闸）。
    // 计数上限按两位数字（≤99）夹住，避免一串误读号差放大成荒唐的多小节休止。
    constexpr int kMaxBackfilledCount = 99;
    for (std::size_t index = 1; index < kept.size(); ++index) {
        const int previous = kept[index - 1];
        const int current = kept[index];
        if (current != previous + 1 || !has_bar[static_cast<std::size_t>(previous)]) {
            continue;
        }
        const int delta = chain.boxes[static_cast<std::size_t>(current)].printed -
                          chain.boxes[static_cast<std::size_t>(previous)].printed;
        if (delta <= 1 || delta > kMaxBackfilledCount) {
            continue;
        }
        BoxPrinted& box_printed = chain.boxes[static_cast<std::size_t>(previous)];
        if (box_printed.count_digit == 0) {
            box_printed.count_digit = delta;
            box_printed.confidence = std::min(box_printed.confidence, 0.30f);
            box_printed.reason = "count_from_printed_delta";
        } else if (box_printed.count_digit != delta && delta >= 10 &&
                   box_printed.count_digit == delta % 10) {
            // 两位数丢前导位（如 16 读成 6）：号差是更可靠的独立证据。
            box_printed.count_digit = delta;
            box_printed.confidence = std::min(box_printed.confidence, 0.50f);
            if (box_printed.reason == "count_unreadable") {
                box_printed.reason.clear();
            }
        }
    }

    for (std::size_t index = 1; index < kept.size(); ++index) {
        const int previous = kept[index - 1];
        const int current = kept[index];
        const int delta = chain.boxes[static_cast<std::size_t>(current)].printed -
                          chain.boxes[static_cast<std::size_t>(previous)].printed;
        if (delta <= 1 || current != previous + 1) {
            continue;
        }
        const int count = chain.boxes[static_cast<std::size_t>(previous)].count_digit;
        if (count == 0) {
            // 号差 >1 但没有计数证据：可能是计数大字未读；保留号值，只记录原因。
            chain.boxes[static_cast<std::size_t>(previous)].reason =
                chain.boxes[static_cast<std::size_t>(previous)].reason.empty()
                    ? "number_chain_jump"
                    : chain.boxes[static_cast<std::size_t>(previous)].reason;
            chain.warnings.push_back({"printed_jump_unexplained",
                                      "printed number jump " + std::to_string(delta) + " at box " +
                                          std::to_string(previous) +
                                          " without multirest count (page " +
                                          std::to_string(system.page) + ")",
                                      boxes[static_cast<std::size_t>(previous)]});
        } else if (count != delta) {
            chain.boxes[static_cast<std::size_t>(previous)].reason = "number_vs_count_mismatch";
            chain.warnings.push_back({"printed_count_mismatch",
                                      "multirest count " + std::to_string(count) +
                                          " != printed delta " + std::to_string(delta) +
                                          " at box " + std::to_string(previous) + " (page " +
                                          std::to_string(system.page) + ")",
                                      boxes[static_cast<std::size_t>(previous)]});
        }
    }
}

} // namespace aiaomr::skeleton::detail::printed

namespace aiaomr::skeleton::detail {

PrintedChain detect_printed_chain(const Gray& gray, const SystemCore& system,
                                  const std::vector<common::Rect>& boxes, double cut,
                                  const SkeletonThresholds& thresholds,
                                  int first_box_content_left) {
    return printed::analyze_system(gray, system, boxes, cut, thresholds, first_box_content_left);
}

} // namespace aiaomr::skeleton::detail
