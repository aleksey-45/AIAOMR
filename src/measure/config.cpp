#include "aiaomr/measure/api.hpp"

// measure 的 top-level 阈值已内聚为算法常量；本 loader 只返回默认 ReadOptions。
// [measure.rests] 由 load_rest_options 单独读取。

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
