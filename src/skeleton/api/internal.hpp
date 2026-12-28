#pragma once

// skeleton api 模块内部共享（非 public）：
// - 裁片构建：CellContext/build_measure_cell/fill_measure_rows 与系统 header 切割
//   （measure_cell.cpp、measure_cell_rows.cpp、header_cut.cpp）；
// - 系统级收集：ConsumedSystem/SystemRuntime/collect_page_systems（page.cpp）；
// - 单行处理：SystemPlan/ensure_plan_*/process_system_plan（system_plan.cpp）；
// - V 行兜底：recover_uncovered_rows（recover.cpp）；
// - UI 伪小节清理：sanitize_ui_barline_boxes（ui_barline.cpp）；
// - 收口 meta：finalize_meta/reorder_summary（finalize.cpp）。
// 坐标始终是虚拟 page 坐标；T2 起运行时像素可以是整页（迁移期页路径）或系统条
// （page_rect 窗口，存储只覆盖本系统条），所有像素访问按 page 坐标平移。
// 不跨层暴露；只允许 src/skeleton/api/*.cpp 使用。

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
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

// --- T15 目标选择 + 轨道/staff/移调解析（targets.cpp） ---
// 同一 TrackId 在各 system 的 kept-staff 形状（staff 顺序的 instrument/transpose）；
// 形状必须跨 system 一致（整轨可缺席，不允许部分 staff 缺席/重编号）。
struct TrackStaffShape {
    common::TrackId id;
    std::vector<std::pair<common::Instrument, int>> staves;

    bool operator==(const TrackStaffShape&) const = default;
};

// 跨 system 累计的目标/轨道一致性状态；由 build_skeleton 持有并传给每个 system。
struct TargetState {
    std::vector<TrackStaffShape> tracks;
    std::optional<common::TrackId> target_track;
    std::optional<int> target_staff;
};

// 选择本系统目标并按 §3.2 解析轨道（common::resolve_track_layout 单源）：
// - 有 TAB：TAB 上方最近 kept staff；instrument 必须 bass 或省略（省略→bass），clef 必须 kBass；
//   显式 `*` 必须就是该行；否则 target_not_bass / target_not_nearest / target_unknown。
// - 无 TAB：bass 候选 = kept staff（instrument bass/省略 且 clef kBass）；恰一 → 目标；
//   多个 → 显式 `*` 选定，否则 target_ambiguous；零个 → target_unknown。
// - 旧兼容：系统恰有 1 个 kept staff 且 clef unknown → 选它 + warning target_clef_unknown_legacy。
// - 同系统 >1 kept TAB → multiple_tab_rows；显式 `*` 多于一个 → target_ambiguous。
// - 轨道分组失败（非目标 unknown/sax/other、隐式重复、显式冲突）→ track_layout_invalid。
// - 同 TrackId 的 staff 形状跨 system 不一致 → track_staff_layout_mismatch；
//   目标 track/staff 跨 system 不一致 → target_track_conflict。
// 失败返回 E_SKELETON_FAILED，message 以稳定 code 开头。
common::Result<void> assign_system_tracks(SystemCore& core, const SystemHeader& header,
                                          TargetState& state, SkeletonResult& result,
                                          int system_index, int page_index);

// 上/下谱带的实际线带行并集（页面 y，1=谱线几何行）；legacy pair 系统内跨格相同，按系统预计算。
std::vector<uint8_t> blank_split_line_rows(const Gray& gray, double cut,
                                           const std::vector<float>& upper_lines,
                                           const std::vector<float>& lower_lines);

// 找上/下两个谱带之间整行无墨的分隔行；返回页面 y，-1 表示没有。
// precomputed_line_rows 非空时直接复用（同 gray/cut/lines 预计算）；空=旧路径现算。
int find_blank_split(const Gray& gray, const common::Rect& box,
                     const std::vector<float>& upper_lines, const std::vector<float>& lower_lines,
                     double cut, const std::vector<uint8_t>* precomputed_line_rows = nullptr);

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

// header 逐行结果回填到系统行（SystemCore.rows；layout.rows 随后同步），供 dump/下游按行使用。
void apply_row_headers(std::vector<SystemRow>& rows, const SystemHeader& header);

