#pragma once

// V 类流程：帧序/去重/拼接。
#include <filesystem>
#include <span>
#include <vector>

#include "aiaomr/common/row_spec.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"

namespace aiaomr::purify::detail {

// music ROI 检测（V 有序路径前置清理；测试可直接验证线组检测/回退）：
// 返回空矩形=检测不到线组或 ROI 过小；spacing_out=线距 px，outside_ink_out=ROI 外暗像素数。
common::Rect detect_music_roi(const common::Image& image, int* spacing_out,
                              int* outside_ink_out);

Result<PurifiedSet> purify_video(std::span<const common::Image> frames,
                                 const recognition::ImageProfile& profile,
                                 const PurifyOptions& options, const common::RowPlan& plan);

// 占用式 V 入口：帧经输入尺度预处理后由 prepare_frames_owned 原地清洗；raw_paths 只用于
// 首轮系统带拼接无页时的 raw-deskew-before-clean 惰性回退（重解码 + 重放预处理）。
Result<PurifiedSet> purify_video_owned(std::vector<common::Image> frames,
                                       std::span<const std::filesystem::path> raw_paths,
                                       const recognition::ImageProfile& profile,
                                       const PurifyOptions& options, const common::RowPlan& plan);

}  // namespace aiaomr::purify::detail
