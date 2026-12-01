#pragma once

// 印刷数字 0-9 的 16x24 二值模板（按行打包 hex，np.unpackbits 口径）。
// 数据源自旧 v0 skeleton_const.py::_TEXT_DIGITS_HEX；skeleton 的印刷号/拍号数字共用这一份。
// measure 的 TAB 品数字形用独立软模板（src/measure/tab/tab_glyph_templates.cpp），不读本表。
// 只允许 src/skeleton/ 内 include；不对外暴露。
#include <array>
#include <string_view>

namespace aiaomr::skeleton::detail {

// 每行一个 16x24 位图 hex，单行不可拆；关格式化避免把模板数据重排。
// clang-format off
inline constexpr std::array<std::string_view, 10> kTextDigitsHex = {
    "0ff01ff83e7c3c3c781ef81ff81ff81ff80ff00ff00ff00ff00ff00ff00ff01ff81ff81ff81f781e3c3c3e7c1ff80ff0",
    "07800f801f8007800780038003800380038003800380038003800380038003800380038003800380038007c007c00fe0",
    "1ff01ff83ffc7cfef07ee03e001e001e001e001c003c00380038007000e000c00180030006000c011c077fffffffffff",
    "0ff01ff83ff8707c603c003c003c00380078007001f003fc03fc00fe003f001f001f000f000e001e001cfc38fff0ffe0",
    "007c007c00fc00fc01fc03fc03fc077c0e7c1c7c1c7c387c707cf07cffffffffffff007c007c007c007c007c00380038",
    "07fe07fe0ffc0e001c003c003f007fc03ff00ff801fc007c003e001e001f001f000e000e001c003cf078fff0ffe0ffc0",
    "00fc01f003c00f801f001e003c003c007de0fff8fffcf83ef03ff01ff01ff01ff00ff00ff81ff81e781c3c381e701ff0",
    "7fff7ffffffef03cc01c801c00380038003800700070007000f000e000e001c001c001c003c003800380078007000700",
    "1ff03c78783cf01ef01ef01ef81cfc3c7e783ff01fe00fe00ff03ff878fcf87ef03ef01ff01ff00ff01e781c3c381ff0",
    "1ff01ff03c78f83cf03cf03ef01ff01ff01ff01ff01ff81ffc3f3ffe1ffe077c007c007800f001f003e007801f007e00",
};

// clang-format on

} // namespace aiaomr::skeleton::detail