#pragma once

// S3 header/结构记号共用工具：谱带墨迹掩码、列 run、连通域、竖笔与数字模板匹配，
// 以及谱表上方文字带的字形筛选 / token 切分 / 格框定位。
// meta 模块（谱号/调号/拍号）与 system/marks/*.cpp（小节线/反复/xN/ending/导航）共用；
// 只在单个 TU 内使用的判据留在各自 cpp 的匿名 namespace，不往本头加。
// 坐标约定：InkBand 内部用「以谱带左上角为原点」的局部坐标；对外结果用页面坐标。
// 长度阈值一律写成 deg（谱线间距 px）的倍数；常量来源见各 cpp 的注释。

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/common/glyph_template.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../internal/image.hpp"

namespace aiaomr::skeleton::detail {

// 谱带墨迹掩码：1=ink。erase_rows 里给的行（通常是已知谱线行）会被抹掉，
// 否则谱线会把上下相邻的字形粘成一块，字形尺寸判据全部失真。
struct InkBand {
    int origin_x{0}; // 局部 (0,0) 对应的页面坐标
    int origin_y{0};
    int width{0};
    int height{0};
    std::vector<uint8_t> bits;
    std::vector<int> erased_rows; // 本带内实际擦掉的局部行（升序；供 mask/上下半合并复用）

    bool empty() const {
        return width <= 0 || height <= 0 || bits.size() != static_cast<std::size_t>(width) * height;
    }
    uint8_t at(int x, int y) const {
        return bits[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)];
    }
};

// 谱线实际墨迹行段（页面绝对坐标，上下沿包含）：只收录在 [x0,x1) 内具有贯通横 run 的
// 墨迹行；线中心只用来限定邻线之间的搜索窗，线厚来自该局部墨迹，不用固定半径。
struct LineInkSpan {
    int top{-1};
    int bottom{-1};
    bool valid() const {
        return top >= 0;
    }
};
std::vector<LineInkSpan> line_ink_spans(const Gray& gray, double cut, int x0, int x1,
                                        const std::vector<float>& lines);

// 截取页面矩形 [x0,x1)x[y0,y1) 的墨迹掩码；page/坐标越界自动裁剪。
// erase_rows 给谱线中心（浮点 y）；每线按本地实际墨迹上下沿整行擦除（line_ink_spans）。
InkBand ink_band(const Gray& gray, double cut, int x0, int y0, int x1, int y1,
                 const std::vector<float>& erase_rows = {});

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
    int width() const {
        return x1 - x0 + 1;
    }
};
std::vector<ColumnRun> column_runs(const InkBand& band, int min_width);

// 16x24 归一化字形画布：等比 letterbox 到 16x24 后按 sigma=0.8 高斯模糊，
// 与旧 v0 tab/glyphs.py::normalize 一致；模板匹配用余弦相似度。
struct GlyphCanvas {
    static constexpr int kWidth = 16;
    static constexpr int kHeight = 24;
    std::array<float, static_cast<std::size_t>(kWidth) * kHeight> values{};
};

GlyphCanvas decode_canvas(const common::GlyphTemplate& glyph);
GlyphCanvas normalize_mask(const std::vector<uint8_t>& bits, int width, int height);
GlyphCanvas normalize_component(const InkBand& band, const GlyphComponent& component);
double canvas_cosine(const GlyphCanvas& a, const GlyphCanvas& b);

// 印刷小号数字（xN 次数、ending pass）与拍号数字（旧 v0 只覆盖 2/4 两个模板）。
// beat_type_alt 是从真实页实测的第二套字体模板（MuseScore/GP8 风格）；缺的位数保持 valid=0，
// 匹配时与主模板/文字数字一起取最高分，未命中字体也能回落。
struct DigitTemplates {
    std::array<GlyphCanvas, 10> text;              // '0'..'9'
    std::array<GlyphCanvas, 2> beat_type;          // '2'、'4'
    std::array<GlyphCanvas, 10> beat_type_alt;     // '0'..'9' 备选字体
    std::array<uint8_t, 10> beat_type_alt_valid{}; // 0=该字体没有这个数字的样本
};
const DigitTemplates& digit_templates();

// 返回 (digit, score)；score 恒有值，digit 只在 score>=accept 时给出。
// accept 来自 thresholds.marks.text_digit_accept / beat_type_digit_accept。
std::pair<std::optional<int>, double> match_text_canvas(const GlyphCanvas& canvas,
                                                        const SkeletonThresholds& thresholds = {});
std::pair<std::optional<int>, double>
match_beat_type_canvas(const GlyphCanvas& canvas, const SkeletonThresholds& thresholds = {});
std::pair<std::optional<int>, double> match_text_digit(const InkBand& band,
                                                       const GlyphComponent& component,
                                                       const SkeletonThresholds& thresholds = {});
// 字形列段里的竖笔（升降号/拍号的笔画），坐标是 InkBand 局部坐标。
struct Stroke {
    float center_x{0.0f};
    int top{0};
    int bottom{0};
    float width{0.0f}; // 竖笔宽度（px）
};
std::vector<Stroke> glyph_strokes(const InkBand& band, const ColumnRun& run, double deg,
                                  const SkeletonThresholds& thresholds = {});

enum class AccidentalKind { kFlat, kSharp }; // 调号只有 ♭/♯，不存在 ♮
// 竖笔序列 → 调号升降号类别（规则同旧 v0 skeleton_printed.py：单笔=♭，双笔齐平=♯）。
std::vector<AccidentalKind> stroke_kinds(const std::vector<Stroke>& strokes, double deg,
                                         const SkeletonThresholds& thresholds = {});

// 谱表上方文字带的字形证据：按 deg 尺寸/长宽比/面积筛出候选字形并按 x 升序。
std::vector<GlyphComponent> text_glyphs(const InkBand& band, double deg,
                                        const SkeletonThresholds& thresholds);
// 按字形横向间距切成 token（xN 次数与导航候选共用）；token 内字形按 x 升序。
std::vector<std::vector<GlyphComponent>> tokenize(const std::vector<GlyphComponent>& glyphs,
                                                  double deg, const SkeletonThresholds& thresholds);
// 返回包含页面 x 的格框下标；x 落在最后一个 box 右缘之后时归到末格；找不到返回 -1。
int box_containing(const std::vector<common::Rect>& boxes, int x);

} // namespace aiaomr::skeleton::detail
