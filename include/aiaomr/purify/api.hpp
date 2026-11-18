#pragma once

// purify 层公共 API：P/V/S 输入净化为 PurifiedSet（页面、内容框、掩码、报告）。
// 只做机械图像处理；不读音符、不调 AI。规范见 docs/spec/purify_spec.md。

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"

namespace aiaomr::purify {

using common::Result;

enum class PurifyClass { kP, kV, kS };

std::string_view purify_class_name(PurifyClass cls);

struct Mask {
    int width{0};
    int height{0};
    std::vector<uint8_t> bits;   // 0=可用；255=无证据（UI/遮挡）；按行存储

    bool empty() const { return width <= 0 || height <= 0 || bits.empty(); }
    std::size_t index(int x, int y) const {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
               static_cast<std::size_t>(x);
    }
    uint8_t at(int x, int y) const { return bits[index(x, y)]; }
};

struct PurifiedPage {
    common::Image image;        // 净化后整页，RGB 8-bit
    common::Rect content;       // 页面内的有效乐谱区域（页面坐标）
    Mask mask;                  // 与 image 同尺寸；P 类可全 0
    int index{0};               // 从 0 开始
    std::string source_id;      // 原文件名/帧号/段号
    std::vector<int> seams;     // 拼接接缝的 y 像素（页面坐标，升序）；空=未拼接
};

struct PurifyWarning {
    std::string code;
    std::string message;
    std::optional<common::Rect> where;
};

struct PurifyReport {
    PurifyClass cls{PurifyClass::kP};
    std::vector<PurifyWarning> warnings;
    int input_frames{0};
    int dropped_frames{0};
    int output_pages{0};
    double duration_ms{0.0};
};

struct PurifiedSet {
    std::vector<PurifiedPage> pages;
    PurifyReport report;
};

struct PurifyOptions {
    bool enable_deskew{true};
    bool enable_denoise{true};     // normalize 的 3x3 中值去噪；关闭后只统一 RGB
    double min_deskew_deg{0.5};
    double max_deskew_deg{5.0};
    double min_overlap{0.05};
    double max_ui_cover{0.40};
    double content_margin{0.01};
    int max_side_px{4096};
    int max_pages{64};
    std::vector<std::string> source_ids;   // P 多页的来源标识；空则自动生成 frame_XXX
    bool stitch_gaps{false};               // V：无可信重叠时按输入顺序直接接上（默认仍多页）
    bool clean_video_ui{false};           // V：拼页前裁/抹 UI 条并裁空白边（视频截图适配）
    bool suppress_color_ui{true};         // V：按颜色抹掉视频 UI 叠色（黄色小节高亮/青蓝播放线/蓝色进度条）
    bool system_stitch{false};            // V：按系统带对齐/去重拼页（优先于整帧拼接）
};

Result<PurifiedSet> purify(std::span<const common::Image> frames,
                           const recognition::ImageProfile& profile,
                           const PurifyOptions& options);

Result<PurifiedSet> purify(const common::Image& image,
                           const recognition::ImageProfile& profile,
                           const PurifyOptions& options);

// 从合并后的 config JSON 读取本层参数（缺键/坏类型回退默认值）。
Result<PurifyOptions> load_options(const common::Json& config);

// 结果序列化：dump 的 report.json 与 CLI 共用，字段见 docs/spec/purify_spec.md §7。
common::Json to_json(const PurifiedSet& set);

// 审核输出：page_XXX.purified.png、page_XXX.stitch.png（仅拼接页）与 annotations.json；
// 不输出 before 对照图与 mask.png。
void dump(const PurifiedSet& set, const common::DumpOptions& options);

}  // namespace aiaomr::purify
