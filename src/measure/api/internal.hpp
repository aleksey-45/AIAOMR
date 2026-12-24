#pragma once

// measure 读取（read_measure）子模块的内部类型与跨 TU 接口（不对外暴露）：
//   read_measure.cpp      公共入口 read_measure 编排 + SlideKind 名字
//   crop_input.cpp        裁片输入选择与左右邻域拼接
//   tab_columns.cpp       数字块 → TabColumn 分组与证据装配
//   tab_slide_binding.cpp 滑音检测结果 → 数字块左右侧绑定
//   json.cpp              measure.json 序列化
// 内部头，只允许 src/measure/ 内 include。

#include <optional>
#include <string>
#include <vector>

#include "../internal.hpp"
#include "../tab/tab_slides.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail {

// 裁片输入 staff_input / tab_input / row_input 的声明在层内部头 ../internal.hpp（staff/ 也用），
// 本头只补读取子模块自己新增的 extended_slide_image。

// M-79：把 cell 的 TAB 图与左右邻域条横向拼接，只给 slide 检测用（跨小节线斜线）。
// 返回拼接图；left_width 为左侧条宽度（无邻域时为 0，调用方仍用原图）。
common::Image extended_slide_image(const common::Image& image, const common::Image& left,
                                   const common::Image& right, int* left_width);

// 弦号字母（4 弦贝斯按用户约定：4=G, 3=D, 2=A, 1=E；其它弦号退化为 "s<number>"）。
std::string string_letter(int number);

// 一个数字块左右两侧的滑音（同侧最多一条）。mark_* 是 TabSlideBinding::slides 的下标，
// -1 = 该侧没有滑音；group_columns 填进对应 TabNote 并 push 证据。
struct TabBlockSlides {
    std::optional<SlideKind> in;
    std::optional<SlideKind> out;
    int mark_in{-1};
    int mark_out{-1};
};

// 一个 cell 的滑音结果：slides 是已接受的斜线，block_slides 按数字块下标对齐。
// 用下标而不是指针，避免 slides 容器回填后悬空。
struct TabSlideBinding {
    std::vector<TabSlide> slides;
    std::vector<TabBlockSlides> block_slides;
};

// 可读块 → TabColumn 分组：按块中心 x 升序，中心差 <= columns.chord_gap_deg x 弦距视为同列；
// 列内按弦号升序（TAB 和弦顺序）；同列同弦重复丢后出现者并进 evidence（原因码，不猜）。
// 滑音按块关联填进 TabNote.slide_in/slide_out，并 push tab_slide 证据（box=斜线框、points=墨迹）。
// x_ratio = 列中心 x / TAB 读取裁片宽（tab_image → tab_local_box → crop.image；0..1，见
// api.hpp 归一化口径；页面 x 由 skeleton::tab_page_x 重建）。
std::vector<TabColumn> group_columns(const std::vector<TabBlock>& blocks, double spacing,
                                     int image_width, const MeasureThresholds& thresholds,
                                     const TabSlideBinding& binding,
                                     std::vector<Evidence>& evidence);

// 滑音检测 + 绑定（M-79）：纯几何，必须在数字块确定之后、分组之前跑；先跑本格原图，
// 再用“本格 + 左右邻域条”扩展图补跨 cell 边界的斜线，映射回本格后只接受贴边的截断斜线。
// 返回按 scan.blocks 下标对齐的绑定（同块同侧最多一条，检测器已保证）。
TabSlideBinding detect_block_slides(const skeleton::MeasureInput& crop, const common::Image& image,
                                    const TabScan& scan, const ReadOptions& options);

} // namespace aiaomr::measure::detail
