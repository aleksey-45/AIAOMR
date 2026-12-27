#include "review_page.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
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
using review_detail::beam_review_item;
using review_detail::build_source_pages;
using review_detail::compose_review_pages;
using review_detail::connector_review_item;
using review_detail::count_staff_rows;
using review_detail::flag_review_item;
using review_detail::head_review_item;
using review_detail::offset_rect;
using review_detail::plan_review_rows;
using review_detail::relayout_review_pages;
using review_detail::review_needs_row_relayout;
using review_detail::ReviewRow;
using review_detail::staff_slide_review_item;

} // namespace

namespace review_detail {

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
        if (auto written = common::write_text_file(target, merged.dump(2) + "\n"); !written) {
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
        page.items.push_back(beam_review_item(beam, dx, dy));
    }
    for (const measure::FlagMark& flag : symbols.flags) {
        page.items.push_back(flag_review_item(flag, dx, dy));
    }
    for (const measure::Accidental& accidental : symbols.accidentals) {
        page.items.push_back(common::ReviewItem{"glyph", offset_rect(accidental.box, frame),
                                                "#00FF00", "", std::nullopt, std::nullopt});
    }
    for (const measure::DotMark& dot : symbols.dots) {
        page.items.push_back(common::ReviewItem{"glyph", offset_rect(dot.box, frame), "#00FF00", "",
                                                std::nullopt, std::nullopt});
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
    auto written =
        common::write_review(doc, path.parent_path(), common::ReviewWriteOptions{true, false});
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
    auto [source_pages, source_ready] =
        build_source_pages(window.pages, window.report, window.meta, window.measures, window.cells,
                           window.symbols, window.staff_rows, stage, stage_name, max_pages);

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
    auto result = common::write_review(doc, dir);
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

} // namespace aiaomr::cli
