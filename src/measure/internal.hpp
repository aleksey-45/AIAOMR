#pragma once

// measure 层内部工具（M3-TAB）：坐标/单位约定、TAB 线位校验、导出文件命名与统计。
// 内部头，只允许 src/measure/ 内 include，不进入 public API。

#include <filesystem>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail {

// 坐标系：裁片左上角原点、像素；x 向右、y 向下（同 common::Image）。
// 单位：所有几何长度阈值以 TAB 弦距（相邻 TAB 弦线中位间距，裁片像素）为单位；
// x_ratio = 列中心 x / 裁片宽（0..1）。线位是 skeleton 换算到裁片坐标的 float y。
// 输入契约：内部函数只收小节图 + 相对 TAB 线位，不收 skeleton::MeasureCrop/整页/全局结构。
enum class LineCheck {
    kOk,       // 线位可用
    kFatal,    // 裁片结构非法 -> E_MEASURE_FAILED
    kAbstain,  // 线位可读但本格无法判 -> Abstain（不猜）
};

struct LineGeometry {
    LineCheck status{LineCheck::kOk};
    std::string reason;  // kFatal/kAbstain 时的原因码
};

// 校验 TAB 线位：非空、有限、严格递增、落在裁片内（允许少量外扩），
// 并检查 tab_lines 弦数与 context.strings 是否一致。staff_lines 不参与（节奏层已移出本层）。
LineGeometry check_line_geometry(const common::Image& image,
                                 const std::vector<float>& tab_lines,
                                 const MeasureContext& context);

// 导出文件命名：measure_001.overlay.png（显示格 index 1 起）。
std::string overlay_file_name(int index);

// 导出内核：dump/review_dump 共用，保证中间产物与人工审核材料同源、可复现。
bool write_result_json(const MeasureResult& result, const std::filesystem::path& path);
bool write_result_overlays(const MeasureResult& result, const std::filesystem::path& dir);
bool write_result_contacts(const MeasureResult& result, const std::filesystem::path& dir);

// 按显示格 index 找本层单格输入（overlay 需要底图/弦位；只读 MeasureFrame，不接触 skeleton）。
const MeasureFrame* find_frame(const MeasureResult& result, int index);

// 证据 kind -> 颜色（docs/spec/manual_review_spec.md §1.5/§5）；未知 kind 用低置信黄。
std::string evidence_color(const std::string& kind);

// 整曲汇总计数：cells=显示格数、columns=列数、notes=音数、abstained=弃权格数。
struct ResultSummary {
    int cells{0};
    int columns{0};
    int notes{0};
    int abstained{0};
};

ResultSummary summarize(const MeasureResult& result);

}  // namespace aiaomr::measure::detail
