#pragma once

// TAB 品数字形模板数据（M3b）：纯数据表 + 访问器，判据/分类逻辑在 tab_glyphs.cpp。
// 内部头，只允许 src/measure/ 内 include。

#include <string_view>
#include <vector>

namespace aiaomr::measure::detail {

// 16x24 灰度软模板：6bit 量化（每像素 2 个 hex 字符，0x00–0x3f），行优先 768 字符/张。
// 数据 = 0-9 每类 3 个（1 个中心模板 + 2 个特殊变体）+ 闷音 X 3 个；来源与选法见 .cpp 头。
struct SoftTemplateHex {
    int digit{0};
    std::string_view hex;
};

// 0-9 品数模板（每类 3 个：中心 + 两个差异较大的变体）。
const std::vector<SoftTemplateHex>& soft_digit_hex();

// 闷音 X 模板（标签 10）。
const std::vector<SoftTemplateHex>& mute_digit_hex();

}  // namespace aiaomr::measure::detail
