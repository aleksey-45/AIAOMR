#pragma once

// 净化流程入口（P/S/V）与页面收口：content crop、mask/seams 同步、拼接页逐页识别/裁条并追加
// （T4：不再限长边/缩放/切页）。
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "aiaomr/common/row_spec.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "internal/image_ops.hpp"
#include "stitch/overlap.hpp"

namespace aiaomr::purify::detail {

// ---- 流程入口（P/S/V）----

// P 类流程：单页/多页净化。
// P 的尺度归一化在页内完成（实测 staff 线距 → 20–30deg），不依赖 recognition 的 TAB 弦距估计。
Result<PurifiedSet> purify_pages(std::span<const common::Image> frames,
                                 const PurifyOptions& options, const common::RowPlan& plan);

// 流式单页：P 类逐页独立（无跨页状态），把一页结果直接累加进 sink。
// 帧序号取自 sink.report.input_frames，source_id 与批量路径同口径。
Result<void> append_clean_page(PurifiedSet& sink, common::Image frame, const PurifyOptions& options,
                               const common::RowPlan& plan);

// S 类流程：滚动长图切段/拼接。
Result<PurifiedSet> purify_scroll(std::span<const common::Image> frames,
                                  const PurifyOptions& options, const common::RowPlan& plan);

// V 类流程：帧序/去重/拼接。
Result<PurifiedSet> purify_video(std::span<const common::Image> frames,
                                 const recognition::ImageProfile& profile,
                                 const PurifyOptions& options, const common::RowPlan& plan);

// 占用式 V 入口：帧经输入尺度预处理后由 prepare_frames_owned 原地清洗；raw_paths 只用于
// 首轮系统带拼接无页时的 raw-deskew-before-clean 惰性回退（重解码 + 重放预处理）。
Result<PurifiedSet> purify_video_owned(std::vector<common::Image> frames,
                                       std::span<const std::filesystem::path> raw_paths,
                                       const recognition::ImageProfile& profile,
                                       const PurifyOptions& options, const common::RowPlan& plan);

// ---- 页面收口 ----

std::string frame_source_id(int index);

// 系统几何整体平移（裁白边/重排共用）：band/core 与 rows[].lines（页面 y）一起移动；
// merged_from 存的是原始帧行号，不随页面平移。
void translate_system(ScoreSystem& system, int dx, int dy);

// 页收口（裁剪）：按内容框裁掉四周白边，image/mask 裁像素，seams/system_origins.band/
// systems 一起搬到裁剪后页坐标（页面坐标即 image 坐标，不再单独记录内容框）。
// precomputed_gray 非空时必须是当前 page.image 的 to_gray 结果（复用整页灰度）。
// 找不到内容框时保持整页并记 content_not_found。
void crop_page_to_content(PurifiedPage& page, double content_margin,
                          std::vector<PurifyWarning>& warnings,
                          const GrayImage* precomputed_gray = nullptr);

// precomputed_gray 非空时必须是入参 image 的 to_gray 结果；T4 不再缩放页，直接用于 content box。
PurifiedPage finalize_page(common::Image image, Mask mask, std::vector<int> seams,
                           std::vector<SystemOrigin> origins, std::string source_id,
                           const PurifyOptions& options, std::vector<PurifyWarning>& warnings,
                           const GrayImage* precomputed_gray = nullptr);

Result<void> append_stitched_pages(StitchOutput&& stitched, std::span<const int> source_map,
                                  const std::string& prefix, const PurifyOptions& options,
                                  const common::RowPlan& plan, PurifiedSet& set);

} // namespace aiaomr::purify::detail
