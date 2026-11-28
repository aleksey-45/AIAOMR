#pragma once

// skeleton api 层内部共享（非 public）：build_skeleton 编排、单格裁片构建与 meta 落表三个 TU
// 之间的声明。不跨层暴露；只允许 src/skeleton/api*.cpp 与 measure_cells.cpp 使用。

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "internal.hpp"

namespace aiaomr::skeleton {

// 追加一条 warning；调用顺序即产物顺序（不排序、不去重）。
void add_warning(SkeletonResult& result, std::string code, std::string message,
                 std::optional<common::Rect> where = std::nullopt);

namespace detail {

// 找上/下两个谱带之间整行无墨的分隔行；返回页面 y，-1 表示没有。
int find_blank_split(const Gray& gray, const common::Rect& box,
                     const std::vector<float>& upper_lines,
                     const std::vector<float>& lower_lines, double cut);

// 系统 header 切线结果：row_cut_x 为每行 header 切线（页面 x；0=不切），
// header_clipped 表示首格左缘已裁掉 header。
struct HeaderCut {
    std::vector<int> row_cut_x;
    bool header_clipped{false};
};

// 系统 header 切割：单 staff 行整格按 header 切线左移；多 staff 行逐行按各自 header 切线。
// 会就地裁 boxes（首格）并追加 header_cut_unsafe warning。
HeaderCut cut_system_header(const Gray& gray, const SystemCore& system,
                            const SystemHeader& header, std::vector<common::Rect>& boxes,
                            const common::Rect& content, double cut, SkeletonResult& result);

// header 逐行结果回填到系统 layout.rows，供 dump/下游按行使用。
void apply_row_headers(SystemLayout& layout, const SystemHeader& header);

// 单格构建输入：系统/页面上下文 + 已算好的 header 切线；引用由 build_skeleton 持有。
struct CellContext {
    const Gray& gray;
    const common::Image& page_image;
    const SystemCore& system;
    const StructureMarks& marks;
    const PrintedChain& printed;
    const std::vector<common::Rect>& boxes;
    const HeaderCut& header_cut;
    const SkeletonThresholds& thresholds;
    double cut{0.0};        // adaptive_cut(gray)
    int page_index{0};      // 0 起
    int system_index{0};    // 1 起（跨页全局）
    int neighbor_top{0};    // 上一系统 bottom（页面 y）；0=无
    int neighbor_bottom{0}; // 下一系统 top（页面 y）；页高=无
    bool keep_sub_images{true};   // false：不预存 staff_image/tab_image/rows[].image
    // 逐小节左缘签名字形（系统内换调/换谱号/换拍号）；构建裁片时据此左移。
    const std::vector<std::vector<SignatureGlyph>>* signatures{nullptr};
};

// 构建一格裁片：边界装饰裁切、纵向外扩、crop、printed/多小节休止、rows 构建。
// 返回 false 表示裁片为空（已追加 measure_crop_empty warning，调用方按 0 占位、不增格号）。
bool build_measure_cell(const CellContext& ctx, std::size_t box_index, int& measure_index,
                        int& expected_printed, SkeletonResult& result, MeasureCrop& measure);

}  // namespace detail
}  // namespace aiaomr::skeleton
