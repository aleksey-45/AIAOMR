#include "review_page.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "review_index.hpp"
#include "review_internal.hpp"

namespace aiaomr::cli {

namespace {

namespace fs = std::filesystem;

// 本文件只做编排与落盘；item 构造 / 行重排 / purified 页构建都在
// review_detail（review_items.cpp、review_relayout.cpp、review_page_build.cpp）。
using review_detail::beam_review_confidence;
using review_detail::beam_review_item;
using review_detail::build_source_pages;
using review_detail::compose_review_pages;
using review_detail::connector_review_item;
using review_detail::count_staff_rows;
using review_detail::flag_review_confidence;
using review_detail::flag_review_item;
using review_detail::head_review_item;
using review_detail::offset_rect;
using review_detail::plan_review_rows;
using review_detail::relayout_review_pages;
using review_detail::review_needs_row_relayout;
using review_detail::ReviewRow;
using review_detail::staff_slide_review_item;

// 读整文件文本；失败返回 nullopt（调用方走 JSON parse 路径给出既有错误）。
std::optional<std::string> read_whole_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// 规范 annotations 文本（common::write_review 的 dump(2)+"\n"）的 items 数组区间。
// 只接受键序/缩进规范的文本（以 {"items": 开头、items 后紧跟 "layer" 且以 "}\n" 结尾）；
// 其它合法但非规范的 JSON 返回 nullopt，由调用方退回 parse+append+dump 旧路径。
struct ItemsRegion {
    std::size_t open{0};  // '[' 下标
    std::size_t close{0}; // 匹配 ']' 下标
};

std::optional<ItemsRegion> find_items_region(const std::string& text) {
    static constexpr const char* kPrefix = "{\n  \"items\": ";
    const std::size_t prefix_size = std::char_traits<char>::length(kPrefix);
    if (text.compare(0, prefix_size, kPrefix) != 0 || text.size() <= prefix_size ||
        text[prefix_size] != '[') {
        return std::nullopt;
    }
    const std::size_t open = prefix_size;
    int depth = 0;
    bool in_string = false;
    bool escaped = false;
    for (std::size_t index = open; index < text.size(); ++index) {
        const char ch = text[index];
        if (in_string) {
            if (escaped) {
                escaped = false;
            } else if (ch == '\\') {
                escaped = true;
            } else if (ch == '"') {
                in_string = false;
            }
            continue;
        }
        if (ch == '"') {
            in_string = true;
        } else if (ch == '[' || ch == '{') {
            ++depth;
        } else if (ch == ']' || ch == '}') {
            --depth;
            if (depth == 0) {
                if (ch != ']' || text.compare(index + 1, 14, ",\n  \"layer\": \"") != 0) {
                    return std::nullopt;
                }
                if (text.size() < 2 || text[text.size() - 2] != '}' || text.back() != '\n') {
                    return std::nullopt;
                }
                return ItemsRegion{open, index};
            }
        }
    }
    return std::nullopt;
}

// 文本拼接：target 的 items + fresh 的 items；与 parse(target)+追加(fresh items)+dump(2)+"\n"
// 逐字节相同（两边都是规范文本时）。任一侧不是规范布局返回 nullopt。
std::optional<std::string> splice_annotations_text(const std::string& target,
                                                   const std::string& fresh) {
    const auto target_region = find_items_region(target);
    const auto fresh_region = find_items_region(fresh);
    if (!target_region || !fresh_region) {
        return std::nullopt;
    }
    const std::string target_items =
        target.substr(target_region->open + 1, target_region->close - target_region->open - 1);
    const std::string fresh_items =
        fresh.substr(fresh_region->open + 1, fresh_region->close - fresh_region->open - 1);
    const auto canonical_items = [](const std::string& items) {
        if (items.empty()) {
            return true;
        }
        return items.size() > 4 && items.rfind("\n    {", 0) == 0 &&
               items.compare(items.size() - 3, 3, "\n  ") == 0;
    };
    if (!canonical_items(target_items) || !canonical_items(fresh_items)) {
        return std::nullopt;
    }
    if (fresh_items.empty()) {
        return target;
    }
    std::string merged;
    merged.reserve(target.size() + fresh_items.size());
    merged.append(target, 0, target_region->open + 1);
    if (!target_items.empty()) {
        merged.append(target_items, 0, target_items.size() - 3);
        merged.push_back(',');
        merged.append(fresh_items, 0, fresh_items.size() - 3);
        merged.append("\n  ");
    } else {
        merged.append(fresh_items, 0, fresh_items.size() - 3);
        merged.append("\n  ");
    }
    merged.append(target, target_region->close, std::string::npos);
    return merged;
}

} // namespace

namespace review_detail {

std::optional<double> beam_review_confidence(const measure::BeamMark& beam,
                                             std::span<const measure::Stem> stems) {
    std::optional<double> confidence;
    for (const int index : beam.stems) {
        if (index < 0 || static_cast<std::size_t>(index) >= stems.size()) {
            continue;
        }
        const double value = stems[static_cast<std::size_t>(index)].confidence;
        confidence = confidence.has_value() ? std::min(*confidence, value) : value;
    }
    return confidence;
}

std::optional<double> flag_review_confidence(const measure::FlagMark& flag,
                                             std::span<const measure::Stem> stems) {
    if (flag.stem_index < 0 || static_cast<std::size_t>(flag.stem_index) >= stems.size()) {
        return std::nullopt;
    }
    return stems[static_cast<std::size_t>(flag.stem_index)].confidence;
}

// 本窗口的 annotations.json → json/annotations.<stage>.review.json：
// append=false 覆盖 target（旧行为：删旧文件再改名）；true 读已有 target、把本窗口 items 追加
// 到尾部后按原键序写回（保留 header/既有 items 顺序）。unit 根只放图和 md；JSON 统一进 json/。
common::Result<void> publish_review_annotations(const fs::path& dir, const char* stage_name,
                                                bool append) {
    const fs::path annotations = dir / "annotations.json";
    std::error_code ec;
    if (!fs::is_regular_file(annotations, ec)) {
        return {};
    }
    const fs::path json_dir = dir / "json";
    ec.clear();
    fs::create_directories(json_dir, ec);
    if (ec) {
        return common::make_error(common::ErrorCode::kToolError,
                                  "cannot create review json dir: " + json_dir.string());
    }
    const fs::path target = json_dir / (std::string("annotations.") + stage_name + ".review.json");
    ec.clear();
    if (append && fs::is_regular_file(target, ec)) {
        // 快速路径：target 与本窗 annotations.json 都是 write_review 的规范文本 → 只拼接 items
        // 文本（不解析/重排既有 JSON）；结构不符（外部/损坏/非规范）退回下面 parse 路径，
        // 保持既有错误语义与字节。
        const auto target_text = read_whole_file(target);
        const auto fresh_text = read_whole_file(annotations);
        if (target_text && fresh_text) {
            if (auto merged_text = splice_annotations_text(*target_text, *fresh_text)) {
                if (auto written = common::write_text_file(target, *merged_text); !written) {
                    return written.error();
                }
                ec.clear();
                fs::remove(annotations, ec);
                if (ec) {
                    return common::make_error(common::ErrorCode::kToolError,
                                              "cannot remove review annotations.json: " +
                                                  ec.message());
                }
                return {};
            }
        }
        auto previous = common::parse_json_file(target);
        if (!previous) {
            return previous.error();
        }
        auto current = common::parse_json_file(annotations);
        if (!current) {
            return current.error();
        }
        common::Json& merged = previous.value();
        const common::Json& fresh = current.value();
        if (!merged.is_object() || !merged.contains("items") || !merged["items"].is_array() ||
            !fresh.is_object() || !fresh.contains("items") || !fresh["items"].is_array()) {
            return common::make_error(common::ErrorCode::kToolError,
                                      "cannot append review annotations: malformed " +
                                          target.string());
        }
        for (const common::Json& item : fresh["items"]) {
            merged["items"].push_back(item);
        }
        // nlohmann 对象键序固定；合并后写出与整批一次性 dump(2) 逐字节相同。
        const std::string merged_text = merged.dump(2) + "\n";
        if (auto written = common::write_text_file(target, merged_text); !written) {
            return written.error();
        }
        ec.clear();
        fs::remove(annotations, ec);
        if (ec) {
            return common::make_error(common::ErrorCode::kToolError,
                                      "cannot remove review annotations.json: " + ec.message());
        }
        return {};
    }
    ec.clear();
    fs::remove(target, ec);
    ec.clear();
    fs::rename(annotations, target, ec);
    if (ec) {
        return common::make_error(common::ErrorCode::kToolError,
                                  "cannot move review annotations.json: " + ec.message());
    }
    return {};
}

} // namespace review_detail

common::Result<common::ReviewRenderStats> write_single_measure_review(
    const skeleton::MeasureCrop& crop, const skeleton::MeasureCropImages& images,
    const measure::StaffSymbols& symbols, const std::filesystem::path& path) {
    common::ReviewDoc doc;
    doc.layer = review_stage_layer(ReviewStage::kStaff);
    common::ReviewPage page;
    page.file = path.filename().string();
    // 符号恒属目标 staff 行子图帧（原点 = staff_local_box）：底图用 staff_image 时偏移为 0，
    // 底图用整格 crop image（多行，或 keep=false 没有 staff_image）时按 staff_frame_offset 平移。
    const bool multi_row = count_staff_rows(crop) > 1;
    int dx = 0;
    int dy = 0;
    if (!multi_row && !images.staff_image.empty()) {
        page.image = images.staff_image;
    } else {
        page.image = images.image;
        // 回归：此前多行分支按「符号已是整格坐标」用 0,0，双谱表 --measure-index 整体偏移
        // staff_local_box 原点。
        const skeleton::StaffFrame frame = skeleton::staff_frame_offset(crop);
        dx = frame.x;
        dy = frame.y;
    }
    if (page.image.empty()) {
        return common::ReviewRenderStats{};
    }
    page.draw_legend = false;
    page.footer.clear();
    const common::Rect frame{dx, dy, 0, 0};
    for (const measure::NoteHead& head : symbols.noteheads) {
        page.items.push_back(head_review_item(head, crop.deg, dx, dy));
    }
    for (const measure::Stem& stem : symbols.stems) {
        page.items.push_back(common::ReviewItem{"staff_line", offset_rect(stem.box, frame),
                                                "#FF00FF", "", std::nullopt, std::nullopt});
    }
    for (const measure::BeamMark& beam : symbols.beams) {
        page.items.push_back(
            beam_review_item(beam, dx, dy, beam_review_confidence(beam, symbols.stems)));
    }
    for (const measure::FlagMark& flag : symbols.flags) {
        page.items.push_back(
            flag_review_item(flag, dx, dy, flag_review_confidence(flag, symbols.stems)));
    }
    for (const measure::Accidental& accidental : symbols.accidentals) {
        page.items.push_back(
            common::ReviewItem{"glyph", offset_rect(accidental.box, frame), "#00FF00", "",
                               static_cast<double>(accidental.confidence), std::nullopt});
    }
    for (const measure::DotMark& dot : symbols.dots) {
        page.items.push_back(common::ReviewItem{"glyph", offset_rect(dot.box, frame), "#00FF00", "",
                                                static_cast<double>(dot.confidence), std::nullopt});
    }
    for (const measure::ConnectorMark& connector : symbols.connectors) {
        page.items.push_back(connector_review_item(connector, dx, dy));
    }
    for (const measure::StaffSlide& slide : symbols.slides) {
        page.items.push_back(staff_slide_review_item(slide, dx, dy));
    }
    doc.pages.push_back(std::move(page));
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) {
        return common::make_error(common::ErrorCode::kToolError,
                                  "cannot create single measure review dir: " +
                                      path.parent_path().string());
    }
    // 单小节图只写 PNG（annotations 由页级 review 统一写进 json/），不产生平铺 annotations.json。
    auto written = common::write_review_moving(doc, path.parent_path(),
                                               common::ReviewWriteOptions{true, false});
    if (!written) {
        return written.error();
    }
    return written.take();
}

