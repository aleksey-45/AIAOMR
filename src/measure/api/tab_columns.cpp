#include "internal.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>

namespace aiaomr::measure::detail {
namespace {

// 同一列内同弦出现两个品数：不猜哪个是弹响，丢弃后出现者并留原因码。
constexpr const char* kDuplicateString = "duplicate_string";

int block_center_x2(const TabBlock& block) {
    return block.box.x * 2 + block.box.width;
}

std::string slide_value(const TabBlock& block) {
    return block.mute ? "X" : std::to_string(block.value);
}

} // namespace

std::string string_letter(int number) {
    // 4 弦贝斯按用户约定：4=G, 3=D, 2=A, 1=E。
    switch (number) {
    case 4:
        return "G";
    case 3:
        return "D";
    case 2:
        return "A";
    case 1:
        return "E";
    default:
        return "s" + std::to_string(number);
    }
}

std::vector<TabColumn> group_columns(const std::vector<TabBlock>& blocks, double spacing,
                                     int image_width, const MeasureThresholds& thresholds,
                                     const TabSlideBinding& binding,
                                     std::vector<Evidence>& evidence) {
    std::vector<std::size_t> readable;
    readable.reserve(blocks.size());
    for (std::size_t index = 0; index < blocks.size(); ++index) {
        if (blocks[index].readable) {
            readable.push_back(index);
        }
    }
    std::sort(readable.begin(), readable.end(), [&blocks](std::size_t left, std::size_t right) {
        const TabBlock& left_block = blocks[left];
        const TabBlock& right_block = blocks[right];
        if (block_center_x2(left_block) != block_center_x2(right_block)) {
            return block_center_x2(left_block) < block_center_x2(right_block);
        }
        return left_block.string < right_block.string;
    });

    struct Group {
        double center_sum{0.0};
        int count{0};
        std::vector<TabNote> notes;
        double confidence{1.0};
    };
    const double max_gap = std::max(0.0, thresholds.columns.chord_gap_deg) * spacing;
    std::vector<Group> groups;
    for (const std::size_t index : readable) {
        const TabBlock& block = blocks[index];
        const double center_x = block.box.x + block.box.width / 2.0;
        const bool same_column =
            !groups.empty() && center_x - groups.back().center_sum / groups.back().count <= max_gap;
        if (!same_column) {
            groups.push_back(Group{});
        }
        Group& group = groups.back();
        const bool duplicate =
            std::any_of(group.notes.begin(), group.notes.end(),
                        [&block](const TabNote& note) { return note.string == block.string; });
        if (duplicate) {
            evidence.push_back(
                {kDuplicateString, block.box, 0.0, "abstain " + std::string(kDuplicateString)});
            continue;
        }
        const TabBlockSlides& sides = binding.block_slides[index];
        TabNote note{block.string, block.value, block.tied, block.mute};
        note.slide_in = sides.in;
        note.slide_out = sides.out;
        group.notes.push_back(std::move(note));
        group.center_sum += center_x;
        ++group.count;
        group.confidence = std::min(group.confidence, block.confidence);
        // 同块左/右各最多一条；label 形如 "slide intoFromBelow A:2"（弦字母 + 品数）。
        const auto push_slide = [&](const std::optional<SlideKind>& kind, int mark_index) {
            if (!kind.has_value() || mark_index < 0 ||
                mark_index >= static_cast<int>(binding.slides.size())) {
                return;
            }
            const TabSlide& mark = binding.slides[static_cast<std::size_t>(mark_index)];
            evidence.push_back({"tab_slide", mark.box, 0.0,
                                "slide " + std::string(slide_kind_name(*kind)) + " " +
                                    string_letter(block.string) + ":" + slide_value(block),
                                mark.ink});
        };
        push_slide(sides.in, sides.mark_in);
        push_slide(sides.out, sides.mark_out);
    }

    std::vector<TabColumn> columns;
    columns.reserve(groups.size());
    for (Group& group : groups) {
        if (group.notes.empty()) {
            continue;
        }
        std::sort(
            group.notes.begin(), group.notes.end(),
            [](const TabNote& left, const TabNote& right) { return left.string < right.string; });
        TabColumn column;
        const double center_x = group.center_sum / group.count;
        column.x_ratio = image_width > 0
                             ? static_cast<float>(std::clamp(center_x / image_width, 0.0, 1.0))
                             : 0.0f;
        column.notes = std::move(group.notes);
        column.confidence = group.confidence;
        columns.push_back(std::move(column));
    }
    std::stable_sort(
        columns.begin(), columns.end(),
        [](const TabColumn& left, const TabColumn& right) { return left.x_ratio < right.x_ratio; });
    return columns;
}

} // namespace aiaomr::measure::detail
