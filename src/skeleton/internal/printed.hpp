#pragma once

// skeleton 内部印刷小节号链与多小节休止计数（S4）：单系统局部 BoxPrinted 链的检测入口，
// 以及诊断/单测复用的旧 16x24 数字模板访问。
// 只读单系统局部证据；跨系统号链与 multi_rest_count 拼装在 api 层。
// 依赖 system_detect.hpp（SystemCore/Gray）；不依赖 header/结构记号。
// 坐标均为 purified page 坐标；不跨层暴露。

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "aiaomr/skeleton/api.hpp"

#include "system_detect.hpp"

namespace aiaomr::skeleton::detail {

struct BoxPrinted {
    int printed{0};     // 印刷小节号；0=不可读/无
    int count_digit{0}; // 该格上方多小节休止计数字形读数；0=没有/不可读
    float confidence{0.0f};
    std::string reason; // 空=正常；否则原因码，如 printed_chain_broken
};

struct PrintedChain {
    std::vector<BoxPrinted> boxes;
    std::vector<SkeletonWarning> warnings;
};

// 训练候选只读导出（不进入生产判定）：页面坐标单字框 + 1 通道二值 mask（255=墨、0=纸）。
struct TrainingGlyphSample {
    common::Rect box;
    common::Image mask;
};

std::vector<TrainingGlyphSample>
collect_number_training_glyphs(const Gray& gray, const SystemCore& system,
                               const std::vector<common::Rect>& boxes, double cut,
                               const SkeletonThresholds& thresholds);

std::vector<TrainingGlyphSample> collect_count_training_glyphs(const Gray& gray, double cut,
                                                               const SystemCore& system,
                                                               const common::Rect& box,
                                                               const SkeletonThresholds& thresholds,
                                                               int content_left = 0);

// 非 TAB（non_tab）宽口径训练候选只读导出（仅显式训练导出开关调用）：写独立
// nontab_items/ 与 nontab_masks/，不含标签/预测值；返回导出单字数，失败返回 kToolError。
struct StructureMarks;
common::Result<int> export_system_nontab_candidates(
    const Gray& gray, const SystemCore& system, const std::vector<common::Rect>& boxes,
    const std::vector<int>& box_global, const StructureMarks& marks, double cut,
    const SkeletonThresholds& thresholds, int page_index, int system_index,
    int first_box_content_left, const std::filesystem::path& dir);

// 只读单系统局部证据；跨系统号链与 multi_rest_count 拼装在 api 层。
PrintedChain detect_printed_chain(const Gray& gray, const SystemCore& system,
                                  const std::vector<common::Rect>& boxes, double cut,
                                  const SkeletonThresholds& thresholds = {},
                                  int first_box_content_left = 0);

// 旧项目 16x24 归一化数字模板（1=墨），供诊断 dump 与合成单测复用。
// 轻量声明放这里，避免测试为了取模板去 include 带 OpenCV 的 system/printed/chain.hpp。
namespace printed {
const std::array<uint8_t, 16 * 24>& digit_bitmap(int digit);
}

} // namespace aiaomr::skeleton::detail
