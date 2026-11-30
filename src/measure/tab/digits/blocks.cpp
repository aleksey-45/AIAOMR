#include "internal.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "../tab_glyphs.hpp"

// TAB 数字块装配：块外接框、括号 tie 剥离、逐字形读 0-9/闷音 X、原因码与输出排序。

namespace aiaomr::measure::detail {

void build_tab_blocks(std::vector<std::vector<Candidate*>>& groups, const MeasureContext& context,
                      const ReadOptions& options, bool video_scale, std::vector<TabBlock>& blocks) {
    const MeasureThresholds::TabDigits& digits = options.thresholds.tab_digits;
    GlyphClassifier classifier(options.thresholds.glyphs.template_width,
                               options.thresholds.glyphs.template_height, video_scale);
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
        block.tab_line_index = items.front()->line;
        if (block.tab_line_index >= 0) {
            block.string = context.strings - block.tab_line_index;
        }
        const bool has_x_like =
            std::any_of(items.begin(), items.end(),
                        [](const Candidate* candidate) { return candidate->x_like; });
        if (static_cast<int>(items.size()) > digits.max_glyphs) {
            block.reason = kReasonTooManyGlyphs;
        } else if (block.tab_line_index < 0) {
            block.reason = kReasonStringUnknown;
        } else if (block.string < 1 || block.string > context.strings) {
            block.reason = kReasonStringOutOfRange;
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
