#include "config.hpp"

#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::cli {
namespace fs = std::filesystem;
namespace {

// 默认配置按固定顺序加载；深合并规则：两个 table 递归逐键合并，其余值（标量/数组）后者覆盖
// 前者。多个 --config 按命令行给出顺序依次叠加。键清单/类型校验只在各层 loader，CLI 这里只
// 保留顶层段名（跨层结构，不属于任何单层）。
constexpr std::array<std::string_view, 4> kDefaultConfigFiles{"recognition.toml", "purify.toml",
                                                              "skeleton.toml", "measure.toml"};
const std::array<std::string_view, 4> kTopLevelSections{"recognition", "purify", "skeleton",
                                                        "measure"};

void merge_into(common::Json& base, const common::Json& overlay) {
    if (!base.is_object() || !overlay.is_object()) {
        base = overlay;
        return;
    }
    for (const auto& [key, value] : overlay.items()) {
        auto existing = base.find(key);
        if (existing != base.end() && existing->is_object() && value.is_object()) {
            merge_into(*existing, value);
        } else {
            base[key] = value;
        }
    }
}

// common::load_config 的消息已含路径；这里只补充“默认配置必需”与修复方式。
common::Error with_default_context(const common::Error& error) {
    return common::make_error(
        error.code, error.message + " (required default config; run from the repository root where "
                                    "configs/ lives)");
}

} // namespace

common::Result<void> validate_config(const common::Json& config) {
    if (!config.is_object()) {
        return common::make_error(common::ErrorCode::kConfigError, "config root must be a table");
    }
    for (const auto& [key, value] : config.items()) {
        bool known = false;
        for (const std::string_view section : kTopLevelSections) {
            known = known || key == section;
        }
        if (!known) {
            return common::make_error(common::ErrorCode::kConfigError,
                                      "unknown config section: " + key);
        }
        if (!value.is_object()) {
            return common::make_error(common::ErrorCode::kConfigError,
                                      "config " + key + ": expected table");
        }
    }
    // 每层 loader 是唯一键清单/类型校验器；这里按固定顺序调用，错误原样向上传播。
    if (auto valid = recognition::load_options(config); !valid) {
        return valid.error();
    }
    if (auto valid = purify::load_options(config); !valid) {
        return valid.error();
    }
    if (auto valid = skeleton::load_options(config); !valid) {
        return valid.error();
    }
    if (auto valid = measure::load_options(config); !valid) {
        return valid.error();
    }
    if (auto valid = measure::load_rest_options(config); !valid) {
        return valid.error();
    }
    return common::Result<void>{};
}

common::Result<common::Json> load_merged_config_from(const fs::path& default_dir,
                                                     const std::vector<fs::path>& extra_configs,
                                                     common::Json* explicit_config) {
    common::Json config = common::Json::object();
    if (explicit_config != nullptr)
        *explicit_config = common::Json::object();
    for (const std::string_view name : kDefaultConfigFiles) {
        const fs::path path = default_dir / fs::path(name);
        auto loaded = common::load_config(path);
        if (!loaded) {
            return with_default_context(loaded.error());
        }
        merge_into(config, loaded.value());
    }
    for (const fs::path& path : extra_configs) {
        auto loaded = common::load_config(path);
        if (!loaded) {
            // 显式 --config 缺文件/坏 TOML 直接报错；common::load_config 的消息已含该路径。
            return loaded.error();
        }
        merge_into(config, loaded.value());
        if (explicit_config != nullptr)
            merge_into(*explicit_config, loaded.value());
    }
    if (auto valid = validate_config(config); !valid) {
        return valid.error();
    }
    return config;
}

common::Result<common::Json> load_merged_config(const std::vector<fs::path>& extra_configs,
                                                common::Json* explicit_config) {
    return load_merged_config_from("configs", extra_configs, explicit_config);
}

} // namespace aiaomr::cli
