#pragma once

// evidence/dump：dump/--review 产物写出（purified/stitch PNG + annotations.json；不写 before/mask）。
// 路径由 CLI 通过 DumpOptions.dir 传入；本层不拼 assessment 路径。

#include <span>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

common::Result<void> dump_set(const PurifiedSet& set, const common::DumpOptions& options);

}  // namespace aiaomr::purify::detail
