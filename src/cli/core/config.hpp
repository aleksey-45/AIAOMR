#pragma once

#include <filesystem>
#include <vector>

#include "aiaomr/common/api.hpp"

namespace aiaomr::cli {

// 校验最终配置：根必须是 table，顶层段只允许 recognition/purify/skeleton/measure；各段内部
// 的键清单与类型由对应层 loader（recognition/purify/skeleton/measure + measure.rests）校验，
// CLI 不再维护第二份 schema。未知键/坏类型/未知段返回 E_CONFIG_ERROR。
common::Result<void> validate_config(const common::Json& config);

// 深合并默认配置 + 追加 --config：默认按 recognition→purify→skeleton→measure 顺序加载
// default_dir/<name>.toml（缺文件/坏 TOML 返回 E_CONFIG_ERROR）；extra_configs 按给出顺序
// 递归深合并（table 逐键合并，标量/数组后者覆盖）。只校验最终合并结果。
// explicit_config 非空时收到只含 --config 叠加键的 JSON，供层类画像判断显式用户覆盖。
common::Result<common::Json>
load_merged_config_from(const std::filesystem::path& default_dir,
                        const std::vector<std::filesystem::path>& extra_configs,
                        common::Json* explicit_config = nullptr);

// 以 cwd 下 configs/ 为默认目录（CLI 需从仓库根运行，configs/*.toml 缺失即报错）。
common::Result<common::Json>
load_merged_config(const std::vector<std::filesystem::path>& extra_configs,
                   common::Json* explicit_config = nullptr);

}  // namespace aiaomr::cli
