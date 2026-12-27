#pragma once

// measure 层内部工具（M3-TAB）：坐标/单位约定、TAB 线位校验、导出文件命名与统计。
// 内部头，只允许 src/measure/ 内 include，不进入 public API。

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail {

// 坐标系：裁片左上角原点、像素；x 向右、y 向下（同 common::Image）。
// 单位：所有几何长度阈值以 TAB 弦距（相邻 TAB 弦线中位间距，裁片像素）为单位；
// x_ratio = 列中心 x / 裁片宽（0..1）。线位是 skeleton 换算到裁片坐标的 float y。
// 输入契约：内部函数只收 skeleton::MeasureInput（或局部图/线位），不收整页/全局结构。
enum class LineCheck {
    kOk,      // 线位可用
    kFatal,   // 裁片结构非法 -> E_MEASURE_FAILED
    kAbstain, // 线位可读但本格无法判 -> Abstain（不猜）
};

struct LineGeometry {
    LineCheck status{LineCheck::kOk};
    std::string reason; // kFatal/kAbstain 时的原因码
};

// 校验 TAB 线位：非空、有限、严格递增、落在裁片内（允许少量外扩），
// 并检查 tab_lines 弦数与 context.strings 是否一致。staff_lines 不参与（节奏层已移出本层）。
LineGeometry check_line_geometry(const common::Image& image, const std::vector<float>& tab_lines,
                                 const MeasureContext& context);

// 导出内核：dump 写 measure.json，保证中间产物与人工审核材料同源、可复现。
common::Result<void> write_result_json(const MeasureResult& result,
                                       const std::filesystem::path& path);

// 子图按需裁切：skeleton 可以只留整格 image + box（SkeletonOptions.keep_crop_sub_images
// = false）。这些 helper 在子图缺席时按 box 从 input.image 现裁到 scratch，并返回引用；
// 线位（staff_lines/tab_lines/rows[].lines）本来就相对子图左上角，口径不变。
const common::Image& staff_input(const skeleton::MeasureInput& crop, common::Image& scratch);
const common::Image& tab_input(const skeleton::MeasureInput& crop, common::Image& scratch);
// 行图：row_images[row_index] 优先（owned RowCrop 清洗图）；缺图按 row.local_box 从 crop.image
// 现裁到 scratch。row_index 是 row 在 crop.rows 的下标（行图与 rows 同下标对齐）。
const common::Image& row_input(const skeleton::MeasureInput& crop, const skeleton::MeasureRow& row,
                               std::size_t row_index, common::Image& scratch);

// T17：读单个 kept staff 行的休止（行图 row-local 读，再平移回 crop.image 帧；不合并、不读
// TAB）。row 必须来自 crop.rows；row_index 为其下标；symbols 为该行 row-local 符号（可为
// nullptr）。失败返回 Error。
common::Result<RestData> read_rests_row_in_crop(const skeleton::MeasureInput& crop,
                                                const skeleton::MeasureRow& row,
                                                std::size_t row_index, const MeasureData& tab,
                                                const RestOptions& options,
                                                const StaffSymbols* symbols);

// 跨小节 tie/slur 补检的显式帧入口（measure 内部）：crops[i] 提供 index/deg/staff_lines 等
// 元数据；frames[i] 非空时直接作为第 i 格的 staff 帧（行/跨帧投影引用窗口图像或 local_box
// 现裁的 scratch，不深拷整图），为空或越界时按 crops[i] 的 staff_image→staff_local_box→image
// 口径取图（公开 complete_cross_measure_connectors 与整格投影走这一支）。
void complete_cross_measure_connectors_frames(std::span<const skeleton::MeasureInput> crops,
                                              std::span<const common::Image* const> frames,
                                              std::span<const skeleton::MeasureNeighbor> neighbors,
                                              std::span<StaffSymbols> symbols);

// 整曲汇总计数：cells=显示格数、columns=列数、notes=音数、abstained=弃权格数。
struct ResultSummary {
    int cells{0};
    int columns{0};
    int notes{0};
    int abstained{0};
};

ResultSummary summarize(const MeasureResult& result);

// warning 的统一 JSON 形状（code/message/where=[x,y,x1,y1] 或 null），供 measure.json、
// audit.json、rests.json 共用，避免同一字段出现两种 where 编码。
common::Json warning_json(const Warning& warning);

} // namespace aiaomr::measure::detail
