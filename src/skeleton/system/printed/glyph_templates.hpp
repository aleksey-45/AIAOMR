#pragma once

// 印刷数字 0-9 的 16x24 模板：统一 common::GlyphTemplate 记录。
// 数据源自旧 v0 skeleton_const.py::_TEXT_DIGITS_HEX；skeleton 的印刷号/拍号数字共用。
// skeleton 的 raw/dilate1/dilate2 三粗细变体在 matching 侧派生，不在此存储。
// 只允许 src/skeleton/ 内 include；不对外暴露。
#include <array>
#include <string_view>

#include "aiaomr/common/glyph_template.hpp"

namespace aiaomr::skeleton::detail {

// 每行一个 16x24 位图 hex（二进制打包）；关格式化避免把模板数据重排。
// clang-format off
inline constexpr std::array<common::GlyphTemplate, 10> kTextDigits = {{
    {16, 24, 0, common::GlyphTemplateEncoding::kBinaryPacked,
     "0ff01ff83e7c3c3c781ef81ff81ff81ff80ff00ff00ff00ff00ff00ff00ff01ff81ff81ff81f781e3c3c3e7c1ff80ff0"},
    {16, 24, 1, common::GlyphTemplateEncoding::kBinaryPacked,
     "07800f801f8007800780038003800380038003800380038003800380038003800380038003800380038007c007c00fe0"},
    {16, 24, 2, common::GlyphTemplateEncoding::kBinaryPacked,
     "1ff01ff83ffc7cfef07ee03e001e001e001e001c003c00380038007000e000c00180030006000c011c077fffffffffff"},
    {16, 24, 3, common::GlyphTemplateEncoding::kBinaryPacked,
     "0ff01ff83ff8707c603c003c003c00380078007001f003fc03fc00fe003f001f001f000f000e001e001cfc38fff0ffe0"},
    {16, 24, 4, common::GlyphTemplateEncoding::kBinaryPacked,
     "007c007c00fc00fc01fc03fc03fc077c0e7c1c7c1c7c387c707cf07cffffffffffff007c007c007c007c007c00380038"},
    {16, 24, 5, common::GlyphTemplateEncoding::kBinaryPacked,
     "07fe07fe0ffc0e001c003c003f007fc03ff00ff801fc007c003e001e001f001f000e000e001c003cf078fff0ffe0ffc0"},
    {16, 24, 6, common::GlyphTemplateEncoding::kBinaryPacked,
     "00fc01f003c00f801f001e003c003c007de0fff8fffcf83ef03ff01ff01ff01ff00ff00ff81ff81e781c3c381e701ff0"},
    {16, 24, 7, common::GlyphTemplateEncoding::kBinaryPacked,
     "7fff7ffffffef03cc01c801c00380038003800700070007000f000e000e001c001c001c003c003800380078007000700"},
    {16, 24, 8, common::GlyphTemplateEncoding::kBinaryPacked,
     "1ff03c78783cf01ef01ef01ef81cfc3c7e783ff01fe00fe00ff03ff878fcf87ef03ef01ff01ff00ff01e781c3c381ff0"},
    {16, 24, 9, common::GlyphTemplateEncoding::kBinaryPacked,
     "1ff01ff03c78f83cf03cf03ef01ff01ff01ff01ff01ff81ffc3f3ffe1ffe077c007c007800f001f003e007801f007e00"},
}};
// clang-format on

} // namespace aiaomr::skeleton::detail
