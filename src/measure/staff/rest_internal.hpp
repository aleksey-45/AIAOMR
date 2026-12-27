#pragma once

// measure 层内部共享：休止候选块与结构签名；staff.rest 内部共用。

#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/glyph_match/glyph_match.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../internal/image.hpp"

namespace aiaomr::measure::detail::rest {

struct Component {
    common::Rect box;
    std::vector<uint8_t> mask; // bbox-local, 1 = ink（已忽略谱线行）
    int ink{0};
    bool touches_band_edge{false}; // bbox 贴分析带上下界：字形可能被带裁断，不算完整候选
};

struct Features {
    common::Rect box;
    double width_deg{0};
    double height_deg{0};
    double area_deg2{0};
    double fill{0};
    double aspect{0};
    int hooks{0};
    int top_line{-1};
    int bottom_line{-1};
    int line_index{-1};
    enum class Anchor { kNone, kHang, kSit } anchor{Anchor::kNone};
};

// 线位最近索引（候选结构签名与模板结果共用同一口径）。
inline int nearest_line_index(double y, const std::vector<float>& lines) {
    int best = -1;
    double best_distance = 1e9;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const double distance = std::abs(y - static_cast<double>(lines[i]));
        if (distance < best_distance) {
            best_distance = distance;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// 在已灰度化的裁片上做带内 Otsu 二值化 + 谱线忽略 + 连通域 + 碎片合并；返回裁片坐标候选块。
std::vector<Component> find_components(const cv::Mat& gray, const std::vector<float>& lines,
                                       double deg, const RestThresholds& thresholds);

// 线位 + 结构签名；不判类型。
Features extract_features(const Component& component, const std::vector<float>& lines, double deg);

// ---- 模板路径（rest_template.cpp）：单模板初筛 + 多原型复核 ----
// symbols 用于屏蔽 notehead/stem/beam，并排除与已接受临时记号重叠的候选；flags 不屏蔽。
// 模板按 deg 等比缩放并按 deg 缓存；匹配时不再把原型拉伸到候选框尺寸。
std::span<const common::glyph_match::BinaryTemplate> rest_templates_for_deg(double deg);

std::vector<StaffRest> match_rest_templates(const skeleton::MeasureInput& crop,
                                            const StaffSymbols* symbols, cv::Mat ink_rich,
                                            const std::vector<Component>& components);

// 把模板找到的四/八/十六/三十二分并入 rests：合并 guard 由 rest_decision 判定，
// 这里只按 Decision 删除/追加；全/二结构法结果保持原样。
void merge_template_rests(std::vector<StaffRest>& rests, const skeleton::MeasureInput& crop,
                          const StaffSymbols* symbols, cv::Mat ink_rich,
                          const std::vector<Component>& components);

// 附点休止：只在已检出休止字形的右侧找小圆点；不整格扫描。
void detect_rest_dots(const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
                      std::vector<StaffRest>& rests);

// cells.cpp 专用：传入已从 crop.image（legacy 单行）算好的 InkMasks（与 audit 共用同一张
// ink_rich）；keep_ink_rich=true 时模板路径不 move 这张图（内部 clone，保留给 audit 读）。
common::Result<RestData> read_rests_with_ink(const skeleton::MeasureInput& crop,
                                             const MeasureData& tab, const RestOptions& options,
                                             const StaffSymbols* symbols, InkMasks& ink,
                                             bool keep_ink_rich);

} // namespace aiaomr::measure::detail::rest
