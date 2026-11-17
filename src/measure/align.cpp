#include "align.hpp"

#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

namespace aiaomr::measure::detail {
namespace {

double center_x(const common::Rect& box) {
    return static_cast<double>(box.x) + static_cast<double>(box.width) / 2.0;
}

std::string block_label(const TabBlock& block) {
    return "s=" + std::to_string(block.string) + " f=" + std::to_string(block.value);
}

}  // namespace

AlignResult align_onsets(const std::vector<RhythmEvent>& events,
                         const std::vector<TabBlock>& blocks, double deg,
                         const MeasureThresholds& thresholds) {
    AlignResult result;
    result.onsets.resize(events.size());
    for (std::size_t index = 0; index < events.size(); ++index) {
        result.onsets[index].event = &events[index];
    }
    const auto fail = [&result](std::string detail) {
        result.conflict = std::move(detail);
        return result;
    };
    const double tolerance_px = thresholds.align.tolerance_deg * deg;
    std::vector<int> blocks_of(events.size(), 0);
    for (const TabBlock& block : blocks) {
        const double x = center_x(block.box);
        int matched = -1;
        int candidates = 0;
        for (std::size_t index = 0; index < events.size(); ++index) {
            if (std::abs(static_cast<double>(events[index].x_center) - x) <= tolerance_px) {
                matched = static_cast<int>(index);
                ++candidates;
            }
        }
        const std::string where = "block x=" + std::to_string(block.box.x);
        if (candidates > 1) {
            return fail(where + " matches " + std::to_string(candidates) + " events");
        }
        if (candidates == 0) {
            // 没有任何事件可挂的可读块 = 装饰/技巧记号，只记证据。
            if (block.readable) {
                result.evidence.push_back(
                    {block.tied ? "tab_tie" : "tab_digit", block.box, block.confidence,
                     (block.tied ? "tie orphan " : "orphan ") + block_label(block)});
            }
            continue;
        }
        const RhythmEvent& event = events[static_cast<std::size_t>(matched)];
        if (event.rest) {
            return fail(where + " falls on rest event x=" + std::to_string(event.x_center));
        }
        if (!block.readable) {
            return fail(where + " is unreadable but matches note event x=" +
                        std::to_string(event.x_center));
        }
        result.onsets[static_cast<std::size_t>(matched)].blocks.push_back(&block);
        ++blocks_of[static_cast<std::size_t>(matched)];
    }
    // 音符事件必须有块；唯一例外是连音延续：staff 的 tie 弧（event.tie_in/tie_out）已把
    // 前一个音延到本事件，TAB 只印第一次弹响的数字（不再印第二个数字），这是真实谱写法。
    // 只在"前一事件同高 tie_out 且恰好一个块"时成立；其他无块音符说明节奏多检出了事件，不猜。
    for (std::size_t index = 0; index < events.size(); ++index) {
        if (events[index].rest || blocks_of[index] > 0) {
            continue;
        }
        const bool tied_continuation =
            index > 0 && events[index].tie_in && !events[index - 1].rest &&
            events[index - 1].tie_out && blocks_of[index - 1] == 1;
        if (!tied_continuation) {
            return fail("note event x=" + std::to_string(events[index].x_center) +
                        " has no tab block");
        }
    }
    return result;
}

}  // namespace aiaomr::measure::detail