common::Result<common::ReviewRenderStats>
write_review_window(const ReviewWindow& window, ReviewStage stage, const fs::path& dir,
                    std::size_t max_pages, bool append_annotations) {
    const char* stage_name = review_stage_name(stage);
    common::ReviewDoc doc;
    doc.layer = review_stage_layer(stage);
    auto [source_pages, source_ready] = build_source_pages(
        window.pages, window.meta, window.measures, window.cells, window.symbols, window.staff_rows,
        stage, stage_name, max_pages,
        window.allow_row_relayout ? std::span<purify::PurifiedPage>{} : window.mutable_pages);

    // V 的 purified 页是逐行截图拼出来的长条：review 一律按行拆开重新分页
    // （页高上限 = 本页行宽 × kReviewPageHeightRatio），否则整首曲子会变成一张超长卷轴；
    // P/S 保持“一 purified 页一张图”。行序本来就不对时，同样走这条路按 skeleton 顺序重排。
    // 只在整批（allow_row_relayout && pages 为全部页）且非 minimal（max_pages==0）时启用。
    const bool v_content_pages =
        window.report != nullptr && window.report->cls == purify::PurifyClass::kV;
    if (window.allow_row_relayout && max_pages == 0 && window.meta != nullptr &&
        (v_content_pages || review_needs_row_relayout(*window.meta))) {
        std::vector<ReviewRow> rows;
        if (plan_review_rows(window.pages, *window.meta, window.measures, &rows)) {
            const int page_count = rows.back().dest_page + 1;
            std::vector<common::Image> images =
                compose_review_pages(window.pages, rows, page_count);
            if (!images.empty()) {
                doc.pages =
                    relayout_review_pages(source_pages, rows, std::move(images), stage_name);
            }
        }
        if (doc.pages.empty()) {
            std::fprintf(stderr, "aiaomr: review: row relayout skipped; source pages used\n");
        }
    }
    if (doc.pages.empty()) {
        for (std::size_t page_index = 0; page_index < source_pages.size(); ++page_index) {
            if (source_ready[page_index]) {
                doc.pages.push_back(std::move(source_pages[page_index].page));
            }
        }
    }
    if (doc.pages.empty()) {
        return common::ReviewRenderStats{};
    }
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) {
        return common::make_error(common::ErrorCode::kToolError,
                                  "cannot create review dir: " + dir.string());
    }
    auto result = common::write_review_moving(doc, dir);
    if (!result) {
        return result.error();
    }
    if (auto published =
            review_detail::publish_review_annotations(dir, stage_name, append_annotations);
        !published) {
        return published.error();
    }
    return result.take();
}

