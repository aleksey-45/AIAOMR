#pragma once

// S4 印刷号链/多小节休止计数的内部辅助：模板数据与诊断证据。
// 产品入口 detect_printed_chain 声明在 internal.hpp；本头只放本模块内部共享的只读辅助。

#include <array>
#include <cstdint>
#include <vector>

#include "../internal.hpp"

namespace aiaomr::skeleton::detail {

// 旧项目 16x24 归一化数字模板（archive/.../locate/skeleton_const.py::_TEXT_DIGITS_HEX），
// 按行优先 384 位展开（1=墨）。仅供 dump/合成测试复用，不参与判定逻辑的改写。
std::array<uint8_t, 16 * 24> text_digit_bitmap(int digit);

// S4 诊断证据：单个候选字形的页面坐标与读数；只给 dump/标定/人工复核用。
struct PrintedGlyphEvidence {
    common::Rect rect;
    int digit{-1};                // 模板读数；-1=未读
    float score{0.0f};            // 最高模板余弦分
    float gap_deg{0.0f};          // 底边到五线谱最上线的距离（deg）
    bool count_candidate{false};  // true=多小节休止计数大字，false=印刷小节号
    bool accepted{false};         // 是否被采纳进 BoxPrinted
};

// 只读单系统局部证据；与 detect_printed_chain 同一套判据，供诊断导出。
std::vector<PrintedGlyphEvidence> printed_glyph_evidence(
    const Gray& gray, const SystemCore& system,
    const std::vector<common::Rect>& boxes, double cut, bool video_scale = false,
    const SkeletonThresholds& thresholds = {});

}  // namespace aiaomr::skeleton::detail
