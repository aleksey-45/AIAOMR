#include "page_finalize.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/purify/api.hpp"
#include "crop/content_box.hpp"
#include "internal/image_ops.hpp"
#include "internal/page_ops.hpp"
#include "mask/overlay.hpp"
#include "stitch/overlap.hpp"
#include "system/apply.hpp"
#include "warnings.hpp"

namespace aiaomr::purify::detail {
namespace {

std::string pad_id(int value) {
    std::string text = std::to_string(std::max(0, value));
    while (text.size() < 3) {
        text.insert(text.begin(), '0');
    }
    return text;
}

std::string join_source_ids(const std::vector<int>& indices, const std::string& prefix) {
    if (indices.empty()) {
        return prefix + "000";
    }
    if (indices.size() == 1) {
        return prefix + pad_id(indices.front());
    }
    bool consecutive = true;
    for (std::size_t position = 1; position < indices.size(); ++position) {
        if (indices[position] != indices[position - 1] + 1) {
            consecutive = false;
            break;
        }
    }
    if (consecutive) {
        return prefix + pad_id(indices.front()) + ".." + prefix + pad_id(indices.back());
    }
    std::string joined = prefix + pad_id(indices.front());
    for (std::size_t position = 1; position < indices.size(); ++position) {
        joined += "+" + prefix + pad_id(indices[position]);
    }
    return joined;
}

// page_finalize 分阶段 helper：尺度估计、按 seam 切页与缩放告警。
// 缩放后的最小可检测尺度（估算值；低于此值标 degraded，不静默继续）。
inline constexpr double kMinLineThicknessPx = 1.0;
inline constexpr double kMinStaffSpacingPx = 8.0;

struct LineMetrics {
    double spacing_px{0.0};   // 相邻谱线中心距中位数
    double thickness_px{0.0}; // 谱线行连续厚度中位数
    bool valid() const {
        return spacing_px > 0.0 && thickness_px > 0.0;
    }
};

inline double median_of(std::vector<double>& values) {
    if (values.empty()) {
        return 0.0;
    }
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}

// 按行统计暗像素比例，连续 >50% 的行为一条长横线。
inline std::vector<int> long_line_rows(const GrayImage& small, int threshold) {
    std::vector<int> line_rows;
    for (int y = 0; y < small.height; ++y) {
        int dark = 0;
        for (int x = 0; x < small.width; ++x) {
            if (small.at(x, y) < threshold) {
                ++dark;
            }
        }
        if (static_cast<double>(dark) / small.width > 0.5) {
            line_rows.push_back(y);
        }
    }
    return line_rows;
}

// 估算谱线/弦线间距与线厚：缩略图上按行统计暗像素比例，连续 >50% 的行为一条长横线。
// 只用于“缩放后是否还能检测”的尺度守卫，不参与检测；无长横线时返回 invalid。
inline LineMetrics estimate_line_metrics(const common::Image& image) {
    LineMetrics metrics;
    if (image.empty()) {
        return metrics;
    }
    constexpr int kAnalysisMaxSide = 1024;
    const GrayImage gray = detail::to_gray(image);
    const int longest = std::max(gray.width, gray.height);
    const GrayImage small =
        longest > kAnalysisMaxSide ? detail::downscale_gray(gray, kAnalysisMaxSide) : gray;
    if (small.empty()) {
        return metrics;
    }
    const int threshold = std::max(1, detail::otsu_threshold(small));
    const std::vector<int> line_rows = long_line_rows(small, threshold);
    if (line_rows.empty()) {
        return metrics;
    }
    const double scale_y = static_cast<double>(gray.height) / small.height;
    std::vector<double> run_rows;
    std::vector<double> centers;
    int run_begin = line_rows.front();
    int previous = line_rows.front();
    for (std::size_t index = 1; index <= line_rows.size(); ++index) {
        const bool done = index == line_rows.size() || line_rows[index] != previous + 1;
        if (done) {
            const int run = previous - run_begin + 1;
            run_rows.push_back(static_cast<double>(run));
            centers.push_back(
                (static_cast<double>(run_begin) + static_cast<double>(previous) + 1.0) / 2.0 *
                scale_y);
            if (index == line_rows.size()) {
                break;
            }
            run_begin = line_rows[index];
        }
        previous = line_rows[index];
    }
    metrics.thickness_px = median_of(run_rows) * scale_y;
    std::vector<double> gaps;
    for (std::size_t index = 1; index < centers.size(); ++index) {
        gaps.push_back(centers[index] - centers[index - 1]);
    }
    metrics.spacing_px = median_of(gaps);
    return metrics;
}

struct SplitPart {
    common::Image image;
    Mask mask;
    std::vector<int> seams; // 局部 y（相对本段）
    std::vector<SystemOrigin> origins;
    int y0{0};
    int y1{0};
};

inline bool seam_inside_band(const StitchedPage& page, int y) {
    for (const SystemOrigin& origin : page.system_origins) {
        if (y > origin.band.y && y < origin.band.y1()) {
            return true;
        }
    }
    return false;
}

// 规划 seam 切口；nullopt 表示某段无法满足 max_side，调用方回退整页缩放。
inline std::optional<std::vector<int>> plan_seam_cuts(const StitchedPage& page,
                                                      const std::vector<int>& seams, int max_side) {
    std::vector<int> cuts;
    int current = 0;
    std::size_t index = 0;
    while (current < page.image.height && page.image.height - current > max_side) {
        int best = -1;
        for (; index < seams.size(); ++index) {
            if (seams[index] <= current) {
                continue;
            }
            if (seams[index] - current > max_side) {
                break;
            }
            if (seam_inside_band(page, seams[index])) {
                continue; // 不切进 band：跳到下一个 gap seam（无则回退整页缩放）
            }
            best = seams[index];
        }
        if (best < 0) {
            return std::nullopt; // 某段在下一个 seam 前已超限：切页无法满足，回退整页缩放
        }
        cuts.push_back(best);
        current = best;
    }
    // 最后一段也要 ≤ max_side，否则回退整页缩放。
    if (page.image.height - (cuts.empty() ? 0 : cuts.back()) > max_side) {
        return std::nullopt;
    }
    return cuts;
}

inline std::vector<SplitPart> whole_page_parts(StitchedPage& page) {
    std::vector<SplitPart> one;
    SplitPart part;
    part.image = std::move(page.image);
    part.mask = std::move(page.mask);
    part.seams = std::move(page.seams);
    part.origins = std::move(page.system_origins);
    part.y0 = 0;
    part.y1 = part.image.height;
    one.push_back(std::move(part));
    return one;
}

inline SplitPart make_split_part(const StitchedPage& page, int start, int end) {
    SplitPart part;
    const common::Rect rect{0, start, page.image.width, end - start};
    part.image = detail::crop_image(page.image, rect);
    if (!page.mask.empty()) {
        part.mask = detail::crop_mask(page.mask, rect);
    }
    for (const int seam : page.seams) {
        if (seam > start && seam < end) {
            part.seams.push_back(seam - start);
        }
    }
    for (const SystemOrigin& origin : page.system_origins) {
        const int top = std::max(origin.band.y, start);
        const int bottom = std::min(origin.band.y1(), end);
        if (bottom <= top) {
            continue;
        }
        SystemOrigin clipped = origin;
        clipped.band = common::Rect{origin.band.x, top - start, origin.band.width, bottom - top};
        part.origins.push_back(std::move(clipped));
    }
    part.y0 = start;
    part.y1 = end;
    return part;
}

inline std::vector<SplitPart> split_by_seams(StitchedPage& page, int max_side) {
    // 宽度超限靠切页解决不了；无 seam 也无法按页来源切。
    if (page.image.empty() || page.image.height <= max_side || page.image.width > max_side ||
        page.seams.empty()) {
        return whole_page_parts(page);
    }
    std::vector<int> seams = page.seams;
    std::sort(seams.begin(), seams.end());
    seams.erase(std::unique(seams.begin(), seams.end()), seams.end());
    // 硬约束（task-84）：页边界只能落在 system band 之间，禁止切进 staff/TAB 行组内部。
    // 落在任何 system_origins.band 内部的 seam 一律不采用；若因此某段超 page_max_side，
    // 回退整页等比缩放（调用方会记录 page_scaled/degraded），绝不切进 band。
    const std::optional<std::vector<int>> cuts = plan_seam_cuts(page, seams, max_side);
    if (!cuts) {
        return whole_page_parts(page);
    }
    std::vector<SplitPart> parts;
    int start = 0;
    for (std::size_t part_index = 0; part_index <= cuts->size(); ++part_index) {
        const int end = part_index < cuts->size() ? (*cuts)[part_index] : page.image.height;
        if (end <= start) {
            continue;
        }
        parts.push_back(make_split_part(page, start, end));
        start = end;
    }
    return parts;
}

inline std::string page_scale_message(int old_width, int old_height, int new_width, int new_height,
                                      double scale, const LineMetrics& before) {
    std::string message = "page scaled to fit max_side: " + std::to_string(old_width) + "x" +
                          std::to_string(old_height) + " -> " + std::to_string(new_width) + "x" +
                          std::to_string(new_height) + " scale=" + std::to_string(scale);
    if (before.valid()) {
        message += " line_thickness=" + std::to_string(before.thickness_px) + "px->" +
                   std::to_string(before.thickness_px * scale) +
                   "px staff_spacing=" + std::to_string(before.spacing_px) + "px->" +
                   std::to_string(before.spacing_px * scale) + "px";
    } else {
        message += " line_metrics=unavailable";
    }
    return message;
}

inline std::vector<int> scale_seams_for_page(const std::vector<int>& seams, double scale,
                                             int height) {
    std::vector<int> scaled_seams;
    scaled_seams.reserve(seams.size());
    for (const int seam : seams) {
        const int value =
            std::clamp(static_cast<int>(std::lround(seam * scale)), 0, std::max(0, height - 1));
        if (scaled_seams.empty() || scaled_seams.back() != value) {
            scaled_seams.push_back(value);
        }
    }
    if (!std::is_sorted(scaled_seams.begin(), scaled_seams.end())) {
        std::sort(scaled_seams.begin(), scaled_seams.end());
        scaled_seams.erase(std::unique(scaled_seams.begin(), scaled_seams.end()),
                           scaled_seams.end());
    }
    return scaled_seams;
}

// 记 page_scaled；缩放后线厚/线距低于检测下限时再记 page_scale_degraded。
inline void add_page_scale_warnings(std::vector<PurifyWarning>& warnings, int old_width,
                                    int old_height, int new_width, int new_height, double scale,
                                    const LineMetrics& before) {
    add_warning(warnings, "page_scaled",
                page_scale_message(old_width, old_height, new_width, new_height, scale, before),
                common::Rect{0, 0, old_width, old_height});
    if (before.valid()) {
        const double thickness_after = before.thickness_px * scale;
        const double spacing_after = before.spacing_px * scale;
        if (thickness_after < kMinLineThicknessPx || spacing_after < kMinStaffSpacingPx) {
            add_warning(warnings, "page_scale_degraded",
                        "scaled page below detection scale: line_thickness=" +
                            std::to_string(thickness_after) +
                            "px staff_spacing=" + std::to_string(spacing_after) + "px (min " +
                            std::to_string(kMinLineThicknessPx) + "/" +
                            std::to_string(kMinStaffSpacingPx) + "px)",
                        std::nullopt);
        }
    }
}

// source_map 映射输入帧号并按首次出现去重：S 一帧可切多段，source_frames 的契约是
// “输入帧索引列表”；否则 source_id 会出现 "a.png+a.png"。
inline std::vector<int> collect_unique_source_indices(const StitchedPage& page,
                                                      std::span<const int> source_map) {
    std::vector<int> original_indices;
    original_indices.reserve(page.sources.size());
    for (const int position : page.sources) {
        if (position >= 0 && static_cast<std::size_t>(position) < source_map.size()) {
            original_indices.push_back(source_map[static_cast<std::size_t>(position)]);
        }
    }
    std::vector<int> unique_indices;
    unique_indices.reserve(original_indices.size());
    for (const int index : original_indices) {
        if (std::find(unique_indices.begin(), unique_indices.end(), index) ==
            unique_indices.end()) {
            unique_indices.push_back(index);
        }
    }
    return unique_indices;
}

// 把切好的段逐段收口为页；返回 true 表示达到 max_pages 截断（已记 warning）。
inline Result<bool> append_split_parts(std::vector<SplitPart>&& parts,
                                       const std::string& base_source_id,
                                       const std::vector<int>& original_indices,
                                       const PurifyOptions& options, const common::RowPlan& plan,
                                       int max_pages, PurifiedSet& set) {
    for (std::size_t part_index = 0; part_index < parts.size(); ++part_index) {
        if (static_cast<int>(set.pages.size()) >= max_pages) {
            add_warning(set.report.warnings, "max_pages_exceeded",
                        "output pages truncated at max_pages=" + std::to_string(max_pages),
                        std::nullopt);
            return true;
        }
        SplitPart& part = parts[part_index];
        std::string source_id = base_source_id;
        if (parts.size() > 1) {
            source_id += "-part" + std::to_string(part_index + 1);
        }
        PurifiedPage page =
            finalize_page(std::move(part.image), std::move(part.mask), std::move(part.seams),
                          std::move(part.origins), source_id, options, set.report.warnings);
        if (page.image.empty()) {
            continue;
        }
        page.index = static_cast<int>(set.pages.size());
        page.source_frames = original_indices;
        int next_index = static_cast<int>(set.systems.size()) + 1;
        if (auto recognized = recognize_page(page, plan, options, next_index,
                                             set.report.warnings, set.systems);
            !recognized) {
            return recognized.error();
        }
        set.pages.push_back(std::move(page));
    }
    return false;
}

// 评估模式：max_ui_cover 过高不再只 warning，标 degraded（人工 review 保持照常出图）。
inline void mark_degraded_report(const PurifyOptions& options, PurifiedSet& set) {
    bool degraded = false;
    for (const PurifyWarning& warning : set.report.warnings) {
        if (warning.code == "page_scale_degraded") {
            degraded = true;
        }
        if (warning.code == "mask_high_coverage" && options.evaluation_mode) {
            degraded = true;
        }
    }
    if (degraded && options.evaluation_mode) {
        add_warning(set.report.warnings, "ui_cover_degraded",
                    "evaluation mode: UI mask coverage above max_ui_cover; page not reliable",
                    std::nullopt);
    }
    set.report.degraded = degraded;
}

} // namespace

std::string frame_source_id(int index) {
    return "frame_" + pad_id(index);
}

void translate_system(ScoreSystem& system, int dx, int dy) {
    system.band.x += dx;
    system.band.y += dy;
    system.core.x += dx;
    system.core.y += dy;
    for (RowLine& row : system.rows) {
        for (float& line : row.lines) {
            line += static_cast<float>(dy);
        }
    }
}

void crop_page_to_content(PurifiedPage& page, double content_margin,
                          std::vector<PurifyWarning>& warnings, const GrayImage* precomputed_gray) {
    if (page.image.empty()) {
        return;
    }
    const common::Rect page_rect{0, 0, page.image.width, page.image.height};
    common::Rect box;
    if (const auto found = detail::find_content_box(page.image, content_margin, precomputed_gray);
        found) {
        box = common::intersect(found.value(), page_rect);
    } else {
        add_warning(warnings, "content_not_found",
                    "content box not found; whole page kept for review", std::nullopt);
        return;
    }
    if (box.empty() || (box.width >= page_rect.width && box.height >= page_rect.height)) {
        return;
    }
    page.image = detail::crop_image(page.image, box);
    if (!page.mask.empty()) {
        page.mask = detail::crop_mask(page.mask, box);
    }
    std::vector<int> seams;
    seams.reserve(page.seams.size());
    for (const int seam : page.seams) {
        const int y = seam - box.y;
        if (y >= 0 && y < page.image.height) {
            seams.push_back(y);
        }
    }
    page.seams = std::move(seams);
    for (SystemOrigin& origin : page.system_origins) {
        origin.band.x -= box.x;
        origin.band.y -= box.y;
    }
    for (ScoreSystem& system : page.systems) {
        translate_system(system, -box.x, -box.y);
    }
}

PurifiedPage finalize_page(common::Image image, Mask mask, std::vector<int> seams,
                           std::vector<SystemOrigin> origins, std::string source_id,
                           const PurifyOptions& options, std::vector<PurifyWarning>& warnings,
                           const GrayImage* precomputed_gray) {
    PurifiedPage page;
    if (image.empty()) {
        return page;
    }
    if (!options.keep_page_mask) {
        // 页面级 mask 只服务 dump/review 证据，下游层不读；不要求时直接弃掉，
        // 既不为"全 0 的一张 W*H"再分配，也不把调用方的副本一路带下去。
        mask = Mask{};
    }
    const int max_side = effective_page_max_side(options);
    const int longest = std::max(image.width, image.height);
    if (longest > max_side) {
        const int old_width = image.width;
        const int old_height = image.height;
        const LineMetrics metrics_before = estimate_line_metrics(image);
        const double scale = static_cast<double>(max_side) / static_cast<double>(longest);
        const int width = std::max(1, static_cast<int>(std::lround(image.width * scale)));
        const int height = std::max(1, static_cast<int>(std::lround(image.height * scale)));
        add_page_scale_warnings(warnings, old_width, old_height, width, height, scale,
                                metrics_before);
        image = detail::resize_rgb(image, width, height);
        precomputed_gray = nullptr;
        if (!mask.empty()) {
            mask = detail::resize_mask(mask, width, height);
        }
        seams = scale_seams_for_page(seams, scale, height);
        // 合并证据的 band 也要跟着缩放，否则 apply 按页坐标匹配会错位。
        for (SystemOrigin& origin : origins) {
            origin.band = detail::scale_rect(origin.band, scale, scale, width, height);
        }
    }
    if (!mask.empty() && (mask.width != image.width || mask.height != image.height)) {
        mask = detail::resize_mask(mask, image.width, image.height);
    }
    page.image = std::move(image);
    page.mask = std::move(mask);
    page.seams = std::move(seams);
    page.source_id = std::move(source_id);
    page.system_origins = std::move(origins);
    crop_page_to_content(page, options.content_margin, warnings, precomputed_gray);
    return page;
}

// 页 source_id：优先用 CLI 填的输入文件名（PurifyOptions.source_ids），
// 单帧=文件名；同帧切页=文件名-partN；多帧连续=first..last；不连续=a+b+c。
// 无 source_ids 时回退 frame_XXX（测试/内部调用）。
std::string source_names_for_page(const std::vector<int>& indices, const PurifyOptions& options,
                                  const std::string& prefix) {
    if (options.source_ids.empty()) {
        return join_source_ids(indices, prefix);
    }
    const auto name_of = [&](int index) {
        if (index >= 0 && static_cast<std::size_t>(index) < options.source_ids.size()) {
            return options.source_ids[static_cast<std::size_t>(index)];
        }
        return prefix + pad_id(std::max(0, index));
    };
    if (indices.empty()) {
        return prefix + "000";
    }
    if (indices.size() == 1) {
        return name_of(indices.front());
    }
    bool consecutive = true;
    for (std::size_t position = 1; position < indices.size(); ++position) {
        if (indices[position] != indices[position - 1] + 1) {
            consecutive = false;
            break;
        }
    }
    if (consecutive) {
        return name_of(indices.front()) + ".." + name_of(indices.back());
    }
    std::string joined = name_of(indices.front());
    for (std::size_t position = 1; position < indices.size(); ++position) {
        joined += "+" + name_of(indices[position]);
    }
    return joined;
}

Result<void> append_stitched_pages(StitchOutput&& stitched, std::span<const int> source_map,
                                  const std::string& prefix, const PurifyOptions& options,
                                  const common::RowPlan& plan, PurifiedSet& set) {
    const int max_pages = detail::effective_max_pages(options.max_pages);
    const int max_side = effective_page_max_side(options);
    bool truncated = false;
    for (StitchedPage& stitched_page : stitched.pages) {
        if (truncated) {
            break;
        }
        const int page_width = stitched_page.image.width;
        const int page_height = stitched_page.image.height;
        const std::vector<int> original_indices =
            collect_unique_source_indices(stitched_page, source_map);
        const std::string base_source_id = source_names_for_page(original_indices, options, prefix);
        // P0-3：超 max_side 先按 stitch 页来源（seams）切页；切不动才在 finalize_page 里缩放。
        std::vector<SplitPart> parts = split_by_seams(stitched_page, max_side);
        if (parts.size() > 1) {
            add_warning(set.report.warnings, "page_split",
                        "stitched page split by seams into " + std::to_string(parts.size()) +
                            " pages (height=" + std::to_string(page_height) +
                            " > max_side=" + std::to_string(max_side) + ")",
                        common::Rect{0, 0, page_width, page_height});
        }
        // 分段已各自持有裁片；整页已被 move，清掉本页剩余缓冲，避免收口时仍保留两份页图。
        stitched_page.image = common::Image{};
        stitched_page.mask = Mask{};
        stitched_page.seams.clear();
        stitched_page.system_origins.clear();
        auto appended = append_split_parts(std::move(parts), base_source_id, original_indices,
                                           options, plan, max_pages, set);
        if (!appended) {
            return appended.error();
        }
        if (appended.value()) {
            truncated = true;
        }
    }
    mark_degraded_report(options, set);
    return {};
}

} // namespace aiaomr::purify::detail
