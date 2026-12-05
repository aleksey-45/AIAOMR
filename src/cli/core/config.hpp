#pragma once

#include <filesystem>

#include "aiaomr/common/api.hpp"

namespace aiaomr::cli {

// 校验配置键：未知键/把子段写成标量返回 E_CONFIG_ERROR。键→options 的映射在各层
// load_options；本函数只保证配置里没有消费方不认识的键（拼错不再静默回退默认值）。
common::Result<void> validate_config(const common::Json& config);

// 合并 configs/recognition.toml + configs/purify.toml + configs/skeleton.toml +
// configs/measure.toml + 可选 --config；键→options 的映射在各层 load_options，
// CLI 只负责定位、合并与未知键校验。
common::Result<common::Json> load_merged_config(const std::filesystem::path& extra_config);

}  // namespace aiaomr::cli
