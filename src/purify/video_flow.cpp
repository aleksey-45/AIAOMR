#include "video_flow.hpp"

#include <cstddef>
#include <span>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "page_finalize.hpp"
#include "video/internal.hpp"

namespace aiaomr::purify::detail {

common::Rect detect_music_roi(const common::Image& image, int* spacing_out, int* outside_ink_out) {
    return detect_music_roi_impl(image, spacing_out, outside_ink_out);
}

Result<PurifiedSet> purify_video(std::span<const common::Image> frames,
                                 const recognition::ImageProfile& profile,
                                 const PurifyOptions& options, const common::RowPlan& plan) {
    PurifiedSet set;
    set.report.cls = PurifyClass::kV;
    set.report.input_frames = static_cast<int>(frames.size());
    // 逐帧归一/清理与拼接规划分两个 TU：本函数只保留公共入口的编排与页面收口。
    PreparedFrames prepared = prepare_frames(frames, options, set.report.warnings);
    set.report.dropped_frames += prepared.dropped_frames;
    if (prepared.images.empty()) {
        return common::make_error(common::ErrorCode::kImageInvalid, "no valid frames to purify");
    }
    const PurifyOptions stitch_options = stitch_options_for(options, profile);
    // raw 帧单独传入：仅用于首轮系统带拼接失败后的 raw-deskew-before-clean 回退。
    VideoStitchResult stitched =
        stitch_video_frames(prepared, frames, {}, options, stitch_options, set.report.warnings);
    set.report.dropped_frames += stitched.dropped_frames;
    set.report.stitch_assembly_json = std::move(stitched.assembly_json);
    // 清洗帧只在 stitch 内部使用；页面收口/最终页只依赖 source_map 与已产出的页。
    prepared.images.clear();
    prepared.images.shrink_to_fit();
    prepared.masks.clear();
    prepared.masks.shrink_to_fit();
    if (auto appended = append_stitched_pages(std::move(stitched.output), prepared.source_map,
                                               "frame_", options, plan, set);
        !appended) {
        return appended.error();
    }
    if (set.pages.empty()) {
        return common::make_error(common::ErrorCode::kPurifyFailed,
                                  "no pages produced from video frames");
    }
    set.report.output_pages = static_cast<int>(set.pages.size());
    return set;
}

Result<PurifiedSet> purify_video_owned(std::vector<common::Image> frames,
                                       std::span<const std::filesystem::path> raw_paths,
                                       const recognition::ImageProfile& profile,
                                       const PurifyOptions& options, const common::RowPlan& plan) {
    PurifiedSet set;
    set.report.cls = PurifyClass::kV;
    set.report.input_frames = static_cast<int>(frames.size());
    // 逐帧清洗直接接管/移走 frames 里的像素；不再先复制一份 prepared。
    PreparedFrames prepared = prepare_frames_owned(frames, options, set.report.warnings);
    frames.clear();
    frames.shrink_to_fit();
    set.report.dropped_frames += prepared.dropped_frames;
    if (prepared.images.empty()) {
        return common::make_error(common::ErrorCode::kImageInvalid, "no valid frames to purify");
    }
    const PurifyOptions stitch_options = stitch_options_for(options, profile);
    // 原始帧已被消耗：raw 回退按 raw_paths 惰性重解码（仅首轮无页且启用去斜时触发）。
    VideoStitchResult stitched =
        stitch_video_frames(prepared, {}, raw_paths, options, stitch_options, set.report.warnings);
    set.report.dropped_frames += stitched.dropped_frames;
    set.report.stitch_assembly_json = std::move(stitched.assembly_json);
    prepared.images.clear();
    prepared.images.shrink_to_fit();
    prepared.masks.clear();
    prepared.masks.shrink_to_fit();
    if (auto appended = append_stitched_pages(std::move(stitched.output), prepared.source_map,
                                               "frame_", options, plan, set);
        !appended) {
        return appended.error();
    }
    if (set.pages.empty()) {
        return common::make_error(common::ErrorCode::kPurifyFailed,
                                  "no pages produced from video frames");
    }
    set.report.output_pages = static_cast<int>(set.pages.size());
    return set;
}

} // namespace aiaomr::purify::detail