common::Result<common::ReviewRenderStats>
write_page_review(const purify::PurifiedSet& purified, const skeleton::SkeletonResult* skeleton,
                  const measure::MeasureResult* measure_result,
                  const std::vector<measure::StaffSymbols>* symbols,
                  const std::vector<measure::StaffRowSymbols>* staff_rows, ReviewStage stage,
                  const fs::path& dir, std::size_t max_pages) {
    ReviewWindow window;
    window.pages = purified.pages;
    window.report = &purified.report;
    if (skeleton != nullptr) {
        window.meta = &skeleton->meta;
        window.measures = skeleton->measures;
    }
    if (measure_result != nullptr) {
        window.cells = measure_result->cells;
    }
    if (symbols != nullptr) {
        window.symbols = *symbols;
    }
    if (staff_rows != nullptr) {
        window.staff_rows = *staff_rows;
    }
    window.allow_row_relayout = true;
    return write_review_window(window, stage, dir, max_pages, false);
}

bool review_pages_support_row_relayout(const purify::PurifiedSet& set) {
    if (set.pages.empty()) {
        return false;
    }
    for (std::size_t page_index = 0; page_index < set.pages.size(); ++page_index) {
        const purify::PurifiedPage& page = set.pages[page_index];
        if (page.systems.empty()) {
            return false;
        }
        bool any = false;
        for (const purify::PurifiedSystem& system : set.systems) {
            if (system.system.page != static_cast<int>(page_index)) {
                continue;
            }
            any = true;
            if (system.frame.image.empty()) {
                return false;
            }
        }
        if (!any) {
            return false;
        }
    }
    return true;
}

} // namespace aiaomr::cli
