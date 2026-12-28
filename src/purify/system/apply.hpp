#pragma once

// purify/system/apply：页级识别收口——一页的检测/ownership/裁条一次完成，然后释放页像素；
// restack 只在识别后做系统条/虚拟页投影（不拼整页、不再重算 ownership）。
// 契约见 docs/spec/purify_system_contract_spec.md。

#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/row_spec.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

// 单页收口：在 page.image 仍是临时缓冲时检测/裁行/ownership，并把系统条追加到 out_systems。
// 有系统的页随后释放 page.image；零系统页仅 options.keep_page_images 时保留 fallback 图。
// page.mask 仅 options.keep_page_mask 时保留；restack+original_png_dir 时先落盘原页。
Result<void> recognize_page(PurifiedPage& page, const common::RowPlan& plan,
                            const PurifyOptions& options, int& next_index,
                            std::vector<PurifyWarning>& warnings,
                            std::vector<PurifiedSystem>& out_systems);

// 所有页收口后的整理：补 row_plan_binding_missing；options.restack 时把 set.systems /
// set.pages 投影为第排页（不读页图像素）。
Result<void> finish_system_layout(PurifiedSet& set, const common::RowPlan& plan,
                                 const PurifyOptions& options);

}  // namespace aiaomr::purify::detail
