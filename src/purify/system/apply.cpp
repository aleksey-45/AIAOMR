#include "apply.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "../internal/image_ops.hpp"
#include "../warnings.hpp"
#include "cut.hpp"
#include "layout.hpp"
#include "restack.hpp"
#include "strip.hpp"

namespace aiaomr::purify::detail {
namespace {

// 与 evidence/dump 的 page_XXX 编号一致（1 起、3 位补零），保证 original.png 同目录同名族。
constexpr int kPageLabelWidth = 3;

std::string page_label(int index) {
    std::string text = std::to_string(std::max(0, index) + 1);
    while (static_cast<int>(text.size()) < kPageLabelWidth) {
        text.insert(text.begin(), '0');
    }
    return text;
}

SystemLayoutParams layout_params(const PurifyOptions& options) {
    SystemLayoutParams params;
    // 拼接页上的短带可能是被页边或帧边切掉的真系统：按 clipped_* 标记保留，
    // 不能沿用 V 拼接时的“半系统”过滤（那会把整条小节丢掉）。
    params.detect.drop_half_bands = false;
    params.system_margin_deg = options.system_margin_deg;
    params.mark_margin_deg = options.mark_margin_deg;
    return params;
}

int vertical_overlap(const common::Rect& a, const common::Rect& b) {
    const int y0 = std::max(a.y, b.y);
    const int y1 = std::min(a.y1(), b.y1());
    return std::max(0, y1 - y0);
}

// 把 stitch 阶段的跨帧合并证据挂到命中它的系统上：按纵向重叠最大的一条 origin，
// 且重叠不少于较短一边的一半，避免把相邻系统的证据串错。
void attach_merge_evidence(PurifiedPage& page) {
    if (page.system_origins.empty()) {
        return;
    }
    for (ScoreSystem& system : page.systems) {
        const SystemOrigin* best = nullptr;
        int best_overlap = 0;
        for (const SystemOrigin& origin : page.system_origins) {
            const int overlap = vertical_overlap(system.band, origin.band);
            if (overlap > best_overlap) {
                best_overlap = overlap;
                best = &origin;
            }
        }
        if (best == nullptr) {
            continue;
        }
        const int shorter = std::min(system.band.height, best->band.height);
        if (best_overlap * 2 < shorter) {
            continue;
        }
        system.merged_from = best->merged_from;
        system.merge_confidence = best->merge_confidence;
    }
}

// 重排前原页只在 dump/review 时需要；写盘后即丢弃，不常驻 PurifiedSet。
void write_original_page(const PurifiedPage& page, const PurifyOptions& options) {
    if (options.original_png_dir.empty() || page.image.empty()) {
        return;
    }
    std::error_code create_error;
    std::filesystem::create_directories(options.original_png_dir, create_error);
    if (create_error) {
        return;
    }
    const std::filesystem::path dir(options.original_png_dir);
    const std::string name = "page_" + page_label(page.index) + ".original.png";
    if (auto written = common::encode_png(page.image, dir / name); !written) {
        std::fprintf(stderr, "aiaomr: purify: original page write failed: %s\n",
                     written.error().message.c_str());
    }
}

Result<void> detect_page_systems(PurifiedPage& page, const common::RowPlan& plan,
                                 const SystemLayoutParams& params, int& next_index,
                                 std::vector<PurifyWarning>& warnings) {
    page.layout = common::legacy_rows(plan);
    auto systems = build_systems(to_gray(page.image), plan, params, warnings, page.index);
    if (!systems) {
        return systems.error();
    }
    page.systems = systems.take();
    attach_merge_evidence(page);
    for (ScoreSystem& system : page.systems) {
        system.index = next_index++;
        system.page = page.index;
        system.source_page = page.index; // 重排前的来源页，重排后保持不变
    }
    return {};
}

} // namespace

Result<void> recognize_page(PurifiedPage& page, const common::RowPlan& plan,
                            const PurifyOptions& options, int& next_index,
                            std::vector<PurifyWarning>& warnings,
                            std::vector<PurifiedSystem>& out_systems) {
    if (!page.image.empty()) {
        page.image_width = page.image.width;
        page.image_height = page.image.height;
    }
    if (options.detect_systems && !page.image.empty()) {
        if (auto detected = detect_page_systems(page, plan, layout_params(options), next_index,
                                                warnings);
            !detected) {
            return detected.error();
        }
        cut_row_ownership(page);
    }
    if (options.restack) {
        write_original_page(page, options);
    }
    std::vector<PurifiedSystem> records = build_system_records(page);
    out_systems.insert(out_systems.end(), std::make_move_iterator(records.begin()),
                       std::make_move_iterator(records.end()));
    // 有系统的页：页像素只作单页收口缓冲，裁条后立即释放。零系统页只有显式请求页证据
    // （keep_page_images）时才保留 fallback 图；mask 仅 keep_page_mask 时保留给 dump。
    if (!page.systems.empty() || !options.keep_page_images) {
        page.image = common::Image{};
    }
    if (!options.keep_page_mask) {
        page.mask = Mask{};
    }
    return {};
}

Result<void> finish_system_layout(PurifiedSet& set, const common::RowPlan& plan,
                                 const PurifyOptions& options) {
    if (!options.detect_systems || set.pages.empty()) {
        return {};
    }
    std::vector<PurifyWarning> warnings;
    for (const common::SystemRowPattern& pattern : plan.patterns) {
        if (pattern.binding.has_value() &&
            pattern.binding->page > static_cast<int>(set.pages.size())) {
            add_warning(warnings, "row_plan_binding_missing",
                        "bound row pattern @" + std::to_string(pattern.binding->page) + "." +
                            std::to_string(pattern.binding->system) + " targets missing page " +
                            std::to_string(pattern.binding->page) + " (" +
                            std::to_string(set.pages.size()) + " page(s))");
        }
    }
    if (options.restack && !set.systems.empty()) {
        if (auto projected = restack_system_records(set, plan, options, warnings); !projected) {
            append_warnings(set.report.warnings, warnings);
            return projected.error();
        }
    }
    append_warnings(set.report.warnings, warnings);
    return {};
}

} // namespace aiaomr::purify::detail
