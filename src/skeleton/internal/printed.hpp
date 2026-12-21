#pragma once

// skeleton 内部印刷小节号链与多小节休止计数（S4）：单系统局部 BoxPrinted 链的检测入口，
// 以及诊断/单测复用的旧 16x24 数字模板访问。
// 只读单系统局部证据；跨系统号链与 multi_rest_count 拼装在 api 层。
// 依赖 system_detect.hpp（SystemCore/Gray）；不依赖 header/结构记号。
// 坐标均为 purified page 坐标；不跨层暴露。

#include <array>
#include <cstdint>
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
