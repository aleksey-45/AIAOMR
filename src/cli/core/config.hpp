#pragma once

#include <filesystem>

#include "aiaomr/common/api.hpp"

namespace aiaomr::cli {

// 合并 configs/recognition.toml + configs/purify.toml + configs/skeleton.toml +
// configs/measure.toml + 可选 --config；键→options 的映射在各层 load_options，
// CLI 只负责定位与合并。
common::Result<common::Json> load_merged_config(const std::filesystem::path& extra_config);

}  // namespace aiaomr::cli
