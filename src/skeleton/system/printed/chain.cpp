#include "chain.hpp"

#include <algorithm>
#include <cstddef>
#include <vector>

// S4：单系统内印刷小节号 + 多小节休止计数字形。
// 判据与常量复用旧 Python v0（archive/aiaomr-python-v0/src/aiaomr/score/locate/staff/
// numbers.py、numbers_chain.py、locate/skeleton_const.py、locate/skeleton_printed.py），
// 按新页实测复核：P 页 8192 长边、deg≈20–36px 时印刷号高 0.93–0.94deg、底边离谱线上线
// 0.45–0.51deg；计数字形高 2.4–2.6deg、底边离谱线上线 0.68–0.74deg。
// 所有单位都是 deg=谱线间距；P/V 共用同一套阈值。
// 计数字形额外补了 P 页实测的粗衬线字体软模板（旧 16x24 模板是细字，3/4/5 会互相误读），
// 旧模板仍作为回退；样本来源见 printed_count.cpp 的 kCountSoftHex 注释。
// 本文件只做单系统编排：印刷号读取(printed_number.cpp) → 计数大字(printed_count.cpp) →
// 号链校验(printed_chain_check.cpp)。

namespace aiaomr::skeleton::detail {
namespace {

PrintedChain analyze_system(const Gray& gray, const SystemCore& system,
                            const std::vector<common::Rect>& boxes, double cut,
                            const SkeletonThresholds& thresholds, int first_box_content_left) {
    PrintedChain chain;
    chain.boxes.resize(boxes.size());
    if (gray.empty() || boxes.empty() || system.staff_lines.empty() || system.deg <= 0.0) {
        return chain;
    }
    const printed::NumberScale scale = printed::number_scale(thresholds);
    printed::read_printed_numbers(gray, system, boxes, cut, thresholds, scale, chain);

    // ③ 多小节休止计数大字：只有粗条证据成立时才读（普通音乐格上方的高音符干
    // 会形成同尺寸墨团，粗条闸与"底边不贴搜索带底边"闸共同排除）。
    std::vector<uint8_t> has_bar(boxes.size(), false);
    for (std::size_t box_index = 0; box_index < boxes.size(); ++box_index) {
        has_bar[box_index] =
            printed::has_multirest_bar(gray, cut, system, boxes[box_index], thresholds,
                                       box_index == 0 ? first_box_content_left : 0);
        if (!has_bar[box_index]) {
            continue;
        }
        const printed::CountReading reading =
            printed::read_count_digit(gray, cut, system, boxes[box_index], thresholds);
        BoxPrinted& printed = chain.boxes[box_index];
        if (reading.count > 1) {
            printed.count_digit = reading.count;
            printed.confidence = std::max(printed.confidence, reading.score);
        } else if (reading.shape_seen && printed.reason.empty()) {
            printed.reason = "count_unreadable";
        }
    }

    printed::validate_printed_chain(chain, has_bar, boxes, system);
    return chain;
}

}  // namespace

PrintedChain detect_printed_chain(const Gray& gray, const SystemCore& system,
                                  const std::vector<common::Rect>& boxes, double cut,
                                  const SkeletonThresholds& thresholds,
                                  int first_box_content_left) {
    return analyze_system(gray, system, boxes, cut, thresholds, first_box_content_left);
}

}  // namespace aiaomr::skeleton::detail
