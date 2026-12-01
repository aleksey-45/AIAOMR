#include "printed/internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

// 印刷号读取入口：尺度参数映射、小节线锚定/首格弱锚定的号链回填。

namespace aiaomr::skeleton::detail::printed {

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

namespace {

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

} // namespace

// 印刷号读取（① 小节线锚定 + ② 首格弱锚定）；返回全部候选 token 供诊断证据复用。
std::vector<Token> read_printed_numbers(const Gray& gray, const SystemCore& system,
                                        const std::vector<common::Rect>& boxes, double cut,
                                        const SkeletonThresholds& thresholds,
                                        const NumberScale& scale, PrintedChain& chain) {
    const double deg = system.deg;
    const std::vector<Token> tokens =
        number_tokens(gray, cut, system, boxes, thresholds);

    // ① 小节线锚定：号中心落在某条切分线 ±tol deg 内。先按锚点分配，剩下的候选留给首格。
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
    for (std::size_t box_index = 0; box_index < boxes.size(); ++box_index) {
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
        BoxPrinted& printed = chain.boxes[box_index];
        if (chosen) {
            printed.printed = chosen->value;
            printed.confidence = static_cast<float>(chosen->min_score);
        } else if (fallback) {
            printed.reason = describe_box_reason(*fallback, scale);
        }
    }

    // ② 首格：号印在 header 右缘而非小节线上（SystemCore 无 header 右缘证据），
    // 用"该格内最可信的合法号"作弱锚定；无法区分时保持 0（不硬猜）。
    if (!chain.boxes.empty() && chain.boxes.front().printed == 0) {
        const double cell_end =
            boxes.size() > 1 ? static_cast<double>(boxes[1].x) : static_cast<double>(boxes[0].x1());
        const Token* chosen = nullptr;
        for (const Token* token : leftovers) {
            if (token->center_x < boxes[0].x + thresholds.printed.first_cell_inset_deg * deg ||
                token->center_x >= cell_end) {
                continue;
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
            chain.boxes.front().printed = chosen->value;
            chain.boxes.front().confidence = static_cast<float>(chosen->min_score);
        }
    }

    return tokens;
}

} // namespace aiaomr::skeleton::detail::printed
