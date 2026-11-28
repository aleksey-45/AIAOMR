#include "printed_chain.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <vector>

// S4：单系统内印刷小节号 + 多小节休止计数字形。
// 判据与常量复用旧 Python v0（archive/aiaomr-python-v0/src/aiaomr/score/locate/staff/
// numbers.py、numbers_chain.py、locate/skeleton_const.py、locate/skeleton_printed.py），
// 按新页实测复核：P 页 8192 长边、deg≈20–36px 时印刷号高 0.93–0.94deg、底边离谱线上线
// 0.45–0.51deg；计数字形高 2.4–2.6deg、底边离谱线上线 0.68–0.74deg。
// 所有单位都是 deg=谱线间距。video_scale=true 时按旧 _NUMBER_VIDEO_* 尺度（V 类视频截图）。
// 计数字形额外补了 P 页实测的粗衬线字体软模板（旧 16x24 模板是细字，3/4/5 会互相误读），
// 旧模板仍作为回退；样本来源见 printed_count.cpp 的 kCountSoftHex 注释。
// 本文件只做单系统编排：印刷号读取(printed_number.cpp) → 计数大字(printed_count.cpp) →
// 号链校验(printed_chain_check.cpp) → 诊断证据。

namespace aiaomr::skeleton::detail {
namespace {

struct SystemAnalysis {
    PrintedChain chain;
    std::vector<PrintedGlyphEvidence> evidence;
};

SystemAnalysis analyze_system(const Gray& gray, const SystemCore& system,
                              const std::vector<common::Rect>& boxes, double cut,
                              bool video_scale, const SkeletonThresholds& thresholds) {
    SystemAnalysis analysis;
    PrintedChain& chain = analysis.chain;
    chain.boxes.resize(boxes.size());
    if (gray.empty() || boxes.empty() || system.staff_lines.empty() || system.deg <= 0.0) {
        return analysis;
    }
    const printed::NumberScale scale = printed::number_scale(video_scale, thresholds);
    const double deg = system.deg;
    const std::vector<printed::Token> tokens =
        printed::read_printed_numbers(gray, system, boxes, cut, video_scale, thresholds, scale,
                                      chain);

    // ③ 多小节休止计数大字：只有粗条证据成立时才读（普通音乐格上方的高音符干
    // 会形成同尺寸墨团，粗条闸与"底边不贴搜索带底边"闸共同排除）。
    std::vector<printed::CountReading> count_readings(boxes.size());
    std::vector<bool> has_bar(boxes.size(), false);
    for (std::size_t box_index = 0; box_index < boxes.size(); ++box_index) {
        has_bar[box_index] = printed::has_multirest_bar(gray, cut, system, boxes[box_index],
                                                        video_scale, thresholds);
        if (!has_bar[box_index]) {
            continue;
        }
        count_readings[box_index] = printed::read_count_digit(
            gray, cut, system, boxes[box_index], video_scale, thresholds);
        const printed::CountReading& reading = count_readings[box_index];
        BoxPrinted& printed = chain.boxes[box_index];
        if (reading.count > 1) {
            printed.count_digit = reading.count;
            printed.confidence = std::max(printed.confidence, reading.score);
        } else if (reading.shape_seen && printed.reason.empty()) {
            printed.reason = "count_unreadable";
        }
    }

    printed::validate_printed_chain(chain, has_bar, boxes, system);

    // ⑤ 诊断证据（不参与判定）。
    for (const printed::Token& token : tokens) {
        for (const printed::Glyph& glyph : token.glyphs) {
            PrintedGlyphEvidence evidence;
            evidence.rect = glyph.rect;
            evidence.gap_deg = static_cast<float>(token.gap_deg);
            evidence.count_candidate = false;
            const std::size_t position =
                static_cast<std::size_t>(&glyph - token.glyphs.data());
            evidence.digit = position < token.digits.size() ? token.digits[position] : -1;
            evidence.score = static_cast<float>(token.min_score);
            evidence.accepted =
                token.gap_deg >= scale.band_min_gap_deg &&
                token.gap_deg <= scale.band_max_gap_deg && token.size_ok && token.value > 0;
            const std::optional<int> anchor =
                printed::anchor_box(boxes, token.center_x, deg, scale.anchor_tol_deg);
            if (!anchor) {
                const double cell_end = boxes.size() > 1 ? boxes[1].x : boxes[0].x1();
                evidence.accepted = evidence.accepted && token.center_x >= boxes[0].x &&
                                    token.center_x < cell_end;
            }
            analysis.evidence.push_back(evidence);
        }
    }
    for (std::size_t box_index = 0; box_index < boxes.size(); ++box_index) {
        const printed::CountReading& reading = count_readings[box_index];
        for (const common::Rect& rect : reading.candidate_rects) {
            PrintedGlyphEvidence evidence;
            evidence.rect = rect;
            evidence.digit = reading.count > 0 ? reading.count : -1;
            evidence.score = reading.score;
            evidence.gap_deg = 0.0f;
            evidence.count_candidate = true;
            evidence.accepted = reading.count > 1;
            analysis.evidence.push_back(evidence);
        }
    }

    return analysis;
}

}  // namespace

PrintedChain detect_printed_chain(const Gray& gray, const SystemCore& system,
                                  const std::vector<common::Rect>& boxes, double cut,
                                  bool video_scale, const SkeletonThresholds& thresholds) {
    return analyze_system(gray, system, boxes, cut, video_scale, thresholds).chain;
}

std::vector<PrintedGlyphEvidence> printed_glyph_evidence(
    const Gray& gray, const SystemCore& system, const std::vector<common::Rect>& boxes,
    double cut, bool video_scale, const SkeletonThresholds& thresholds) {
    return analyze_system(gray, system, boxes, cut, video_scale, thresholds).evidence;
}

}  // namespace aiaomr::skeleton::detail
