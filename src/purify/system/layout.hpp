#pragma once

// purify/system/layout：按有效 RowPlan（profile.row_plan；旧 flat rows 投影为单 pattern）把
// 页面线块配对成乐谱行（系统）。plan 为空时才推断（layout_inferred=true）；未声明的块丢弃。
// 绑定 `@p.s:` 按检测带序精确作用；未绑定的 pattern 按块数/类型序列匹配；多个不同规格同时
// 命中 → 歧义错误；~ 行保留 disposition=kDrop 供 T14 切割后再丢弃。
// 契约见 docs/spec/purify_system_contract_spec.md §2/§4。

#include <span>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/row_spec.hpp"
#include "aiaomr/purify/api.hpp"
#include "../internal/image_ops.hpp"
#include "detect.hpp"

namespace aiaomr::purify::detail {

struct SystemLayoutParams {
    SystemDetectParams detect{};
    double system_margin_deg{1.2}; // core 上下的冗余白边（deg 倍数）
    double mark_margin_deg{2.5};   // core 上方为号行/和弦提示额外留的高度（deg）
    int min_staff_lines{4};        // 五线块行数下限
    int max_staff_lines{6};
    int min_tab_lines{3}; // TAB 块行数下限
    int max_tab_lines{6};
    int core_pad_px{2}; // core 相对首末线位的外扩（px）
};

// 识别一页的系统行。只填几何/行结构/诊断字段；index/page/source_page 由调用方统一编号。
// page_index 0 起（binding 的页号 = page_index+1；system 为页内检测带序号 1 起）。
// 返回错误仅用于 RowPlan 歧义（多个不同规格的未绑定 pattern 同时命中/并列），调用方需绑定消歧。
common::Result<std::vector<ScoreSystem>>
build_systems(const GrayImage& page, const common::RowPlan& plan, const SystemLayoutParams& params,
              std::vector<PurifyWarning>& warnings, int page_index = 0);

} // namespace aiaomr::purify::detail
