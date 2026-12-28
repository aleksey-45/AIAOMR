#pragma once

// video/internal：V 类流程拆分后的内部数据结构与各 TU 函数。video_flow.cpp 只保留公共入口
// 编排；帧内 UI 清理、music ROI 检测、逐帧预处理与拼接规划分在 video/ 下的多个 TU 里。
// 内部头，只在 src/purify/ 内使用，不属于 public API。

#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../internal/image_ops.hpp"
#include "../stitch/overlap.hpp"

namespace aiaomr::purify::detail {

// ---- 帧内 UI 清理（frame_cleanup.cpp）：只改像素/掩码，不产 warning ----

// 半透明彩色叠加（小节高亮、播放头）在灰度上接近纸白，通道差却很明显。返回改动像素数。
int wipe_tint_overlays(common::Image& image);

// 找非空白墨迹边界（行/列暗像素数 > 2），外扩 margin；全白返回空矩形。
common::Rect ink_bounds(const common::Image& image, int margin);

// 视频截图常见顶部标题栏/底部播放器：整行暗比例 >0.3 的连续边带范围；无则空矩形。
common::Rect edge_ui_bounds(const common::Image& image);

// 去斜救回专用：剥掉与帧边界连通的暗色伪影（旋转外露边的深色填边、标题残条、播放器底栏）
// 及其封闭孔洞（黑条里的浅色标题字形）。这些区域在倾斜帧上不满足“整列 >50% 暗”的边带
// 判据而残留在内容框内，转正后落到页面左/右缘变成假墨迹；清理后的帧在墨迹外留有 margin，
// 谱面墨迹不接触帧边界，故可按“与边界连通”区分伪影与乐谱。image 就地抹白，mask 同尺寸时
// 同步标记无证据；返回抹白像素数（含孔洞）。
int strip_border_dark_artifacts(common::Image& image, Mask* mask);

// UI profile（旧 Python class5.ui_profile 的思路）：整行暗均值条（标题/状态/播放器条）+
// 彩色 overlay 只作“无证据”UI，不属于音乐内容；仅用于 ROI 内抹白/掩码，不裁穿音乐行。
struct UiProfile {
    std::vector<uint8_t> row_ui;   // 每行 1=整行 UI 条
    std::vector<uint8_t> pixel_ui; // 每个像素 1=彩色 overlay
};
UiProfile detect_ui_profile(const common::Image& image);

// ---- music ROI（music_roi.cpp）----

// 旧 Python 版 detection_gray：彩色像素不参与谱线/行检测，视为白底；只用于 ROI 检测，
// 不改输出像素。
GrayImage detection_gray(const common::Image& image);

// music ROI 检测（V 有序路径前置清理）：空矩形=检测不到线组或 ROI 过小；spacing_out=线距 px，
// outside_ink_out=ROI 外暗像素数。
common::Rect detect_music_roi_impl(const common::Image& image, int* spacing_out,
                                   int* outside_ink_out);

// ---- 逐帧预处理（frame_prepare.cpp）----

// 逐帧校验/归一/降采样/去噪/UI 掩码，再按 clean_video_ui 做帧内清理；
// 顺序与原单循环一致，warning 也按同样顺序追加。
struct PreparedFrames {
    std::vector<common::Image> images;
    std::vector<Mask> masks;
    std::vector<int> source_map;
    int dropped_frames{0};
};
PreparedFrames prepare_frames(std::span<const common::Image> frames, const PurifyOptions& options,
                              std::vector<PurifyWarning>& warnings);

// 占用式逐帧预处理：校验/归一/降采样后直接接管或移走 frames 里的像素，再原地做
// clean_video_ui（旧路径的 downscale_rgb→to_rgb 会为每帧整页复制一份）。帧内容随
// 处理被移走/清空；warning 产出顺序与 prepare_frames 一致。
PreparedFrames prepare_frames_owned(std::span<common::Image> frames, const PurifyOptions& options,
                                    std::vector<PurifyWarning>& warnings);

// ---- 单帧 UI 清理（ui_trim.cpp）----

// clean_video_ui 的逐帧清理：裁 UI 边带/抹白/去色/UI profile/裁 music ROI/裁内容/裁墨迹。
// mask_rects 是 UI 掩码并集矩形（全帧坐标，随后续裁剪平移/夹取）；mask 只在调用方要求
// 保留整张证据掩码时非空。warning 顺序与拆分前一致（每次清理各追加自己的 item）。
struct CleanFrame {
    common::Image image;
    Mask mask;
};
CleanFrame clean_frame_ui(common::Image frame, Mask mask, std::vector<common::Rect> mask_rects,
                          const PurifyOptions& options, int frame_index,
                          std::vector<PurifyWarning>& warnings);

// ---- 拼接规划（stitch_plan.cpp）----

// recognition 行结构声明进 stitch options（string_count / rows）：0=未声明，stitch 回退
// fragment 统计，不默认 4 弦。
PurifyOptions stitch_options_for(const PurifyOptions& options,
                                 const recognition::ImageProfile& profile);

struct VideoStitchResult {
    StitchOutput output;
    std::string assembly_json;
    int dropped_frames{0};
};

// 按 system_stitch 选择系统带拼接/整帧拼接；首轮系统带拼接无页且 enable_deskew 时先做
// raw-deskew-before-clean 回退（用 raw_frames 估角→转正→重新 clean），失败再走旧的已清理帧
// 去斜回退。借用路径传 raw_frames；owned 路径 raw_frames 为空、由 raw_paths 在回退触发时
// 惰性重解码并重放输入尺度预处理。warning 顺序：clean warnings → 回退 warning → 拼接 warnings。
VideoStitchResult
stitch_video_frames(const PreparedFrames& prepared, std::span<const common::Image> raw_frames,
                    std::span<const std::filesystem::path> raw_paths, const PurifyOptions& options,
                    const PurifyOptions& stitch_options, std::vector<PurifyWarning>& warnings);

} // namespace aiaomr::purify::detail
