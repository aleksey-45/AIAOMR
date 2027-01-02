#include "dump.hpp"

#include <algorithm>

#include <cmath>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "../internal/image_ops.hpp"
#include "../mask/overlay.hpp"

// purify 结果 JSON：public 的 to_json 写 report.json；detail 的 to_systems_json 写 systems.json
// （schema 见 docs/spec/purify_system_contract_spec.md §8）。浮点直接交给 nlohmann 打印。
namespace aiaomr::purify {
namespace {

common::Json row_kind_names(const std::vector<common::RowKind>& kinds) {
    common::Json names = common::Json::array();
    for (const common::RowKind kind : kinds) {
        names.push_back(std::string(common::row_kind_name(kind)));
    }
    return names;
}

common::Json rows_json(const std::vector<RowLine>& rows) {
    common::Json array = common::Json::array();
    for (const RowLine& row : rows) {
        array.push_back(common::Json{{"kind", std::string(common::row_kind_name(row.kind))},
                                     {"lines", row.lines}});
    }
    return array;
}

common::Json merged_from_json(const std::vector<MergePart>& parts) {
    common::Json array = common::Json::array();
    for (const MergePart& part : parts) {
        array.push_back(common::Json{{"frame", part.frame}, {"y0", part.y0}, {"y1", part.y1}});
    }
    return array;
}

// 行声明是整页属性：有系统时取第一条（同页系统由同一份 profile.rows 产出）。
bool page_layout_inferred(const PurifiedPage& page) {
    return !page.systems.empty() && page.systems.front().layout_inferred;
}

} // namespace

common::Json to_json(const PurifiedSet& set) {
    common::Json pages = common::Json::array();
    for (const PurifiedPage& page : set.pages) {
        const int page_width = page.image.empty() ? page.image_width : page.image.width;
        const int page_height = page.image.empty() ? page.image_height : page.image.height;
        common::Json entry;
        entry["index"] = page.index;
        entry["source_id"] = page.source_id;
        entry["source_frames"] = page.source_frames;
        entry["width"] = page_width;
        entry["height"] = page_height;
        std::size_t marked = 0;
        for (const uint8_t bit : page.mask.bits) {
            if (bit != 0) {
                ++marked;
            }
        }
        const double coverage =
            page.mask.bits.empty()
                ? 0.0
                : static_cast<double>(marked) / static_cast<double>(page.mask.bits.size());
        entry["mask"] = common::Json{
            {"width", page.mask.width}, {"height", page.mask.height}, {"coverage", coverage}};
        entry["seams"] = page.seams;
        pages.push_back(std::move(entry));
    }

    common::Json warnings = common::Json::array();
    for (const PurifyWarning& warning : set.report.warnings) {
        common::Json entry;
        entry["code"] = warning.code;
        entry["message"] = warning.message;
        if (warning.where.has_value()) {
            entry["where"] = common::rect_to_json(*warning.where);
        }
        warnings.push_back(std::move(entry));
    }

    common::Json json;
    json["schema_version"] = 1;
    json["layer"] = "purify";
    json["class"] = std::string(purify_class_name(set.report.cls));
    json["input_frames"] = set.report.input_frames;
    json["dropped_frames"] = set.report.dropped_frames;
    json["output_pages"] = set.report.output_pages;
    json["duration_ms"] = set.report.duration_ms;
    json["pages"] = std::move(pages);
    common::Json scale_events = common::Json::array();
    for (const PurifyScaleEvent& event : set.report.input_scale_events) {
        scale_events.push_back({{"frame", event.frame},
                                {"estimated_deg", event.estimated_deg},
                                {"target_deg", event.target_deg},
                                {"scale", event.scale},
                                {"code", event.code}});
    }
    json["input_scale_events"] = std::move(scale_events);
    json["warnings"] = std::move(warnings);
    return json;
}

namespace detail {

bool has_systems(const PurifiedSet& set) {
    for (const PurifiedPage& page : set.pages) {
        if (!page.systems.empty()) {
            return true;
        }
    }
    return false;
}

common::Json to_systems_json(const PurifiedSet& set) {
    common::Json pages = common::Json::array();
    for (const PurifiedPage& page : set.pages) {
        const int page_width = page.image.empty() ? page.image_width : page.image.width;
        const int page_height = page.image.empty() ? page.image_height : page.image.height;
        common::Json entry;
        entry["page"] = page.index;
        entry["image"] = common::Json{{"width", page_width}, {"height", page_height}};
        entry["restacked"] = page.restacked;
        entry["layout"] = row_kind_names(page.layout);
        entry["layout_inferred"] = page_layout_inferred(page);
        common::Json systems = common::Json::array();
        for (const ScoreSystem& system : page.systems) {
            common::Json item;
            item["index"] = system.index;
            item["band"] = common::rect_to_json(system.band);
            item["core"] = common::rect_to_json(system.core);
            item["deg"] = system.deg;
            item["deg_estimated"] = system.deg_estimated;
            item["missing_rows"] = row_kind_names(system.missing_rows);
            item["rows"] = rows_json(system.rows);
            item["source_page"] = system.source_page;
            item["merged_from"] = merged_from_json(system.merged_from);
            item["merge_confidence"] = system.merge_confidence;
            systems.push_back(std::move(item));
        }
        entry["systems"] = std::move(systems);
        pages.push_back(std::move(entry));
    }
    common::Json json;
    json["schema_version"] = 1;
    json["pages"] = std::move(pages);
    common::Json scale_events = common::Json::array();
    for (const PurifyScaleEvent& event : set.report.input_scale_events) {
        scale_events.push_back({{"frame", event.frame},
                                {"estimated_deg", event.estimated_deg},
                                {"target_deg", event.target_deg},
                                {"scale", event.scale},
                                {"code", event.code}});
    }
    json["input_scale_events"] = std::move(scale_events);
    return json;
}

} // namespace detail

} // namespace aiaomr::purify

