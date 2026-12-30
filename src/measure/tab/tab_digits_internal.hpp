#pragma once

// tab_digits.cpp 拆分后的内部接线：连通域/候选/分块的中介类型与跨 TU 声明。
// 只允许 src/measure/tab/ 内 include。

#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "tab_digits.hpp"

namespace aiaomr::measure::detail {

// 块/整格原因码（报告、overlay、annotations 共用同一份字符串）。
inline constexpr const char* kReasonTooManyGlyphs = "too_many_glyphs";
inline constexpr const char* kReasonStringUnknown = "string_unknown";
inline constexpr const char* kReasonStringOutOfRange = "string_out_of_range";
inline constexpr const char* kReasonGlyphUnreadable = "glyph_unreadable";
inline constexpr const char* kReasonLeadingZero = "leading_zero";
inline constexpr const char* kReasonMissingLines = "missing_tab_lines";
inline constexpr const char* kReasonSpacingInvalid = "tab_spacing_invalid";
inline constexpr const char* kReasonBandTooSmall = "tab_band_too_small";
inline constexpr const char* kReasonBlankCrop = "blank_crop";

struct Component {
    int x{0}; // 外接框（band 内坐标）
    int y{0};
    int width{0};
    int height{0};
    int area{0};
};

// 连通域 + 像素标签图；标签图用于精确取某个连通域的掩码（外接框内可能混入别的墨迹）。
struct ComponentMap {
    std::vector<Component> components;
    std::vector<int> labels;
    int width{0};
    int height{0};
};

// TAB 弦带内的二值墨迹与 8 连通域（ink 行为 band 内行号，列与裁片 x 对齐）。
struct TabBand {
    int top{0}; // band 顶边在裁片内的 y
    int height{0};
    std::vector<uint8_t> ink;
    ComponentMap map;
};

struct Candidate {
    int x{0}; // 裁片坐标
    int y{0};
    int width{0};
    int height{0};
    int line{-1};  // 0 = 最上面那根 TAB 弦；-1 = 没落到弦上
    int label{-1}; // 连通域编号（同一块内不会重复）
    bool paren{false};
    std::vector<uint8_t> mask;
    bool x_like{false}; // 不满足数字尺寸带、但落在闷音 X 候选包络内（尺寸随字体而变）
};

uint8_t gray_of(const common::Image& image, int x, int y);

// 8 连通域：band 内二值墨迹标记成组件；行优先扫描，确定性。
ComponentMap components_of(const std::vector<uint8_t>& ink, int width, int height);

std::vector<uint8_t> component_mask(const ComponentMap& map, int label, int x, int y, int width,
                                    int height);

int nearest_line(const std::vector<float>& tab_lines, double center_y, double max_distance);

double median_int(std::vector<int> values);

int line_sort_key(const Candidate& candidate);

// TAB 相邻弦线的中位间距（px）；少于 2 条线或不可用（<=1px）时返回 0。
double tab_spacing(const std::vector<float>& tab_lines);

// 裁片 → 弦带二值墨迹 + 连通域。返回 nullptr 表示可用，否则是整格原因码
// （tab_band_too_small / blank_crop）。
const char* build_tab_band(const common::Image& image, const std::vector<float>& tab_lines,
                           double band_pad, TabBand& band);

// 共享候选管线准备（生产 scan_tab_digits 与训练导出同源）：弦距→弦带→候选初筛→滑音剔除。
// 成功返回 nullptr，否则整格原因码（tab_spacing_invalid / tab_band_too_small / blank_crop）。
const char* prepare_tab_candidates(const common::Image& image, const std::vector<float>& tab_lines,
                                   const ReadOptions& options, TabBand& band, double& spacing,
                                   std::vector<Candidate>& candidates);

// 字形候选：尺寸/面积/括号/X 形状初筛 + 落弦 + 墨迹掩码。
std::vector<Candidate> build_tab_candidates(const TabBand& band,
                                            const std::vector<float>& tab_lines, double spacing,
                                            const MeasureThresholds& thresholds);

// 滑弦斜线剔除：同弦内比中位高明显矮、且宽不小于高的是 `/`、`\`，不是品数。
void filter_slide_candidates(std::vector<Candidate>& candidates,
                             const std::vector<float>& tab_lines,
                             const MeasureThresholds::TabDigits& digits);

// 按（弦线, x）排序后，把同弦、间隙 <= glyph_gap 的相邻字形并成块；X 候选不并块。
std::vector<std::vector<Candidate*>>
group_tab_candidates(std::vector<Candidate>& candidates, double spacing,
                     const MeasureThresholds::TabDigits& digits);

// 逐块求外接框/剥离括号/读字形/给原因码，追加到 blocks；不排序。
void build_tab_blocks(std::vector<std::vector<Candidate*>>& groups, const MeasureContext& context,
                      const ReadOptions& options, std::vector<TabBlock>& blocks);

// 输出按（块中心 x, string, reason）升序：与连通域扫描顺序解耦，保证两跑一致。
void sort_tab_blocks(std::vector<TabBlock>& blocks);

} // namespace aiaomr::measure::detail
