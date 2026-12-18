#pragma once

// TAB 数字块扫描（M3-TAB）：在裁片的 TAB 弦带内找数字连通域，合并两位数、剥离括号 tie、
// 剔除滑弦斜线，按块中心 y 分配弦号，并调用 tab_glyphs 读 0-9。
//
// 坐标/单位归一化（与 api.hpp 文件头一致，用户重点确认）：
// - 进入本模块前裁片已由 skeleton 换算到裁片左上角坐标（px）；
// - 本模块所有几何长度阈值都以 TAB 弦距 tab_spacing 为单位（相邻 TAB 弦线中位间距，px），
//   不用 px、不用五线谱 deg；阈值从 MeasureThresholds.tab_digits / .glyphs 读取；
// - 输出 TabBlock.box 是裁片像素坐标（证据框/dump 用）；块中心 x 由 api 层换算成
//   x_ratio = 列中心 / 裁片宽 后分组为 TabColumn。
// 内部头，只允许 src/measure/ 内 include。

#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail {

// TAB 弦带二值化所需的最小灰度跨度（max-min）；数字块与滑音斜线检测共用的带准备门槛。
inline constexpr int kMinGraySpan = 8;

// 一个数字块（"12" 这类两位数合成一块）。readable=false 时 value=-1、reason 给原因码，
// 调用方按"不猜"处理：只记证据，不产 Note。
struct TabBlock {
    common::Rect box;                      // 块外接框（裁片像素；含被剥离的括号）
    std::vector<common::Rect> glyph_boxes; // 参与本块的品数字形框（不含括号）
    int tab_line_index{-1};                // 0 = 最上面那根弦；-1 = 没落到任何弦上
    int string{0};    // GP5 弦号：strings - tab_line_index + 1（1=最低音弦）；0=未判
    bool tied{false}; // 被一对括号夹住（`(3)` / `(12)`，不算新弹响）
    bool readable{false};
    bool mute{false};       // 闷音 X（SVG x.svg 模板，单独成块；value=0）
    int value{-1};          // 0..99；readable=false 时 -1
    double confidence{0.0}; // 块内各字形模板分的最小值
    std::string reason;     // readable=false 的原因码
};

// 一个显示格的扫描结果。reason 非空表示整格不可扫（api 层转 warning，不产块）。
struct TabScan {
    std::vector<TabBlock> blocks; // 按 (块中心 x, string, reason) 升序，确定性
    std::string reason;           // 整格不可扫原因码；空 = 可扫
    double spacing{0.0};          // TAB 弦距（裁片像素）；0 = 不可用
};

// 扫描一个小节裁片的 TAB 数字块。输入只有小节图与相对弦线（measure 输入契约）；
// 前置：image 已校验、tab_lines 至少 2 条（0/1 条由调用方按 missing_tab_lines 处理）。
// 括号 / 闷音 X 的形状候选判据（tab_shapes.cpp）。
// 括号判据 P/V 共用：高/宽是 TAB 弦距的比例带，另加形状条件“没有贯穿全高的竖笔”——
// 极窄的品数字 "1"（厚梁/视频字体）同样窄而高，但它是竖笔，不能被当成括号剥掉。
bool is_paren_shaped(int width, int height, int max_column_ink, double spacing,
                     const MeasureThresholds& thresholds);
bool is_mute_candidate(int width, int height, int area, double spacing, double min_area);

TabScan scan_tab_digits(const common::Image& image, const std::vector<float>& tab_lines,
                        const MeasureContext& context, const ReadOptions& options);

} // namespace aiaomr::measure::detail
