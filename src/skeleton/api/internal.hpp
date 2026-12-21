#pragma once

// skeleton api 模块内部共享（非 public）：
// - 裁片构建：CellContext/build_measure_cell/fill_measure_rows 与系统 header 切割
//   （measure_cell.cpp、measure_cell_rows.cpp、header_cut.cpp）；
// - 页级收集：ConsumedSystem/PageRuntime/collect_page_systems（page.cpp）；
// - 单行处理：SystemPlan/ensure_plan_*/process_system_plan（system_plan.cpp）；
// - V 行兜底：recover_uncovered_rows（recover.cpp）；
// - UI 伪小节清理：sanitize_ui_barline_boxes（ui_barline.cpp）；
// - 收口 meta：finalize_meta/reorder_summary（finalize.cpp）。
// 不跨层暴露；只允许 src/skeleton/api/*.cpp 使用。

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "aiaomr/skeleton/api.hpp"

#include "../internal/header.hpp"
#include "../internal/image.hpp"
#include "../internal/printed.hpp"
#include "../internal/structure_marks.hpp"
#include "../internal/system_detect.hpp"

namespace aiaomr::skeleton {

// 追加一条 warning；调用顺序即产物顺序（不排序、不去重）。
void add_warning(SkeletonResult& result, std::string code, std::string message,
                 std::optional<common::Rect> where = std::nullopt);

namespace detail {

// 找上/下两个谱带之间整行无墨的分隔行；返回页面 y，-1 表示没有。
int find_blank_split(const Gray& gray, const common::Rect& box,
                     const std::vector<float>& upper_lines, const std::vector<float>& lower_lines,
                     double cut);

// 系统 header 切线结果：row_cut_x 为每行 header 切线（页面 x；0=不切），
// header_clipped 表示首格左缘已裁掉 header。
struct HeaderCut {
    std::vector<int> row_cut_x;
    bool header_clipped{false};
};

// 系统 header 切割：单 staff 行整格按 header 切线左移；多 staff 行逐行按各自 header 切线。
// 会就地裁 boxes（首格）并追加 header_cut_unsafe warning。
HeaderCut cut_system_header(const Gray& gray, const SystemCore& system, const SystemHeader& header,
                            std::vector<common::Rect>& boxes, const common::Rect& content,
                            double cut, const SkeletonThresholds& thresholds,
                            SkeletonResult& result);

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
    double cut{0.0};            // adaptive_cut(gray)
    int page_index{0};          // 0 起
    int system_index{0};        // 1 起（跨页全局）
    int neighbor_top{0};        // 上一系统 bottom（页面 y）；0=无
    int neighbor_bottom{0};     // 下一系统 top（页面 y）；页高=无
    bool keep_sub_images{true}; // false：不预存 staff_image/tab_image/rows[].image
    // 逐小节左缘签名字形（系统内换调/换谱号/换拍号）；构建裁片时据此左移。
    const std::vector<std::vector<SignatureGlyph>>* signatures{nullptr};
};

// 构建一格裁片：边界装饰裁切、纵向外扩、crop、printed/多小节休止、rows 构建。
// 返回 false 表示裁片为空（已追加 measure_crop_empty warning，调用方按 0 占位、不增格号）。
bool build_measure_cell(const CellContext& ctx, std::size_t box_index, int& measure_index,
                        int& expected_printed, SkeletonResult& result, MeasureCrop& measure);

// 按系统行切分已裁出的单格（staff+TAB 或 staff 多行）：填 rows/兼容字段/子裁片与 slide 邻域。
// box_index=0 表示系统首格：TAB 行左缘的 "TAB" 谱号字样在这里裁掉（不进 measure）。
void fill_measure_rows(const CellContext& ctx, const std::vector<int>& signature_row_cut,
                       const common::Rect& box, std::size_t box_index, SkeletonResult& result,
                       MeasureCrop& measure);

// --- 页级收集与单行处理（page.cpp / system_plan.cpp） ---

// 一条系统在本页的来源：purify systems[]（from_purify=true）或 V 行兜底补回的行（false）。
struct ConsumedSystem {
    SystemCore core;
    common::Rect band;
    bool from_purify{false};
    bool deg_estimated{false};
    std::vector<purify::MergePart> merged_from;
    double merge_confidence{1.0};
};

// 一页的运行期上下文（灰度/阈值/内容框）；V 排序时需要跨页保留所有页的灰度。
struct PageRuntime {
    const purify::PurifiedPage* page{nullptr};
    int page_index{0};
    Gray gray;
    common::Rect content;
    double cut{0.0};
};

// 一个待处理的 system 行。V：先收集全部页的行、按印刷号排序后再处理；
// P/S：逐页收集后立即按原顺序处理（等价旧路径）。
struct SystemPlan {
    int page_index{0};
    std::size_t page_pos{0}; // 原页内顺序位置（0 起）
    ConsumedSystem consumed;
    std::vector<common::Rect> boxes;
    PrintedChain printed;
    bool boxes_ready{false};
    bool printed_ready{false};
    int first_printed{0};  // 行首第一个 >0 印刷号（排序 key）；0=缺号
    int original_index{0}; // 跨页收集顺序（0 起）
};

// 一页的 system 收集：只消费 purify systems；页面 systems 为空时记 skeleton_systems_missing
// 并返回空列表（不回退整页检测）。
std::vector<ConsumedSystem> collect_page_systems(const purify::PurifiedPage& page, int page_index,
                                                 const common::Rect& content, const Gray& gray,
                                                 double cut, const SkeletonOptions& options,
                                                 bool& polish_warned, SkeletonResult& result);

// 懒计算 plan 的小节框（P/S 在处理方法里算，保持 warning 顺序与旧路径一致）。
void ensure_plan_boxes(SystemPlan& plan, const PageRuntime& page, const SkeletonOptions& options,
                       SkeletonResult& result);

// 懒计算印刷号链；行首第一个 >0 号作为该行排序 key（V 收集阶段用）。header 提供首格
// 谱号+调号右缘，供多小节粗条把 header 区从格宽分母里去掉（缺省=不去头）。
void ensure_plan_printed(SystemPlan& plan, const PageRuntime& page, const SkeletonOptions& options,
                         SkeletonResult& result, const SystemHeader* header = nullptr);

// 处理一个 system 行：layout/detection/cells/记号映射/header 回填。顺序与旧单页循环一致；
// neighbor_top/neighbor_bottom 是本行在页面上的上下硬边界（排序后不连续时退回 0/页高）。
void process_system_plan(SystemPlan& plan, const PageRuntime& page, int neighbor_top,
                         int neighbor_bottom, const SkeletonOptions& options,
                         SkeletonResult& result, std::vector<HeaderRef>& headers,
                         std::vector<SignatureGlyph>& mid_measure_glyphs, int& system_index,
                         int& measure_index, int& expected_printed);

// V 行模式页兜底：在未被任何 system core 覆盖、且高度足够容纳一整行的空档里做容错行
// 检测并把行补回 systems；require_origin=true 时只处理带跨帧合并证据的空档。
void recover_uncovered_rows(const PageRuntime& page, std::vector<ConsumedSystem>& systems,
                            const SkeletonOptions& options, SkeletonResult& result,
                            bool require_origin = true);

// 窄格 + 边界是彩色 UI 竖线 + 格内无字形墨三条同时满足才并入相邻真小节；只改 boxes。
void sanitize_ui_barline_boxes(const common::Image& image, const SystemCore& system, double cut,
                               std::vector<common::Rect>& boxes,
                               std::vector<SkeletonWarning>& warnings,
                               const purify::Mask* page_mask, const common::Rect& content);

// 全局 meta：首系统值 + 变化点；缺印不等于变化（只在 explicit 且不同时记变化）。
void finalize_meta(SkeletonResult& result, const std::vector<HeaderRef>& headers);

// 重排 warning 摘要：只列发生位置变化的行（orig->new），太多时截断。
std::string reorder_summary(const std::vector<int>& order);

} // namespace detail
} // namespace aiaomr::skeleton
