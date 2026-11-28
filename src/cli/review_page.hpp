#pragma once

#include <filesystem>
#include <vector>

#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::cli {

enum class ReviewStage { kPurify, kSkeleton, kStaff, kMeasure };

// 以页为单位生成 page_XXX.<stage>.review.png：
// purify（content/seam）→ skeleton（system/measure）→ staff（品红符头/符干）
// → measure（TAB/rest）。stage 由 --until 决定。
void write_page_review(const purify::PurifiedSet& purified,
                       const skeleton::SkeletonResult* skeleton,
                       const measure::MeasureResult* measure_result,
                       const std::vector<measure::StaffSymbols>* symbols,
                       ReviewStage stage,
                       const std::filesystem::path& dir);

// 单个显示格的 staff 调试图：裁片原图 + 品红椭圆。
void write_single_measure_review(const skeleton::MeasureCrop& crop,
                                 const measure::StaffSymbols& symbols,
                                 const std::filesystem::path& path);

}  // namespace aiaomr::cli