// 虚拟页坐标下的 UI mask 窗口（整页路径 origin=0；系统条路径 origin=page_rect.y）。
struct MaskView {
    const purify::Mask* mask{nullptr};
    int origin_y{0};
    bool empty() const {
        return mask == nullptr || mask->empty();
    }
    int width() const {
        return mask != nullptr && !mask->empty() ? mask->width : 0;
    }
    int storage_bottom() const {
        return origin_y + (mask != nullptr && !mask->empty() ? mask->height : 0);
    }
    bool holds(int x, int y) const {
        return mask != nullptr && !mask->empty() && x >= 0 && x < mask->width && y >= origin_y &&
               y < storage_bottom();
    }
    uint8_t at(int x, int y) const {
        return holds(x, y) ? mask->at(x, y - origin_y) : 0;
    }
};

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
    // T14：与 system.rows 对齐的 per-row owned crop；空/无 image=旧路径（从 page_image 裁）。
    const std::vector<purify::RowCrop>* row_crops{nullptr};
    // O1：legacy staff+TAB 系统的 find_blank_split 线带行并集（每系统一次，跨格复用；空=旧路径）。
    const std::vector<uint8_t>* blank_split_line_rows{nullptr};
    // T2：page_image 的虚拟页原点（整页=0；系统条=page_rect.x/y）与虚拟页宽。
    int image_origin_x{0};
    int image_origin_y{0};
    int page_width{0};
};

// 从 ctx.page_image 按虚拟 page 坐标裁片（系统条：先减 page_rect origin）。
common::Image crop_cell_image(const CellContext& ctx, const common::Rect& page_rect);

// 构建一格裁片：边界装饰裁切、纵向外扩、crop、printed/多小节休止、rows 构建。
// 返回 false 表示裁片为空（已追加 measure_crop_empty warning，调用方按 0 占位、不增格号）。
bool build_measure_cell(const CellContext& ctx, std::size_t box_index, int& measure_index,
                        int& expected_printed, SkeletonResult& result, MeasureCrop& measure,
                        MeasureCropImages& images);

// 按系统行切分已裁出的单格（staff+TAB 或 staff 多行）：填 rows/兼容字段/子裁片与 slide 邻域。
// box_index=0 表示系统首格：TAB 行左缘的 "TAB" 谱号字样在这里裁掉（不进 measure）。
void fill_measure_rows(const CellContext& ctx, const std::vector<int>& signature_row_cut,
                       const common::Rect& box, std::size_t box_index, SkeletonResult& result,
                       MeasureCrop& measure, MeasureCropImages& images);

// --- 页级收集与单行处理（page.cpp / system_plan.cpp） ---

// 一条系统在本页的来源：purify systems[]（from_purify=true）或 V 行兜底补回的行（false）。
struct ConsumedSystem {
    SystemCore core;
    common::Rect band;
    bool from_purify{false};
    bool deg_estimated{false};
    std::vector<purify::MergePart> merged_from;
    double merge_confidence{1.0};
    // T14：与 core.rows 对齐的 per-row crop（仅 multi-staff 填充；空=未提供/旧路径）。
    std::vector<purify::RowCrop> row_crops;
    // T14：multi-staff 共享小节线 x（净化页坐标，升序；不含最左起始线；空=旧/legacy）。
    std::vector<int> shared_barlines;
};

// 一条运行期像素上下文（灰度/阈值/内容框）：迁移期页路径整页构建，系统级路径每个
// PurifiedSystem 条一个。坐标均为虚拟 page 坐标；gray 只会存本窗口像素。
struct SystemRuntime {
    int page_index{0};
    Gray gray;            // width/height=虚拟页尺寸；origin_y=窗口首行（整页=0）
    common::Rect content; // 虚拟页内容框 {0,0,page_width,page_height}
    double cut{0.0};
    RgbView image; // RGB 源（整页或系统条）
    MaskView mask; // UI mask（可空；与 image 同 origin）
    // 仅迁移期页路径的 V 行兜底需要页级 system_origins；系统级路径为 nullptr。
    const purify::PurifiedPage* page{nullptr};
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
    int first_printed{0};         // 行首第一个 >0 印刷号（排序 key）；0=缺号
    int original_index{0};        // 跨页收集顺序（0 起）
    std::size_t runtime_index{0}; // 指向本次收集的 SystemRuntime（页路径多系统共用）
};

// 一页的 system 收集：只消费 purify systems；页面 systems 为空时记 skeleton_systems_missing
// 并返回空列表（不回退整页检测）。
std::vector<ConsumedSystem> collect_page_systems(const purify::PurifiedPage& page, int page_index,
                                                 const SystemRuntime& runtime,
                                                 const SkeletonOptions& options,
                                                 bool& polish_warned, SkeletonResult& result);

// 系统级收集：一个 PurifiedSystem（系统条）→ ConsumedSystem；layout 冲突每虚拟页记一次
// （layout_conflict_page 记录上次告警的页号，初值 -1）。
ConsumedSystem consume_purified_system(const purify::PurifiedSystem& item,
                                       const SystemRuntime& runtime, const SkeletonOptions& options,
                                       bool& polish_warned, int& layout_conflict_page,
                                       SkeletonResult& result);

