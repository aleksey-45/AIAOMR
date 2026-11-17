#pragma once

// AI 不可用/超时/schema 错时的保守回落 profile：class=P、rows 空、confidence=0。

#include "aiaomr/recognition/api.hpp"

namespace aiaomr::recognition::internal {

ImageProfile fallback_profile(const RecognizeOptions& options);

}  // namespace aiaomr::recognition::internal
