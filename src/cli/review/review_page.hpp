#pragma once

#include <cstddef>
#include <filesystem>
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

// 单个显示格的 staff 调试图：裁片原图 + 品红椭圆。像素从窗口的 MeasureCropImages 取
// （底图优先 staff_image；多行/keep=false 无 staff_image 时用整格 image 并按 staff 帧平移）。
common::Result<common::ReviewRenderStats> write_single_measure_review(
    const skeleton::MeasureCrop& crop, const skeleton::MeasureCropImages& images,
    const measure::StaffSymbols& symbols, const std::filesystem::path& path);

} // namespace aiaomr::cli
