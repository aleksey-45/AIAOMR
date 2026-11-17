#pragma once

// measure 层内部工具（M3a）：坐标/单位约定、裁片几何校验、导出文件命名与统计。
// 内部头，只允许 src/measure/ 内 include，不进入 public API。

#include <filesystem>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail {

// 坐标系：裁片左上角原点、像素；x 向右、y 向下（同 common::Image）。
// 线位：skeleton 已把页面坐标换算成相对裁片的 float y（见 skeleton::MeasureCrop 注释）。
// 单位：deg = 谱线间距（裁片像素）；tick = GP5 内部时值单位；两类单位不混用。
// 输入契约：本层内部函数只收小节图 + 相对线位，不收 skeleton::MeasureCrop/整页/全局结构。
enum class LineCheck {
    kOk,       // 线位可用
    kFatal,    // 裁片结构非法 -> E_MEASURE_FAILED
    kAbstain,  // 线位可读但本格无法判 -> Abstain（不猜）
};

struct LineGeometry {
    LineCheck status{LineCheck::kOk};
    std::string reason;  // kFatal/kAbstain 时的原因码
};

// 校验小节裁片线位：staff_lines/tab_lines 非空、有限、严格递增、落在裁片内（允许 deg 级外扩），
// 并检查 tab_lines 弦数与 context.strings 是否一致。
LineGeometry check_line_geometry(const common::Image& image,
                                 const std::vector<float>& staff_lines,
                                 const std::vector<float>& tab_lines,
                                 const MeasureContext& context);

// 导出文件命名：measure_001.overlay.png（显示格 index 1 起）。
std::string overlay_file_name(int index);

// 导出内核：dump/review_dump 共用，保证中间产物与人工审核材料同源、可复现。
// 返回是否真的写出了文件（目录创建失败/编码失败返回 false，由调用方决定是否报错）。
bool write_result_json(const MeasureResult& result, const std::filesystem::path& path);
bool write_result_overlays(const MeasureResult& result, const std::filesystem::path& dir);

// 按显示格 index 找本层单格输入（overlay 需要底图与尺寸；只读 MeasureFrame，不接触 skeleton）。
const MeasureFrame* find_frame(const MeasureResult& result, int index);

// 证据 kind -> 颜色（docs/spec/manual_review_spec.md §1.5/§5）；未知 kind 用低置信黄。
// dump/review 共用同一份映射，避免两个导出文件颜色不一致。
std::string evidence_color(const std::string& kind);

// 在裁片副本上画 TAB 数字块框 + 读数字符（M3b overlay）。
// 框直接取 MeasureData.evidence（与 measure.json 同源）；读数字符用默认阈值重扫 tab_digits
// 得到（dump 不接收 ReadOptions；默认配置等于层内默认值，CLI 默认跑两者一致）。
void overlay_tab_blocks(const MeasureFrame& frame, const MeasureData& data,
                        common::Image& image);

// 整曲汇总计数；dump 的 summary 与测试共用，避免 CLI/层内两份口径。
struct ResultSummary {
    int measures{0};
    int beats{0};
    int notes{0};
    int abstained{0};
};

ResultSummary summarize(const MeasureResult& result);

}  // namespace aiaomr::measure::detail
