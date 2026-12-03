#pragma once

#include "../core/options.hpp"

namespace aiaomr::cli {

// 编排入口：decode -> recognize -> purify -> dump/review；只调各层 public API。
int run_command(const RunOptions& run);

}  // namespace aiaomr::cli
