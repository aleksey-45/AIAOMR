#include "printed_chain.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace aiaomr::skeleton::detail::printed {

// 号链校验：④ 严格递增（孤立大跳变回退，号链断不级联丢整段）+ ④b 计数字形/号差对账 +
// 跳变未解释/号差与计数不一致 warning。只改 chain，不重读图像。
void validate_printed_chain(PrintedChain& chain, const std::vector<uint8_t>& has_bar,
                            const std::vector<common::Rect>& boxes, const SystemCore& system) {
    std::vector<int> kept;
    for (std::size_t box_index = 0; box_index < chain.boxes.size(); ++box_index) {
        if (chain.boxes[box_index].printed <= 0) {
            continue;
        }
        if (!kept.empty() &&
            chain.boxes[box_index].printed <= chain.boxes[kept.back()].printed) {
            bool dropped_previous = false;
            if (kept.size() >= 2) {
                const int previous = chain.boxes[kept.back()].printed;
                const int before_previous = chain.boxes[kept[kept.size() - 2]].printed;
                if (previous > before_previous + 1 &&
                    chain.boxes[box_index].printed > before_previous) {
                    const int dropped = kept.back();
                    kept.pop_back();
                    chain.boxes[static_cast<std::size_t>(dropped)].printed = 0;
                    chain.boxes[static_cast<std::size_t>(dropped)].reason =
                        "number_chain_broken";
                    dropped_previous = true;
                }
            }
            if (!dropped_previous) {
                chain.boxes[box_index].printed = 0;
                chain.boxes[box_index].reason = "number_chain_broken";
                chain.warnings.push_back(
                    {"printed_chain_broken",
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
            chain.warnings.push_back(
                {"printed_jump_unexplained",
                 "printed number jump " + std::to_string(delta) + " at box " +
                     std::to_string(previous) + " without multirest count (page " +
                     std::to_string(system.page) + ")",
                 boxes[static_cast<std::size_t>(previous)]});
        } else if (count != delta) {
            chain.boxes[static_cast<std::size_t>(previous)].reason =
                "number_vs_count_mismatch";
            chain.warnings.push_back(
                {"printed_count_mismatch",
                 "multirest count " + std::to_string(count) + " != printed delta " +
                     std::to_string(delta) + " at box " + std::to_string(previous) +
                     " (page " + std::to_string(system.page) + ")",
                 boxes[static_cast<std::size_t>(previous)]});
        }
    }
}

}  // namespace aiaomr::skeleton::detail::printed
