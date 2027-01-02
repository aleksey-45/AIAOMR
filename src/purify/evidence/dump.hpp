#pragma once

// evidence/dump：dump/--review 产物写出（purified/stitch PNG + annotations.json；不写 before/mask）。
// 路径由 CLI 通过 DumpOptions.dir 传入；本层不拼 assessment 路径。

#include <span>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

common::Result<void> dump_set(const PurifiedSet& set, const common::DumpOptions& options);

// 页窗口写出：只写本窗口页图/接缝图与 annotations（append_annotations 合并前窗）；
// report.json/systems.json/stitch_assembly.json 留给收尾的整批 dump_set。
common::Result<void> dump_window(std::span<const PurifiedPage> pages, const PurifyReport& report,
                                 const common::DumpOptions& options, bool append_annotations);

// systems.json：pages[] 的页面/图像尺寸/重排标志/行声明/layout_inferred 与 systems[]。
common::Json to_systems_json(const PurifiedSet& set);

}  // namespace aiaomr::purify::detail
