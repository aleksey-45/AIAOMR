#include "aiaomr/measure/api.hpp"

// [measure] 段 -> ReadOptions/MeasureThresholds 的映射；与 configs/measure.toml 的键
// 一一对应。缺键/坏类型回退默认值（默认值 = 计划口径），未知键忽略（与 skeleton/purify 一致）。

namespace aiaomr::measure {
namespace {

const common::Json* section(const common::Json& config) {
    if (!config.is_object() || !config.contains("measure")) {
        return nullptr;
    }
    const common::Json& table = config["measure"];
    return table.is_object() ? &table : nullptr;
}

}  // namespace

Result<ReadOptions> load_options(const common::Json& config) {
    (void)config;
    // 读取阈值已内聚为算法常量；[measure] 段只保留 rests 子段（由 load_rest_options 读取）。
    return ReadOptions{};
}

}  // namespace aiaomr::measure
