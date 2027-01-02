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

// 谱线实际墨迹行段（页面绝对坐标，上下沿包含）：只收录在 [x0,x1) 内具有贯通横 run 的
// 墨迹行；线中心只用来限定邻线之间的搜索窗，线厚来自该局部墨迹，不用固定半径。
struct LineInkSpan {
    int top{-1};
    int bottom{-1};
    bool valid() const {
        return top >= 0;
    }
};

// 谱带墨迹掩码：1=ink。erase_rows 里的谱线按实际墨迹逐像素擦除：只清零纯谱线像素，
// 与谱线相交的字形笔画保留；erased 记录实际擦除的逐像素 mask，供模板/切线复用。
struct InkBand {
    int origin_x{0}; // 局部 (0,0) 对应的页面坐标
    int origin_y{0};
    int width{0};
    int height{0};
    std::vector<uint8_t> bits;
    std::vector<uint8_t> erased;         // band-local 逐像素：1=判为纯线并清零
    std::vector<LineInkSpan> line_spans; // 线带几何（页面绝对行），供 time split 忽略线带行
    // 预计算：局部 y 是否落在 line_spans 内（ink_band 生成，O(1) 查询）。空=未预计算（手工构造
    // 的 band 走 line_spans 线性检查）；at_without_line_rows 的两种路径结果逐位相同。
    std::vector<uint8_t> line_rows;

    bool empty() const {
        return width <= 0 || height <= 0 || bits.size() != static_cast<std::size_t>(width) * height;
    }
    uint8_t at(int x, int y) const {
        return bits[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)];
    }
    // 供拍号等沿用旧“线带行清空”口径的读取器：线带几何行内的墨不参与该视图。
    uint8_t at_without_line_rows(int x, int y) const {
        if (!line_rows.empty()) {
            return line_rows[static_cast<std::size_t>(y)] != 0
                       ? 0
                       : bits[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)];
        }
        const int abs_y = origin_y + y;
        for (const LineInkSpan& span : line_spans) {
            if (span.valid() && abs_y >= span.top && abs_y <= span.bottom) {
                return 0;
            }
        }
        return at(x, y);
    }
};

std::vector<LineInkSpan> line_ink_spans(const Gray& gray, double cut, int x0, int x1,
                                        const std::vector<float>& lines);

// 仅需线带几何的消费者（header 切线/空白列/TAB 谱号/soft 模板）：结果与 line_ink_mask(...).spans
// 相同（实际上下沿 + 相邻深墨行扩展），但不构建逐像素 erased mask。
std::vector<LineInkSpan> line_ink_geometry_spans(const Gray& gray, double cut, int x0, int x1,
                                                 const std::vector<float>& lines);

// 逐像素实际擦线 mask（页面坐标原点到页面坐标矩形）。erased[p]=1 仅表示该像素属于纯线且
// 被清零；字形与线交叠/越出线带的列整列不擦。spans 是各线带几何上下沿（页面绝对行）。
struct LineInkMask {
    int origin_x{0};
    int origin_y{0};
    int width{0};
    int height{0};
    std::vector<uint8_t> erased;
    std::vector<LineInkSpan> spans;
    uint8_t at(int x, int y) const {
        if (x < 0 || y < 0 || x >= width || y >= height) {
            return 0;
        }
        return erased[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)];
    }
};
LineInkMask line_ink_mask(const Gray& gray, double cut, int x0, int y0, int x1, int y1,
                          const std::vector<float>& lines);
// 切线/空白列用：线带实际上下沿 + 线中心实测容差（0.1 线距）行并集。全页空白列扫描时
// 局部纸底起伏会让线只在部分列达到 cut，实际上下沿求不出；已知线中心附近仍必须视为谱线，
// 不能把“没检测出整条线”的行当成内容墨。仅几何用途，不用于擦线/字形掩码。
std::vector<uint8_t> line_geometry_rows(int height, const std::vector<float>& lines,
                                        const std::vector<LineInkSpan>& spans);

// 截取页面矩形 [x0,x1)x[y0,y1) 的墨迹掩码；page/坐标越界自动裁剪。
// erase_rows 给谱线中心（浮点 y）；每线按实际墨迹逐像素擦纯线、保留字形笔画。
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
std::vector<ColumnRun> column_runs(const InkBand& band, int min_width, int strict_from_x = -1);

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

// 归一化画布的 L2 平方范数与余弦：逐项 double 累加（先 dot、后除 sqrt），供印刷/拍号数字
// 模板共用。调用方缓存范数；输入非负时结果非负。
double glyph_squared_norm(const GlyphCanvas& canvas);
double glyph_cosine(const GlyphCanvas& a, double norm_a, const GlyphCanvas& b, double norm_b);

// 印刷小号数字（xN 次数、ending pass）模板：16x24 归一化画布。
// 拍号数字模板是独立的 product-space BLSME 库，见 system/timesig_digits.hpp。
struct DigitTemplates {
    std::array<GlyphCanvas, 10> text; // '0'..'9'
    // 模板 L2 平方范数（逐项 double 累加，缓存后逐位相同）。
    std::array<double, 10> text_norm{};
};
const DigitTemplates& digit_templates();

// 返回 (digit, score)；score 恒有值，digit 只在 score>=accept 时给出。
// accept 来自 thresholds.marks.text_digit_accept。
std::pair<std::optional<int>, double> match_text_canvas(const GlyphCanvas& canvas,
                                                        const SkeletonThresholds& thresholds = {});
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

// 从已算好的 band 连通域按 deg 尺寸/长宽比/面积筛出候选字形并按 x 升序（复用同一次 CC）。
std::vector<GlyphComponent> filter_text_glyphs(const std::vector<GlyphComponent>& components,
                                               double deg, const SkeletonThresholds& thresholds);
// 谱表上方文字带的字形证据：按 deg 尺寸/长宽比/面积筛出候选字形并按 x 升序。
std::vector<GlyphComponent> text_glyphs(const InkBand& band, double deg,
                                        const SkeletonThresholds& thresholds);
// 按字形横向间距切成 token（xN 次数与导航候选共用）；token 内字形按 x 升序。
std::vector<std::vector<GlyphComponent>> tokenize(const std::vector<GlyphComponent>& glyphs,
                                                  double deg, const SkeletonThresholds& thresholds);
// 返回包含页面 x 的格框下标；x 落在最后一个 box 右缘之后时归到末格；找不到返回 -1。
int box_containing(const std::vector<common::Rect>& boxes, int x);

} // namespace aiaomr::skeleton::detail
