#pragma once

// TAB 品数字形模板数据（M3b）：统一 common::GlyphTemplate 记录 + 访问器；
// 判据/分类逻辑在 tab_glyphs.cpp。内部头，只允许 src/measure/ 内 include。

#include <vector>

#include "aiaomr/common/glyph_template.hpp"

namespace aiaomr::measure::detail {

// 16x24 灰度软模板：common::GlyphTemplate（kSoft6Bit，每像素 2 hex，0x00–0x3f）。
// 0-9 每类 1 个中心 + 2 个特殊变体（重复项已去重）+ 闷音 X 3 个；来源与选法见 .cpp 头。
const std::vector<common::GlyphTemplate>& soft_digit_hex();
const std::vector<common::GlyphTemplate>& mute_digit_hex();

} // namespace aiaomr::measure::detail
