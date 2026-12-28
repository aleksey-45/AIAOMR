#pragma once

// purify/system/restack：把各页系统按 band 裁出并纵向重排成“只含乐谱行”的新页。
// 只保留 band 内像素；超 max_side_px 时在两条 band 之间换页，不切断 band。
// 契约见 docs/spec/purify_system_contract_spec.md §5。

#include <functional>
#include <span>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/row_spec.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

struct RestackParams {
    double gap_deg{2.0};      // 相邻 band 之间的空白
    double margin_deg{1.2};   // 页首/页尾留白
    int max_side_px{4096};    // 单页最长边上限；超过就在 band 之间换页
};

struct RestackedPage {
    common::Image image;
    std::vector<ScoreSystem> systems;   // band/core 已换算到该重排页
};

// 输入净化页（system.page 指向页下标），输出重排页序列（可能多页）。
// 重排页没有帧缝；号行随 band 一起保留。单带高于 max_side_px 时整条保留并记
// restack_band_overflow。
Result<std::vector<RestackedPage>> restack_systems(std::span<const PurifiedPage> pages,
                                                   const RestackParams& params,
                                                   std::vector<PurifyWarning>& warnings);

// 逐张产出重排页，供批量调用方边建边收：布局/校验/告警与 restack_systems 完全相同，再按
// 输出页顺序搬像素并回调 sink。源页按页顺序落位（collect_order），某源页最后一条 band
// 搬完后即清空其 image/mask（source_id 等元数据保留给重排页 source_id），让原页内存尽早
// 释放；sink 接管每张重排页。输出与 restack_systems 逐字节相同。
Result<void> restack_systems_each(std::span<PurifiedPage> pages, const RestackParams& params,
                                  std::vector<PurifyWarning>& warnings,
                                  const std::function<void(RestackedPage&&)>& sink);

// T4：识别后的系统条/虚拟页投影。输入 set.pages（元数据 + systems 镜像）与 set.systems（条）；
// 按 RestackParams 重排虚拟页，平移系统几何/RowCrop 盒，只从源条复制 band 重建目标条；
// 不分配整页 RGB、不重新检测/ownership。成功后 set.pages/set.systems 替换为重排结果。
Result<void> restack_system_records(PurifiedSet& set, const common::RowPlan& plan,
                                    const PurifyOptions& options,
                                    std::vector<PurifyWarning>& warnings);

}  // namespace aiaomr::purify::detail
