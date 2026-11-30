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
                                 const PurifyOptions& options) {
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
    VideoStitchResult stitched = stitch_video_frames(prepared.images, prepared.masks, options,
                                                     stitch_options, set.report.warnings);
    set.report.dropped_frames += stitched.dropped_frames;
    set.report.stitch_assembly_json = std::move(stitched.assembly_json);
    append_stitched_pages(stitched.output, prepared.source_map, "frame_", options, set);
    if (set.pages.empty()) {
        return common::make_error(common::ErrorCode::kPurifyFailed,
                                  "no pages produced from video frames");
    }
    set.report.output_pages = static_cast<int>(set.pages.size());
    return set;
}

} // namespace aiaomr::purify::detail
