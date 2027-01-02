#include "../tab_digits_internal.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/glyph_match/glyph_match.hpp"

#include <cstdio>
#include <cstdlib>

// TAB 数字块装配：块外接框、括号 tie 剥离、逐字形读 0-9/闷音 X、原因码与输出排序。

namespace aiaomr::measure::detail {
namespace gm = common::glyph_match;
namespace {
constexpr int kMaxGlyphsPerBlock = 2;

// 闷音 X 评分门控（原 tab_glyphs）：只有单候选、非括号、X 假设 accepted 且明显优于最佳数字
// （领先 >= margin_min，或数字假设本就不可接受）时才判 mute；否则走数字假设（不猜）。
bool mute_gate_accepts(const gm::GlyphMatch& digit_match, const gm::GlyphMatch& any_match,
                       bool single_candidate, double margin_min = gm::kMuteOverDigitMarginMin) {
    if (!single_candidate) {
        return false;
    }
    if (!any_match.accepted || any_match.digit != gm::kMuteDigitLabel) {
        return false;
    }
    return any_match.margin >= margin_min || !digit_match.accepted;
}

// 灰度模型后端裁片：与 training_export::context_crop 同一口径（单通道原样，多通道 BT.601）。
common::Image gray_crop(const common::Image& image, const common::Rect& box) {
    if (image.empty()) {
        return {};
    }
    common::Image crop = common::crop_region(image, box);
    if (crop.channels == 1 || crop.empty()) {
        return crop;
    }
    common::Image gray;
    gray.width = crop.width;
    gray.height = crop.height;
    gray.channels = 1;
    gray.pixels.resize(static_cast<std::size_t>(crop.width) * static_cast<std::size_t>(crop.height));
    common::gray_pixels(crop, gray.pixels.data());
    return gray;
}
} // namespace

void build_tab_blocks(const common::Image& image, std::vector<std::vector<Candidate*>>& groups,
                      const MeasureContext& context, const ReadOptions& options,
                      std::vector<TabBlock>& blocks) {
    gm::GlyphClassifier classifier;
    const bool model_backend = gm::digit_model_backend() != gm::DigitModelBackend::kBaseline;
    blocks.reserve(groups.size());
    for (std::vector<Candidate*>& items : groups) {
        // 块外接框按整组算（含括号，review 时能看清 `(3)` 的范围）。
        TabBlock block;
        bool first_box = true;
        for (const Candidate* candidate : items) {
            const common::Rect box{candidate->x, candidate->y, candidate->width, candidate->height};
            // 候选框来自连通域（宽高 >= 1），common::unite 与旧并集在可达输入上等价。
            block.box = first_box ? box : common::unite(block.box, box);
            first_box = false;
        }
        bool tied = false;
        // 括号只从两端剥离；剥离后括号不计入品数字形数。
        while (items.size() >= 2 && items.front()->paren) {
            tied = true;
            items.erase(items.begin());
        }
        while (items.size() >= 2 && items.back()->paren) {
            tied = true;
            items.pop_back();
        }
        block.tied = tied;
        if (items.empty() ||
            std::all_of(items.begin(), items.end(),
                        [](const Candidate* candidate) { return candidate->paren; })) {
            continue; // 孤立括号：不是 onset
        }
        for (const Candidate* candidate : items) {
            block.glyph_boxes.push_back(
                common::Rect{candidate->x, candidate->y, candidate->width, candidate->height});
        }
        // 同一数字块内的两个字形必须同弦、横向排列：TAB 谱号 "TAB" 是纵向堆叠的三个字母，
        // 归块时若纵向中心差超过半个字形高，说明不是两位品数，整块不猜。
        bool vertically_stacked = false;
        if (items.size() >= 2) {
            int min_center2 = items.front()->y * 2 + items.front()->height;
            int max_center2 = min_center2;
            std::vector<int> heights;
            heights.reserve(items.size());
            for (const Candidate* candidate : items) {
                const int center2 = candidate->y * 2 + candidate->height;
                min_center2 = std::min(min_center2, center2);
                max_center2 = std::max(max_center2, center2);
                heights.push_back(candidate->height);
            }
            vertically_stacked = (max_center2 - min_center2) > median_int(std::move(heights));
        }
        block.tab_line_index = items.front()->line;
        if (block.tab_line_index >= 0) {
            block.string = context.strings - block.tab_line_index;
        }
        const bool has_x_like =
            std::any_of(items.begin(), items.end(),
                        [](const Candidate* candidate) { return candidate->x_like; });
        if (static_cast<int>(items.size()) > kMaxGlyphsPerBlock) {
            block.reason = kReasonTooManyGlyphs;
        } else if (block.tab_line_index < 0) {
            block.reason = kReasonStringUnknown;
        } else if (block.string < 1 || block.string > context.strings) {
            block.reason = kReasonStringOutOfRange;
        } else if (vertically_stacked) {
            block.reason = kReasonGlyphUnreadable;
        } else {
            std::string text;
            double min_score = 1.0;
            bool all_read = true;
            bool mute_glyph = false;
            for (const Candidate* candidate : items) {
                // 数字假设与 X 假设各跑一次：X 只允许在单候选、非括号且明显优于最佳
                // 数字（或数字假设本就不可接受）时判 mute，否则回落到数字假设。
                gm::GlyphMatch digit_match;
                gm::GlyphMatch any_match;
                if (model_backend) {
                    const common::Image crop = gray_crop(
                        image, common::Rect{candidate->x, candidate->y, candidate->width,
                                            candidate->height});
                    const gm::GrayImageView gray_view{crop.pixels.data(), crop.width, crop.height,
                                                      crop.width};
                    digit_match = *gm::classify_model_digit(gray_view, false);
                    any_match = *gm::classify_model_digit(gray_view, true);
                } else {
                    digit_match = classifier.classify(candidate->mask, candidate->width,
                                                      candidate->height,
                                                      options.thresholds.glyphs.accept_min,
                                                      options.thresholds.glyphs.margin_min, false);
                    any_match = classifier.classify(candidate->mask, candidate->width,
                                                    candidate->height,
                                                    options.thresholds.glyphs.accept_min,
                                                    options.thresholds.glyphs.margin_min, true);
                }
                const bool x_accepted =
                    any_match.accepted && any_match.digit == gm::kMuteDigitLabel;
                const bool single_mute_candidate = items.size() == 1 && !candidate->paren;
                const bool mute_allowed =
                    mute_gate_accepts(digit_match, any_match, single_mute_candidate);
                if (std::getenv("AIAOMR_DEBUG_TAB") != nullptr) {
                    std::fprintf(stderr,
                                 "[tab-glyph] box=%d,%d,%d,%d line=%d digit=%d score=%.3f "
                                 "margin=%.3f accepted=%d any=%d any_score=%.3f any_margin=%.3f "
                                 "mute=%d paren=%d\n",
                                 candidate->x, candidate->y, candidate->width, candidate->height,
                                 candidate->line, digit_match.digit, digit_match.score,
                                 digit_match.margin, digit_match.accepted ? 1 : 0, any_match.digit,
                                 any_match.score, any_match.margin, mute_allowed ? 1 : 0,
                                 candidate->paren ? 1 : 0);
                }
                // 多字形块里出现 X 假设（X 与数字混组）：整块不猜，避免被读成品数。
                if (x_accepted && !single_mute_candidate) {
                    all_read = false;
                    break;
                }
                if (mute_allowed) {
                    mute_glyph = true;
                    min_score = std::min(min_score, any_match.score);
                    continue;
                }
                // 组内中部残留的括号不是品数字形：整块不猜（两端括号已在上面剥离）。
                if (!digit_match.accepted || candidate->paren) {
                    all_read = false;
                    break;
                }
                if (mute_glyph) {
                    all_read = false;
                    break;
                }
                text.push_back(static_cast<char>('0' + digit_match.digit));
                min_score = std::min(min_score, digit_match.score);
            }
            if (mute_glyph && all_read && text.empty()) {
                block.readable = true;
                block.mute = true;
                block.value = 0; // 闷音不是品数：mute=true + 0，不参与音高计算
                block.confidence = min_score;
            } else if (!all_read || text.empty()) {
                block.reason = kReasonGlyphUnreadable;
            } else if (text.size() > 1 && text.front() == '0') {
                block.reason = kReasonLeadingZero;
            } else {
                block.readable = true;
                block.value = std::stoi(text);
                block.confidence = min_score;
            }
        }
        if (has_x_like && !block.readable) {
            continue; // X 候选带的误检（波浪线等）不入 evidence，避免噪声
        }
        if (std::getenv("AIAOMR_DEBUG_TAB") != nullptr) {
            std::fprintf(stderr,
                         "[tab-block] box=%d,%d,%d,%d line=%d string=%d readable=%d value=%d "
                         "reason=%s\n",
                         block.box.x, block.box.y, block.box.width, block.box.height,
                         block.tab_line_index, block.string, block.readable ? 1 : 0, block.value,
                         block.reason.c_str());
        }
        blocks.push_back(std::move(block));
    }
}

void sort_tab_blocks(std::vector<TabBlock>& blocks) {
    // 输出按（块中心 x, string, reason）升序：与连通域扫描顺序解耦，保证两跑一致。
    std::sort(blocks.begin(), blocks.end(), [](const TabBlock& left, const TabBlock& right) {
        const int left_center = left.box.x * 2 + left.box.width;
        const int right_center = right.box.x * 2 + right.box.width;
        if (left_center != right_center) {
            return left_center < right_center;
        }
        if (left.string != right.string) {
            return left.string < right.string;
        }
        return left.reason < right.reason;
    });
}

} // namespace aiaomr::measure::detail
