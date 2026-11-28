#pragma once

// purify/system/layout：按 recognition 的 rows 声明把页面线块严格配对成乐谱行（系统）。
// 声明为空时才退回 staff+TAB 推断（layout_inferred=true）；未声明的线块一律丢弃。
// 契约见 docs/spec/purify_system_contract_spec.md §2/§4。

#include <span>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../internal/image_ops.hpp"
#include "detect.hpp"

namespace aiaomr::purify::detail {

struct SystemLayoutParams {
    SystemDetectParams detect{};
    double system_margin_deg{1.2};    // core 上下的冗余白边（deg 倍数）
    double mark_margin_deg{2.5};      // core 上方为号行/和弦提示额外留的高度（deg）
    int min_staff_lines{4};           // 五线块行数下限
    int max_staff_lines{6};
    int min_tab_lines{3};             // TAB 块行数下限
    int max_tab_lines{6};
    int core_pad_px{2};               // core 相对首末线位的外扩（px）
};

// 识别一页的系统行。只填几何/行结构/诊断字段；index/page/source_page 由调用方统一编号。
// 行结构以 declared 为准：未声明的线块丢弃，声明了找不到的行进 missing_rows，
// 一条 band 的声明行全找不到时整条丢弃（declared_rows_not_found），不回退推断。
std::vector<ScoreSystem> build_systems(const GrayImage& page,
                                       std::span<const common::RowKind> declared,
                                       const SystemLayoutParams& params,
                                       std::vector<PurifyWarning>& warnings);

}  // namespace aiaomr::purify::detail
