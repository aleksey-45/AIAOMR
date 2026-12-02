#pragma once

// stitch/cut_plan：band 序列 → 页切分计划（纯函数，不碰像素/拼接实现）。
// 目的：把“页边界/页高”从像素组装里抽出，system/system_rows 只消费 PagePlan；
// 本模块不依赖 system.cpp，便于并行接入（task-70 合并后再接线）。

#include <cstddef>
#include <string>
#include <vector>

namespace aiaomr::purify::detail {

// 一条待落页的 band（系统带）在输入序列中的描述。y0/y1/height 是该 band 在输出页上
// 占用的行数（render 侧已含上下留白）；is_merged/content_key 只作溯源/去重语义，
// 不参与页切分决策。
struct BandSpan {
    std::size_t source_frame{0};
    int y0{0};
    int y1{0};
    int height{0};
    bool is_merged{false};
    std::string content_key;
};

// 页切分策略（来自 purify 配置/输入域声明）。
struct CutPolicy {
    // ordered_sequence 输入：页序 = 输入页序。
    bool ordered_pages{true};
    // 一输入图一页（M4/M5 前端强制有序页）；false 时退化为按高度打包。
    bool preserve_input_pages{true};
    // 输出页高上限（px，结果尺寸上限，不是跨帧累积预算）。<=0 视为 invalid。
    int max_page_height{0};
    // 旧视频滚动语料回滚：跨 frame 按 max_page_height 打包。
    bool legacy_pack_by_height{false};
    // 相邻 band 落在同一页时插入的空白行数。
    int band_gap_px{0};
};

// 一页的切分结果：[first_band, last_band] 是 bands 的下标闭区间（连续、不重叠）。
// source_frames 按该页 band 出现顺序去重；preserve_input_pages 模式下长度恒为 1。
struct CutPage {
    std::size_t first_band{0};
    std::size_t last_band{0};
    std::vector<std::size_t> source_frames;
    int height{0};
};

// 计算页切分。不变量（满足时返回非空 pages 或空输入返回空 pages；违反返回空 vector）：
//   - band 连续覆盖：页按顺序覆盖 [0, bands.size())，不丢/不重复/不 carry 跨页；
//   - 页序 = 输入序（ordered_pages）；
//   - preserve_input_pages 下每页 source_frames 唯一（一输入帧一页，跨帧不补行）；
//   - preserve 的调用方把 BandSpan.source_frame 填成行首次出现的页分组（BandRef::page_group），
//     分组在序列里单调，所以页序单调；内容版本来自后续帧的行仍留在原组，不会把页序打乱。
//   - 每页 height = Σband.height + gap×(band 数−1) ≤ max_page_height；
//   - 单 band height > max_page_height、空/非正高 band、max_page_height<=0、gap<0 → invalid
//     （返回空 vector；调用方回退旧像素打包或用 finalize 降采样）。
std::vector<CutPage> plan_pages(const std::vector<BandSpan>& bands, const CutPolicy& policy);

}  // namespace aiaomr::purify::detail