namespace aiaomr::purify::detail {
namespace {

// 标注上限：UI 掩码连通域最多列 24 个，避免单页 annotations.json 爆掉。
constexpr std::size_t kMaxMaskRegions = 24;
constexpr int kFrameLabelX = 4;
constexpr int kFrameLabelY = 48;
constexpr int kFrameLabelWidth = 48;
constexpr int kFrameLabelHeight = 32;
constexpr std::size_t kMaxSourceIdLabel = 60;
// 系统行标注（颜色/画法见 docs/spec/manual_review_spec.md §1.3）：只用带 1 px 描边的
// 现有 review kind（system/crop 画矩形、staff_box 画线），不填充，避免盖住谱面。
constexpr char kSystemBandColor[] = "#1E88E5"; // band：蓝
constexpr char kSystemCoreColor[] = "#F28C28"; // core：橙
constexpr char kSystemRowColor[] = "#9E9E9E";  // rows[].lines：灰辅助线
constexpr int kRowLineThickness = 1;

std::string page_number(int index) {
    const int value = std::max(0, index) + 1;
    std::string text = std::to_string(value);
    while (text.size() < 3) {
        text.insert(text.begin(), '0');
    }
    return text;
}

std::vector<common::Rect> mask_regions_limited(const Mask& mask, std::size_t limit) {
    const int page_area = std::max(1, mask.width * mask.height);
    const int min_area = std::max(16, page_area / 20000);
    std::vector<common::Rect> regions = mask_regions(mask, min_area);
    if (regions.size() > limit) {
        regions.resize(limit);
    }
    return regions;
}

void add_frame_label(common::ReviewPage& review, const std::string& source_id,
                     const std::string& fallback) {
    common::ReviewItem item;
    item.kind = "row_label";
    item.bbox = common::Rect{kFrameLabelX, kFrameLabelY, kFrameLabelWidth, kFrameLabelHeight};
    item.color = "#FFFFFF";
    std::string label = source_id.empty() ? fallback : source_id;
    if (label.size() > kMaxSourceIdLabel) {
        label = label.substr(0, kMaxSourceIdLabel - 1) + "...";
    }
    item.label = label;
    review.items.push_back(std::move(item));
}

// systems.json 与 purified.png 同目录；只在做过系统行识别时写（显式 detect_systems=false 的
// 输出要与契约前逐字段一致）。写失败返回错误，由 CLI 决定是否中止。
common::Result<void> write_systems_json(const PurifiedSet& set, const std::filesystem::path& path) {
    return common::write_json_file(path, to_systems_json(set));
}

// 系统行标注叠在 content 之后、seam 之前：band/core 只描 1 px 边框，rows[].lines 各画
// 1 px 横线（不填充），既能与 review 图核对 band/core/rows，又不遮谱面。
void append_system_items(common::ReviewPage& review, const PurifiedPage& page) {
    for (const ScoreSystem& system : page.systems) {
        common::ReviewItem band;
        band.kind = "system";
        band.bbox = system.band;
        band.color = kSystemBandColor;
        band.label = "system " + std::to_string(system.index);
        review.items.push_back(std::move(band));
        common::ReviewItem core;
        core.kind = "crop";
        core.bbox = system.core;
        core.color = kSystemCoreColor;
        core.label = "core " + std::to_string(system.index);
        review.items.push_back(std::move(core));
        for (const RowLine& row : system.rows) {
            for (const float line : row.lines) {
                common::ReviewItem item;
                item.kind = "staff_box";
                item.bbox = common::Rect{system.band.x, static_cast<int>(std::lround(line)),
                                         system.band.width, kRowLineThickness};
                item.color = kSystemRowColor;
                review.items.push_back(std::move(item));
            }
        }
    }
}

// 逐页构建审核页（整批 dump 与窗口 dump_window 同口径）：images=true 必须有页图；
// images=false 允许 metadata-only（页图已释放，用 image_width 快照 + 元数据出 annotations）。
// 无页图且无尺寸快照的页返回 nullopt（跳过）；带接缝且出图时先写 stitch PNG。
common::Result<std::optional<common::ReviewPage>>
build_review_page(const PurifiedPage& page, std::size_t position, const PurifyReport& report,
                  const common::DumpOptions& options) {
    const bool has_pixels = !page.image.empty();
    if (!has_pixels && (page.image_width <= 0 || page.image_height <= 0)) {
        return std::optional<common::ReviewPage>{};
    }
    if (options.images && !has_pixels) {
        return common::make_error(common::ErrorCode::kImageInvalid,
                                  "purify dump: page " + std::to_string(position) +
                                      " has no image for PNG output");
    }
    const int page_width = has_pixels ? page.image.width : page.image_width;
    const int page_index = page.index >= 0 ? page.index : static_cast<int>(position);
    const std::string base = "page_" + page_number(page_index);
    if (options.images && !page.seams.empty()) {
        if (auto written = common::encode_png(page.image, options.dir / (base + ".stitch.png"));
            !written) {
            return written.error();
        }
    }
    common::ReviewPage review;
    review.file = base + ".purified.png";
    review.image = page.image;
    review.footer = "page=" + page_number(page_index) +
                    " layer=purify class=" + std::string(purify_class_name(report.cls)) +
                    " source=" + page.source_id + " in=" + std::to_string(report.input_frames) +
                    " dropped=" + std::to_string(report.dropped_frames);
    // 顺序：掩码填充 -> 接缝 -> 帧标签（与 manual_review_spec 绘制顺序一致）。
    for (const common::Rect& region : mask_regions_limited(page.mask, kMaxMaskRegions)) {
        common::ReviewItem item;
        item.kind = "mask";
        item.bbox = region;
        item.color = "#FF00FF";
        item.label = "ui_mask";
        review.items.push_back(std::move(item));
    }
    // 只有带 JSON 的 review 才叠系统行标注：纯图 dump 保持轻量、不产出多余 item。
    if (options.json) {
        append_system_items(review, page);
    }
    for (const int seam : page.seams) {
        common::ReviewItem item;
        item.kind = "seam";
        item.bbox = common::Rect{0, seam, page_width, 1};
        item.color = "#FFD400";
        item.label = "seam";
        review.items.push_back(std::move(item));
    }
    add_frame_label(review, page.source_id, base);
    return std::optional<common::ReviewPage>{std::move(review)};
}

common::Result<common::ReviewDoc> build_review_doc(std::span<const PurifiedPage> pages,
                                                   const PurifyReport& report,
                                                   const common::DumpOptions& options) {
    common::ReviewDoc doc;
    doc.layer = "purify";
    // dump 与 review 同口径：按净化页原生像素出图（不缩放）。
    for (std::size_t position = 0; position < pages.size(); ++position) {
        auto built = build_review_page(pages[position], position, report, options);
        if (!built) {
            return built.error();
        }
        if (built.value().has_value()) {
            doc.pages.push_back(std::move(*built.value()));
        }
    }
    return doc;
}

// 只要图不要 JSON：写未标注的 purified.png（不依赖 write_review）。
common::Result<void> write_raw_pngs(const common::ReviewDoc& doc,
                                    const std::filesystem::path& dir) {
    for (const common::ReviewPage& review : doc.pages) {
        if (auto written = common::encode_png(review.image, dir / review.file); !written) {
            return written;
        }
    }
    return {};
}

} // namespace

common::Result<void> dump_set(const PurifiedSet& set, const common::DumpOptions& options) {
    if (set.pages.empty() || options.dir.empty()) {
        return {};
    }
    auto built_doc = build_review_doc(set.pages, set.report, options);
    if (!built_doc) {
        return built_doc.error();
    }
    common::ReviewDoc& doc = built_doc.value();
    if (doc.pages.empty()) {
        return {};
    }
    // 行模式 assembly 诊断（只读；schema 见 docs/spec/purify_spec.md §7.2）。
    if (!set.report.stitch_assembly_json.empty() && options.json) {
        if (auto written = common::write_text_file(options.dir / "stitch_assembly.json",
                                                   set.report.stitch_assembly_json + "\n");
            !written) {
            return written;
        }
    }
    if (options.json) {
        if (has_systems(set)) {
            if (auto written = write_systems_json(set, options.dir / "systems.json"); !written) {
                return written;
            }
        }
        // images=false（--dump-level json/crops）只写 annotations.json，不渲染也不落 purified.png；
        // 与写盘共用 write_review 这一处发布点，JSON 字段/顺序不变。
        if (auto written = common::write_review_moving(
                doc, options.dir, common::ReviewWriteOptions{options.images, true});
            !written) {
            return written.error();
        }
        return {};
    }
    // 只要图不要 JSON：写未标注的 purified.png（不依赖 write_review）。
    if (options.images) {
        return write_raw_pngs(doc, options.dir);
    }
    return {};
}

common::Result<void> dump_window(std::span<const PurifiedPage> pages, const PurifyReport& report,
                                 const common::DumpOptions& options, bool append_annotations) {
    if (pages.empty() || options.dir.empty()) {
        return {};
    }
    auto built_doc = build_review_doc(pages, report, options);
    if (!built_doc) {
        return built_doc.error();
    }
    common::ReviewDoc& doc = built_doc.value();
    if (doc.pages.empty()) {
        return {};
    }
    // 窗口只写本窗页图/接缝图与 annotations（append_annotations 合并前窗）；report.json/
    // systems.json/stitch_assembly.json 由收尾的整批 metadata dump 写。
    if (options.json) {
        if (auto written = common::write_review_moving(
                doc, options.dir,
                common::ReviewWriteOptions{options.images, true, append_annotations});
            !written) {
            return written.error();
        }
        return {};
    }
    if (options.images) {
        return write_raw_pngs(doc, options.dir);
    }
    return {};
}

} // namespace aiaomr::purify::detail
