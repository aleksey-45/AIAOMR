#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <span>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::cli {

enum class ReviewStage { kPurify, kSkeleton, kStaff, kMeasure };

// 一个 review 窗口的只读视图：页图/裁片/中间结果都是窗口切片，不复制整曲页图/meta。
// - pages：本窗口页（页图窗口内有效；page.index 保持全局 0 起，文件名/签名过滤都按它）；
// - report：purify 报告（V 内容页判定）；meta：窗口处理后前缀完整的 skeleton meta
//   （signature_glyphs/time_sig_events 按 page.index 过滤）；
// - measures/cells/symbols/staff_rows：窗口切片，各自按自身的全局 index 关联；
// - allow_row_relayout：false（P 窗口）不做 V/行序重排；只有整批 V/S（pages 为全部页）
//   才传 true，复现旧的按行重排。
struct ReviewWindow {
    std::span<const purify::PurifiedPage> pages;
    // 可选：与 pages 同源的可变页切片；仅非行重排路径（allow_row_relayout=false）消费页图，
    // 把投影页图 move 进 ReviewPage、避免整页复制。为空时保持原复制路径。
    std::span<purify::PurifiedPage> mutable_pages;
    const purify::PurifyReport* report{nullptr};
    const skeleton::ScoreMeta* meta{nullptr};
    std::span<const skeleton::MeasureCrop> measures;
    std::span<const measure::MeasureCell> cells;
    std::span<const measure::StaffSymbols> symbols;
    std::span<const measure::StaffRowSymbols> staff_rows;
    bool allow_row_relayout{false};
};

// 写一个 review 窗口：页图 page_XXX.<stage>.review.png（XXX = 全局 page.index + 1）与标注。
// 同一窗口数据下每页 items/PNG 字节与旧整批 write_page_review 的对应页相同。
// append_annotations=false：覆盖 json/annotations.<stage>.review.json（旧行为）；
// true：把本窗口 items 追加到已有 target（保留 header 与既有 items 顺序），用于 P 逐窗口
// 合并，最终字节与整批写出相同。max_pages>0 只写全局 page.index < max_pages 的页
// （review-level=minimal）；0=不限制。
common::Result<common::ReviewRenderStats>
write_review_window(const ReviewWindow& window, ReviewStage stage, const std::filesystem::path& dir,
                    std::size_t max_pages, bool append_annotations);

// 旧整批入口（测试/旧调用方）：把 purified 全部页 + skeleton 整曲结果作为一个窗
// （allow_row_relayout=true），保留 V 内容页/行序重排与 max_pages 语义。
// symbols 为目标行符号；staff_rows 为 T17 逐 kept staff 行（含目标/非目标，symbols 为各自
// row-local 帧，行框取 skeleton MeasureRow.box 页面帧）。多行系统传入 staff_rows 时按行画全部
// staff 符号（目标行仍以 symbols 为准，非目标行用各自 row frame）；单行/legacy 传 nullptr。
// max_pages>0 时只写前 N 页（review-level=minimal 用；不做 V 行重排，保证快路径最小产物）。
// 返回本次画布渲染统计（review.render 计时）；写/移动失败返回错误，由调用方记 review_errors。
common::Result<common::ReviewRenderStats>
write_page_review(const purify::PurifiedSet& purified, const skeleton::SkeletonResult* skeleton,
                  const measure::MeasureResult* measure_result,
                  const std::vector<measure::StaffSymbols>* symbols,
                  const std::vector<measure::StaffRowSymbols>* staff_rows, ReviewStage stage,
                  const std::filesystem::path& dir, std::size_t max_pages = 0);

// V 内容页 full review 的增量行重排 writer：整批重排需要全部源页（按 skeleton system 行重新分页），
// 这里让逐窗口处理的调用方在每窗结束即可释放页图。语义与
// write_review_window(allow_row_relayout=true, max_pages=0) 对同一整曲数据/meta 逐字节一致：
//   - 每完成一张目标页就写 page_%03d.<stage>.review.png；第一张覆盖
//     json/annotations.<stage>.review.json，之后追加 items（保留 header 与既有顺序）；
//   - 行按 meta.systems 顺序、用与 plan_review_rows 相同公式增量规划（band ∪ 本系统 crops /
//     signature glyphs / time-sig events，裁到源页；页高上限 = 当前目标页最大行宽 × 1.5；
//     行不拆分）；页级 items（seam 等）放在该源页第一行的目标页并夹紧 seam；
//   - 目标页图按行条带增量拼接（宽/累计高度增长，255 底），行坐标与整批 relayout 同公式平移。
// 前置条件（调用方预检；违反时 append_window/finish 返回错误，已写出的页不回收）：
//   - 窗口按全局页升序、从 0 开始连续覆盖全部页；window.pages[i].index == page_offset + i；
//   - 每个源页有非空页图、至少一个 system；meta 为前缀完整（skeleton 按页追加 systems、不重排：
//     已规划前缀不变，新 systems 不得回落到已处理窗口）；全部页窗口调用后再 finish；
//   - 本窗口 items 的 system 归属都能落到同一源页的行上（crop/glyph/event 的 system 必须属于
//     其所在页；有 items 的源页必须有行）。
// 生命周期：append_window* -> finish；finish 写最后一张目标页并发布/合并 annotations；未 finish
// 析构不写盘。出错后状态置失败，后续 append_window/finish 直接返回首个错误、不再写页。
// 统计：每次调用返回本次写出的目标页的 ReviewRenderStats；调用方累加。
class RowRelayoutReviewWriter {
  public:
    RowRelayoutReviewWriter(ReviewStage stage, std::filesystem::path dir);
    ~RowRelayoutReviewWriter();
    RowRelayoutReviewWriter(RowRelayoutReviewWriter&&) noexcept;
    RowRelayoutReviewWriter& operator=(RowRelayoutReviewWriter&&) noexcept;
    RowRelayoutReviewWriter(const RowRelayoutReviewWriter&) = delete;
    RowRelayoutReviewWriter& operator=(const RowRelayoutReviewWriter&) = delete;

    // window.pages=窗口页切片（全局 page.index）；window.meta=前缀完整 ScoreMeta；
    // window.measures/cells/symbols/staff_rows=窗口切片；page_offset=窗口起始全局页下标。
    // 只规划 page 落在本窗口的 systems（按 meta.systems 顺序追加行），并放置本窗口 items。
    common::Result<common::ReviewRenderStats> append_window(const ReviewWindow& window,
                                                            int page_offset);
    // 写最后一张目标页；发布/合并 annotations；返回本次写出的页统计。
    common::Result<common::ReviewRenderStats> finish();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// 单个显示格的 staff 调试图：裁片原图 + 品红椭圆。像素从窗口的 MeasureCropImages 取
// （底图优先 staff_image；多行/keep=false 无 staff_image 时用整格 image 并按 staff 帧平移）。
common::Result<common::ReviewRenderStats> write_single_measure_review(
    const skeleton::MeasureCrop& crop, const skeleton::MeasureCropImages& images,
    const measure::StaffSymbols& symbols, const std::filesystem::path& path);

// V full review 增量行重排的页级前置条件（与 RowRelayoutReviewWriter 契约一致）：每页至少一个
// system，且同页系统条 frame 非空。T4 默认系统页 page.image 为空（review 后续 project_pages
// 投影），故不检查系统页 image；零系统页直接返回 false，CLI 据此回退单窗口批处理。
bool review_pages_support_row_relayout(const purify::PurifiedSet& set);

} // namespace aiaomr::cli
