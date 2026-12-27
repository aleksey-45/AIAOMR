#include "internal.hpp"

#include <cstddef>
#include <optional>
#include <utility>

namespace aiaomr::measure::detail {
namespace {

// M-79：把“本格 + 左右邻域”扩展图的检测结果并回本格结果。落在邻域条里的只接受仍贴着
// 本格左/右缘的斜线（截断斜线），避免邻格内部滑线被误绑到本格 block（bar20 回归防护）。
void merge_margin_slides(const skeleton::MeasureInput& crop, const common::Image& image,
                         const TabScan& scan, const ReadOptions& options,
                         std::vector<TabSlide>& slides) {
    int left_width = 0;
    const common::Image extended =
        extended_slide_image(image, crop.slide_margin_left, crop.slide_margin_right, &left_width);
    if (extended.empty()) {
        return;
    }
    // 扩展图坐标 = 左侧邻域宽 + 本格坐标；线位/块框先整体右移，检测后再映射回来。
    std::vector<float> lines = crop.tab_lines;
    for (float& line : lines) {
        line += static_cast<float>(left_width);
    }
    std::vector<TabBlock> shifted_blocks = scan.blocks;
    for (TabBlock& block : shifted_blocks) {
        block.box.x += left_width;
        for (common::Rect& glyph : block.glyph_boxes) {
            glyph.x += left_width;
        }
    }
    std::vector<TabSlide> extra =
        detect_tab_slides(extended, lines, shifted_blocks, scan.spacing, options.thresholds);
    for (TabSlide& slide : extra) {
        slide.box.x -= left_width;
        for (common::PointF& point : slide.ink) {
            point.x -= static_cast<float>(left_width);
        }
        // 扩展图检出的斜线分两类：
        // - 映射回本格后完全落在本格图内：墨迹属于本格，base 图漏检是 HoughLinesP 概率采样
        //   的随机性（同像素、不同图宽会得到不同线段），直接接受；
        // - 落在左/右邻域条里：只接受仍与本格边界带相交的截断斜线；完全在邻域且离边界
        //   >2px 的邻格内部滑线不接受（M-79 行为，防 bar20 类误绑）。
        if (!margin_slide_accepted(slide.box, image.width)) {
            continue;
        }
        bool replaced = false;
        for (TabSlide& existing : slides) {
            if (existing.block_index == slide.block_index &&
                existing.side_left == slide.side_left) {
                if (slide.length_deg > existing.length_deg) {
                    existing = slide;
                }
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            slides.push_back(std::move(slide));
        }
    }
}

} // namespace

TabSlideBinding detect_block_slides(const skeleton::MeasureInput& crop, const common::Image& image,
                                    const TabScan& scan, const ReadOptions& options) {
    TabSlideBinding binding;
    // 先跑本格原图（保持既有输出/行为），再用邻域扩展图补“跨 cell 边界”的滑线。
    // base 检测直接复用 scan_tab_digits 已算好的同口径 band ink（同一 (min+max)/2 阈值与
    // TAB 带），跳过 detect_tab_slides 里的整图 min/max 扫描与 band ink 重建；band 缺失时
    // （手工构造的 TabScan/测试）退回旧路径。
    const bool band_reusable =
        !scan.band_ink.empty() && scan.band_height > 2 &&
        scan.band_ink.size() ==
            static_cast<std::size_t>(image.width) * static_cast<std::size_t>(scan.band_height);
    if (band_reusable) {
        binding.slides =
            detect_slides_in_ink(scan.band_ink, image.width, scan.band_height, scan.band_top,
                                 scan.blocks, scan.spacing, options.thresholds.tab_slides);
    } else {
        binding.slides =
            detect_tab_slides(image, crop.tab_lines, scan.blocks, scan.spacing, options.thresholds);
    }
    merge_margin_slides(crop, image, scan, options, binding.slides);

    binding.block_slides.resize(scan.blocks.size());
    for (std::size_t index = 0; index < binding.slides.size(); ++index) {
        const TabSlide& slide = binding.slides[index];
        if (slide.block_index < 0 ||
            slide.block_index >= static_cast<int>(binding.block_slides.size())) {
            continue;
        }
        const std::optional<SlideKind> kind = slide_kind_for(slide.side_left, slide.up);
        if (!kind.has_value()) {
            continue;
        }
        // 括号连音块 `(3)` 的括号本身是斜弧，会被 Hough 当滑线：括号块上的“斜线”不算滑音。
        if (scan.blocks[static_cast<std::size_t>(slide.block_index)].tied) {
            continue;
        }
        TabBlockSlides& sides = binding.block_slides[static_cast<std::size_t>(slide.block_index)];
        if (slide.side_left) {
            if (!sides.in.has_value()) {
                sides.in = kind;
                sides.mark_in = static_cast<int>(index);
            }
        } else if (!sides.out.has_value()) {
            sides.out = kind;
            sides.mark_out = static_cast<int>(index);
        }
    }
    return binding;
}

} // namespace aiaomr::measure::detail
