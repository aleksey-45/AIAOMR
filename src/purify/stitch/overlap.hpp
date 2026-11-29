#pragma once

// stitch/overlap：垂直重叠估计与接缝拼接。
// 只用行投影/NCC，不使用特征点，保证同输入同输出。

#include <span>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../internal/image_ops.hpp"
#include "../internal/page_ops.hpp"

namespace aiaomr::purify::detail {

// 低于此认为匹配不可信（避免无关帧被拼上）。
inline constexpr double kMinStitchScore = 0.75;

struct OverlapMatch {
    int rows{0};       // 上图上边框图底部与下图顶部的重叠行数
    double score{0.0}; // NCC（-1..1）；-1 表示一方空白、无法比较
};

// upper 的下部和 lower 的上部做垂直搜索。min/max_overlap 为占较低帧高的比例。
OverlapMatch match_vertical(const GrayImage& upper, const GrayImage& lower, double min_overlap,
                            double max_overlap, bool refine);

// 两块同尺寸区域的归一化互相关（取前 width 列，rows 行）；-1 表示一方空白、无法比较。
double region_ncc(const GrayImage& upper, int upper_row, const GrayImage& lower, int lower_row,
                  int width, int rows);

// 两帧是否几乎相同（重叠 > 0.98）；去重判据。
double frame_similarity(const GrayImage& upper, const GrayImage& lower);

struct StitchedPage {
    common::Image image;        // 拼接后的整页（RGB）
    Mask mask;                  // 与 image 同尺寸
    std::vector<int> seams;     // 接缝 y（页面坐标，升序）
    std::vector<int> sources;   // 自上而下用到的 order 下标
    // 跨帧合并证据（页面坐标）：空=本页没有合并系统。apply 按 band 重叠挂到 ScoreSystem。
    std::vector<SystemOrigin> system_origins;
    // cut-plan 页元数据（task-75）：页序号 / 本页 BandSpan 下标范围 / cut policy。
    // 供 review/assessment 页门与 page_001 复核；-1/-1 表示旧路径或 cut_plan_fallback。
    int cut_page_index{-1};
    int cut_first_band{-1};
    int cut_last_band{-1};
    int cut_max_page_height{0};
    bool cut_preserve_input_pages{false};
};

struct StitchOutput {
    std::vector<StitchedPage> pages;
    std::vector<PurifyWarning> warnings;
    // 行模式 assembly 诊断（schema 见 docs/spec/purify_spec.md §7.2）；空=不产。
    // 只由 stitch_systems_rows 填，dump 时原样写 <dump>/purify/stitch_assembly.json。
    std::string assembly_json;
};

// order 为 images 的下标序列（自上而下）。重叠不足时输出多页 + low_overlap。
// images 需已 normalize 为 RGB、同尺寸或宽度可缩放；masks 与 images 对齐（可为空）。
StitchOutput stitch_sequence(std::span<const common::Image> images,
                             std::span<const Mask> masks, std::span<const int> order,
                             const PurifyOptions& options);

}  // namespace aiaomr::purify::detail
