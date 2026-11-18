#pragma once

// S3 header/结构记号共用工具：谱带墨迹掩码、列 run、连通域、竖笔与数字模板匹配。
// meta.cpp（谱号/调号/拍号）与 marks.cpp（小节线/反复/xN/ending/导航）共用这些工具。
// 坐标约定：InkBand 内部用「以谱带左上角为原点」的局部坐标；对外结果用页面坐标。
// 长度阈值一律写成 deg（谱线间距 px）的倍数；常量来源见各 cpp 的注释。
//
// detect_structure_marks 的 box 语义（api 层映射 measure 用）：
// - BarlineHit{box} = box 右缘处的物理小节线；single/double/final/repeatEnd 的 measure
//   就是该 box 的显示格。|: 被 measure_split 合成到系统首格内部时（P 三曲均如此），
//   box = 反复段首格；只有 |: 恰在分格边界时 box 才表示“边界左侧格”（api 需 +1，P 未出现）。
// - RepeatHit{box} = 反复终止格（读不到终止格时退化为系统末格），times=0 表示有字形但次数不可读。
// - EndingHit 的 from/to 是显示格范围（左闭右闭），pass=0 表示不可读（当前实现要求 pass 可读才记录）。

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "../internal.hpp"

namespace aiaomr::skeleton::detail {

// 谱带墨迹掩码：1=ink。erase_rows 里给的行（通常是已知谱线行）会被抹掉，
// 否则谱线会把上下相邻的字形粘成一块，字形尺寸判据全部失真。
struct InkBand {
    int origin_x{0};   // 局部 (0,0) 对应的页面坐标
    int origin_y{0};
    int width{0};
    int height{0};
    std::vector<uint8_t> bits;

    bool empty() const {
        return width <= 0 || height <= 0 ||
               bits.size() != static_cast<std::size_t>(width) * height;
    }
    uint8_t at(int x, int y) const {
        return bits[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)];
    }
};

// 截取页面矩形 [x0,x1)x[y0,y1) 的墨迹掩码；page/坐标越界自动裁剪。
// erase_rows 给已知谱线行（浮点 y），按 erase_pad 像素抹掉；erase_wide_rows=true 时
// 额外抹掉"横向几乎满带"的行（谱线中心估偏时兜底）——只给窄带（header/圆点窗）用，
// 宽带（谱表上方文字带）不能用，否则会把水平括号整行擦掉。
InkBand ink_band(const Gray& gray, double cut, int x0, int y0, int x1, int y1,
                 const std::vector<float>& erase_rows = {}, int erase_pad = 1,
                 bool erase_wide_rows = false);

// 8 邻域连通域；坐标是 InkBand 局部坐标。不按面积过滤，由调用方按 deg 判据过滤。
struct GlyphComponent {
    int x{0};
    int y{0};
    int width{0};
    int height{0};
    int area{0};
};
std::vector<GlyphComponent> glyph_components(const InkBand& band);

// 按列投影切出的连续墨迹列段（旧 v0 header_items 的 column run 做法）。
struct ColumnRun {
    int x0{0};
    int x1{0};
    int top{0};
    int bottom{0};
    int width() const { return x1 - x0 + 1; }
};
std::vector<ColumnRun> column_runs(const InkBand& band, int min_width);

// 16x24 归一化字形画布：等比 letterbox 到 16x24 后按 sigma=0.8 高斯模糊，
// 与旧 v0 tab/glyphs.py::normalize 一致；模板匹配用余弦相似度。
struct GlyphCanvas {
    static constexpr int kWidth = 16;
    static constexpr int kHeight = 24;
    std::array<float, static_cast<std::size_t>(kWidth) * kHeight> values{};
};

GlyphCanvas decode_canvas(std::string_view hex);
GlyphCanvas normalize_mask(const std::vector<uint8_t>& bits, int width, int height);
GlyphCanvas normalize_component(const InkBand& band, const GlyphComponent& component);
double canvas_cosine(const GlyphCanvas& a, const GlyphCanvas& b);

// 印刷小号数字（xN 次数、ending pass）与拍号数字（旧 v0 只覆盖 2/4 两个模板）。
struct DigitTemplates {
    std::array<GlyphCanvas, 10> text;      // '0'..'9'
    std::array<GlyphCanvas, 2> beat_type;  // '2'、'4'
};
const DigitTemplates& digit_templates();

// 返回 (digit, score)；score 恒有值，digit 只在 score>=accept 时给出。
// accept 来自 thresholds.marks.text_digit_accept / beat_type_digit_accept。
std::pair<std::optional<int>, double> match_text_canvas(
    const GlyphCanvas& canvas, const SkeletonThresholds& thresholds = {});
std::pair<std::optional<int>, double> match_beat_type_canvas(
    const GlyphCanvas& canvas, const SkeletonThresholds& thresholds = {});
std::pair<std::optional<int>, double> match_text_digit(
    const InkBand& band, const GlyphComponent& component,
    const SkeletonThresholds& thresholds = {});
std::pair<std::optional<int>, double> match_beat_type_digit(
    const InkBand& band, const GlyphComponent& component,
    const SkeletonThresholds& thresholds = {});

// 字形列段里的竖笔（升降号/拍号的笔画），坐标是 InkBand 局部坐标。
struct Stroke {
    float center_x{0.0f};
    int top{0};
    int bottom{0};
    float width{0.0f};   // 竖笔宽度（px）
};
std::vector<Stroke> glyph_strokes(const InkBand& band, const ColumnRun& run, double deg,
                                  const SkeletonThresholds& thresholds = {});

enum class AccidentalKind { kFlat, kSharp, kNatural };
// 竖笔序列 → 升降号类别，规则同旧 v0 skeleton_printed.py::stroke_kinds。
std::vector<AccidentalKind> stroke_kinds(const std::vector<Stroke>& strokes, double deg,
                                         const SkeletonThresholds& thresholds = {});

}  // namespace aiaomr::skeleton::detail
