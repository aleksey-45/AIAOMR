#pragma once

// evidence/serialize：purify 结果 JSON。public 的 to_json 写 report.json；detail 的
// to_systems_json 写 systems.json（schema 见 docs/spec/purify_system_contract_spec.md §8）。
// 浮点直接交给 nlohmann 打印，与 skeleton/purify 其它 JSON 保持同一约定。

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

// 整集是否做过系统行识别：显式 detect_systems=false 时 systems 全空，dump 不应写 systems.json
// （契约 §9：显式关闭的输出与契约前逐字段一致）。
bool has_systems(const PurifiedSet& set);

// systems.json：pages[] 的页面/图像尺寸/重排标志/行声明/layout_inferred 与 systems[]。
common::Json to_systems_json(const PurifiedSet& set);

}  // namespace aiaomr::purify::detail