// 懒计算 plan 的小节框（P/S 在处理方法里算，保持 warning 顺序与旧路径一致）。
// header 提供全系统 header 切线右缘：T14 shared_barlines 落在 header 区内的一律丢弃
// （谱号/拍号竖笔可能被 ownership 误当共享小节线）。page.gray 需可写：切分闭运算就地改写
// 系统带 ROI 像素并在返回前恢复（find_measure_boxes_inplace），避免每系统复制整页灰度。
void ensure_plan_boxes(SystemPlan& plan, SystemRuntime& page, const SkeletonOptions& options,
                       SkeletonResult& result, const SystemHeader& header);

// 懒计算印刷号链；行首第一个 >0 号作为该行排序 key（V 收集阶段用）。header 提供首格
// 谱号+调号右缘，供多小节粗条把 header 区从格宽分母里去掉（缺省=不去头）。
void ensure_plan_printed(SystemPlan& plan, const SystemRuntime& page,
                         const SkeletonOptions& options, SkeletonResult& result,
                         const SystemHeader* header = nullptr);

// 处理一个 system 行：layout/detection/cells/记号映射/header 回填 + T15 目标/轨道解析。
// neighbor_top/neighbor_bottom 是本行在页面上的上下硬边界（排序后不连续时退回 0/页高）。
// T15 目标/轨道硬错误以 E_SKELETON_FAILED 返回（message 以稳定 code 开头）。
common::Result<void> process_system_plan(SystemPlan& plan, SystemRuntime& page, int neighbor_top,
                                         int neighbor_bottom, const SkeletonOptions& options,
                                         SkeletonResult& result, std::vector<HeaderRef>& headers,
                                         std::vector<SignatureGlyph>& mid_measure_glyphs,
                                         std::vector<MeasureCropImages>& window_images,
                                         TargetState& targets, int& system_index,
                                         int& measure_index, int& expected_printed);

// V 行模式页兜底：在未被任何 system core 覆盖、且高度足够容纳一整行的空档里做容错行
// 检测并把行补回 systems；require_origin=true 时只处理带跨帧合并证据的空档。
void recover_uncovered_rows(const SystemRuntime& page, std::vector<ConsumedSystem>& systems,
                            const SkeletonOptions& options, SkeletonResult& result,
                            bool require_origin = true);

// 窄格 + 边界是彩色 UI 竖线 + 格内无字形墨三条同时满足才并入相邻真小节；只改 boxes。
void sanitize_ui_barline_boxes(const RgbView& image, const SystemCore& system, double cut,
                               std::vector<common::Rect>& boxes,
                               std::vector<SkeletonWarning>& warnings, const MaskView& page_mask,
                               const common::Rect& content);

// 全局 meta：首系统值 + 变化点；缺印不等于变化（只在 explicit 且不同时记变化）。
// 每次调用先清空自己派生的字段（clef/key/changes/multi_rests），因此可在窗口间重复调用；
// emit_warnings=false 时只刷新数据（窗口期），最终 finish 再带 warning 跑一次。
void finalize_meta(SkeletonResult& result, const std::vector<HeaderRef>& headers,
                   bool emit_warnings = true);

// SystemRow 的原始 header 证据（首系统 header / 继承前值）。窗口间重复传播生效 meta 前恢复，
// 避免把上一轮写回的生效值当成 header 证据。
struct SystemRowEvidence {
    RowKind kind{RowKind::kStaff};
    common::TrackId track;
    int staff{0};
    Clef clef{Clef::kUnknown};
    bool clef_explicit{false};
    int key_fifths{0};
    bool key_explicit{false};
};
void capture_system_evidence(const SkeletonResult& result,
                             std::vector<std::vector<SystemRowEvidence>>& evidence);
void restore_system_evidence(SkeletonResult& result,
                             const std::vector<std::vector<SystemRowEvidence>>& evidence);

// 窗口期静默刷新派生 meta：时间签名(无 warning) -> finalize_meta(无 warning) ->
// apply_signature_meta_changes -> restore evidence -> propagate_effective_meta。
void refresh_derived_meta(SkeletonResult& result, const std::vector<HeaderRef>& headers,
                          const std::vector<SignatureGlyph>& mid_measure_glyphs,
                          std::vector<std::vector<SystemRowEvidence>>& evidence);

// T23：把逐行 header 初始证据 + 系统内变化字形传播成每个 kept staff 行/显示格的生效
// clef/key；回填 SystemRow/MeasureRow 生效字段并生成 meta.tracks。legacy 单 staff+TAB
// （crop.rows 全空）沿用全局 meta 曲线，只合成 meta.tracks 与系统行生效值。
void propagate_effective_meta(SkeletonResult& result,
                              const std::vector<SignatureGlyph>& mid_measure_glyphs);

// 重排 warning 摘要：只列发生位置变化的行（orig->new），太多时截断。
std::string reorder_summary(const std::vector<int>& order);

} // namespace detail
} // namespace aiaomr::skeleton
