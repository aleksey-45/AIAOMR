#include "../tab_digits_internal.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "../tab_glyphs.hpp"

#include <cstdio>
#include <cstdlib>

// TAB 数字块装配：块外接框、括号 tie 剥离、逐字形读 0-9/闷音 X、原因码与输出排序。

namespace aiaomr::measure::detail {
namespace {
constexpr int kMaxGlyphsPerBlock = 2;
}

void build_tab_blocks(std::vector<std::vector<Candidate*>>& groups, const MeasureContext& context,
                      const ReadOptions& options, std::vector<TabBlock>& blocks) {
    GlyphClassifier classifier;
    blocks.reserve(groups.size());
    for (std::vector<Candidate*>& items : groups) {
        // 块外接框按整组算（含括号，review 时能看清 `(3)` 的范围）。
        TabBlock block;
        bool first_box = true;
        for (const Candidate* candidate : items) {
            const common::Rect box{candidate->x, candidate->y, candidate->width, candidate->height};
            block.box = first_box ? box : union_rect(block.box, box);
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
                const GlyphMatch match =
                    classifier.classify(candidate->mask, candidate->width, candidate->height,
                                        options.thresholds.glyphs.accept_min,
                                        options.thresholds.glyphs.margin_min, true);
                if (std::getenv("AIAOMR_DEBUG_TAB") != nullptr) {
                    std::fprintf(stderr,
                                 "[tab-glyph] box=%d,%d,%d,%d line=%d digit=%d score=%.3f "
                                 "margin=%.3f accepted=%d paren=%d\n",
                                 candidate->x, candidate->y, candidate->width, candidate->height,
                                 candidate->line, match.digit, match.score, match.margin,
                                 match.accepted ? 1 : 0, candidate->paren ? 1 : 0);
                }
                // 组内中部残留的括号不是品数字形：整块不猜（两端括号已在上面剥离）。
                if (!match.accepted || candidate->paren) {
                    all_read = false;
                    break;
                }
                if (match.digit == kMuteLabel) {
                    // 闷音 X 只能单独成块；X 与品数混组不猜。
                    if (items.size() != 1 || !text.empty()) {
                        all_read = false;
                        break;
                    }
                    mute_glyph = true;
                    min_score = std::min(min_score, match.score);
                    continue;
                }
                if (mute_glyph) {
                    all_read = false;
                    break;
                }
                text.push_back(static_cast<char>('0' + match.digit));
                min_score = std::min(min_score, match.score);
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
