#include "apply.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "../internal/image_ops.hpp"
#include "../internal/page_ops.hpp"
#include "../page_finalize.hpp"
#include "../warnings.hpp"
#include "cut.hpp"
#include "layout.hpp"
#include "restack.hpp"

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

// 重排前原页只在 dump/review 时需要；写盘后即丢弃，不常驻 PurifiedSet。
void write_original_pages(const PurifiedSet& set, const PurifyOptions& options) {
    if (options.original_png_dir.empty()) {
        return;
    }
    std::error_code create_error;
    std::filesystem::create_directories(options.original_png_dir, create_error);
    if (create_error) {
        return;
    }
    const std::filesystem::path dir(options.original_png_dir);
    for (const PurifiedPage& page : set.pages) {
        if (page.image.empty()) {
            continue;
        }
        const std::string name = "page_" + page_label(page.index) + ".original.png";
        if (auto written = common::encode_png(page.image, dir / name); !written) {
            std::fprintf(stderr, "aiaomr: purify: original page write failed: %s\n",
                         written.error().message.c_str());
        }
    }
}

std::string restacked_source_id(const PurifiedSet& original,
                                const std::vector<ScoreSystem>& systems) {
    std::vector<int> source_pages;
    for (const ScoreSystem& system : systems) {
        if (std::find(source_pages.begin(), source_pages.end(), system.source_page) ==
            source_pages.end()) {
            source_pages.push_back(system.source_page);
        }
    }
    std::string joined;
    for (const int source_page : source_pages) {
        if (source_page < 0 || static_cast<std::size_t>(source_page) >= original.pages.size()) {
            continue;
        }
        if (!joined.empty()) {
            joined += "+";
        }
        joined += original.pages[static_cast<std::size_t>(source_page)].source_id;
    }
    if (joined.empty()) {
        joined = "restacked";
    }
    return joined;
}

// 一张重排页 → 最终 PurifiedPage。字段与旧批量 build_restacked_pages 完全一致；唯一的
// 差别是源页 image/mask 已在 restack 搬完最后一条 band 后释放，这里只读 source_id 等元数据。
PurifiedPage build_restacked_page(RestackedPage&& source, const PurifiedSet& original,
                                  const common::RowPlan& plan, const PurifyOptions& options,
                                  std::vector<PurifyWarning>& warnings, int index) {
    PurifiedPage page;
    page.image = std::move(source.image);
    if (page.image.empty()) {
        return page;
    }
    page.index = index;
    page.systems = std::move(source.systems);
    page.restacked = true;
    page.layout = common::legacy_rows(plan);
    page.source_id = restacked_source_id(original, page.systems);
    // 重排只搬 band 像素，重排页掩码恒为全 0：report 只记尺寸与 coverage=0，dump 对全 0
    // 掩码不产 mask 标注。这里只保留与最终页同尺寸的“无区域”掩码（bits 为空），不再分配
    // 一整张 W×H 零掩码（plan_b restack 约 202 MB）；裁剪后按最终页尺寸回填。
    const bool keep_mask_dims = options.keep_page_mask;
    // 重排页也按内容框裁白边：systems 的 band/core/rows 跟随平移到裁剪后页坐标。
    crop_page_to_content(page, options.content_margin, warnings);
    if (keep_mask_dims) {
        page.mask.width = page.image.width;
        page.mask.height = page.image.height;
    }
    return page;
}

void number_restacked_systems(std::vector<PurifiedPage>& pages) {
    int next_index = 1;
    for (PurifiedPage& page : pages) {
        for (ScoreSystem& system : page.systems) {
            system.index = next_index++;
            system.page = page.index;
        }
    }
}

} // namespace

Result<void> apply_system_layout(PurifiedSet& set, const common::RowPlan& plan,
                                 const PurifyOptions& options) {
    if (!options.detect_systems || set.pages.empty()) {
        return {};
    }
    std::vector<PurifyWarning> warnings;
    const SystemLayoutParams params = layout_params(options);
    std::size_t total_systems = 0;
    int next_index = 1;
    for (PurifiedPage& page : set.pages) {
        if (auto detected = detect_page_systems(page, plan, params, next_index, warnings);
            !detected) {
            append_warnings(set.report.warnings, warnings);
            return detected.error();
        }
        total_systems += page.systems.size();
    }
    // 绑定页号超出输出页数：显式报缺失（页内 system 越界已在 build_systems 报）。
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
    if (options.restack && total_systems > 0) {
        write_original_pages(set, options);
        RestackParams restack_params;
        restack_params.gap_deg = options.restack_gap_deg;
        restack_params.margin_deg = options.system_margin_deg;
        restack_params.max_side_px = effective_page_max_side(options);
        // 逐张产出重排页并直接建最终 PurifiedPage：不常驻整份 RestackedPage 向量，源页在
        // 其最后一条 band 搬完后即释放像素。布局/告警/错误仍在任何搬像素之前完成。
        std::vector<PurifiedPage> pages;
        auto restacked =
            restack_systems_each(set.pages, restack_params, warnings, [&](RestackedPage&& source) {
                PurifiedPage page = build_restacked_page(std::move(source), set, plan, options,
                                                         warnings, static_cast<int>(pages.size()));
                if (!page.image.empty()) {
                    pages.push_back(std::move(page));
                }
            });
        if (!restacked) {
            append_warnings(set.report.warnings, warnings);
            return restacked.error();
        }
        if (!pages.empty()) {
            number_restacked_systems(pages);
            set.pages = std::move(pages);
        }
    }
    // T14：restack/编号完成后（坐标为最终净化页坐标）做行归属/切割与 kDrop 丢弃。
    for (PurifiedPage& page : set.pages) {
        cut_row_ownership(page);
    }
    append_warnings(set.report.warnings, warnings);
    return {};
}

Result<void> apply_system_layout_to_page(PurifiedPage& page, const common::RowPlan& plan,
                                         const PurifyOptions& options, int first_index,
                                         std::vector<PurifyWarning>& warnings) {
    if (!options.detect_systems) {
        return {};
    }
    if (options.restack) {
        return common::make_error(
            common::ErrorCode::kPurifyFailed,
            "purify_append: restack needs all pages at once; use the batch purify() entry for V/S");
    }
    if (auto detected =
            detect_page_systems(page, plan, layout_params(options), first_index, warnings);
        !detected) {
        return detected.error();
    }
    cut_row_ownership(page);
    return {};
}

} // namespace aiaomr::purify::detail
