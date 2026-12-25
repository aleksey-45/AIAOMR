#pragma once

#include <filesystem>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::cli {

enum class ReviewStage { kPurify, kSkeleton, kStaff, kMeasure };

// 以页为单位生成 page_XXX.<stage>.review.png：
// purify（content/seam）→ skeleton（system/measure）→ staff（品红符头/符干）
// → measure（TAB/rest）。stage 由 --until 决定。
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

// 单个显示格的 staff 调试图：裁片原图 + 品红椭圆。
common::Result<common::ReviewRenderStats>
write_single_measure_review(const skeleton::MeasureCrop& crop, const measure::StaffSymbols& symbols,
                            const std::filesystem::path& path);

} // namespace aiaomr::cli
