#pragma once

// recognition 审核输出：只写 page_XXX.profile.json（class/乐器/弦数/行序列/confidence/provider），
// 不输出图片、不写 annotations.json。规范见 docs/spec/recognition_spec.md §8。

#include "aiaomr/recognition/api.hpp"

namespace aiaomr::recognition::internal {

common::Result<void> write_profile_review(const ImageProfile& profile, int page,
                                          const common::DumpOptions& options);

}  // namespace aiaomr::recognition::internal
