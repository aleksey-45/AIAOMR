// V 内容页 full review：RowRelayoutReviewWriter（增量行重排）与整批
// write_review_window(allow_row_relayout=true, max_pages=0) 逐字节一致。
// 合成 5 页 V 源页：每页 2 个 system；行矩形高 26、页宽 100 → 页高上限 150 → 每张目标页 5 行：
// page_001 收行 1..5（源页 0/1/2），page_002 收行 6..10（源页 2/3/4）→ 目标页与行都跨窗口（K=1）；
// 另有签名字形、courtesy 拍号、seam（页级 items，夹行 band）、TAB 证据/休止与符号几何。
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "catch_amalgamated.hpp"
#include "image.hpp"
#include "io.hpp"
#include "review/review_index.hpp"
#include "review/review_internal.hpp"
#include "review/review_page.hpp"

namespace common = aiaomr::common;
namespace fs = std::filesystem;
namespace measure = aiaomr::measure;
namespace purify = aiaomr::purify;
namespace skeleton = aiaomr::skeleton;
namespace cli = aiaomr::cli;

using aiaomr::test_support::fill_rect;
using aiaomr::test_support::read_bytes;
using aiaomr::test_support::read_text;
using aiaomr::test_support::ScratchDir;
using aiaomr::test_support::white_image;
using aiaomr::test_support::write_text;

namespace {

constexpr int kPages = 5;
constexpr int kSystemsPerPage = 2;
constexpr int kSystemCount = kPages * kSystemsPerPage;
constexpr int kPageWidth = 100;
constexpr int kPageHeight = 90;

int band_y(int system) { // system 1 起
    return 4 + ((system - 1) % kSystemsPerPage) * 38;
}

std::string page_file(int dest_page, cli::ReviewStage stage) {
    return "page_" + std::string(dest_page < 10 ? "00" : "0") + std::to_string(dest_page) + "." +
           cli::review_stage_name(stage) + ".review.png";
}

struct RelayoutFixture {
    purify::PurifiedSet set;
    skeleton::SkeletonResult skeleton;
    measure::MeasureResult result;
    std::vector<measure::StaffSymbols> symbols;
    std::vector<measure::StaffRowSymbols> staff_rows;
};

RelayoutFixture make_v_fixture() {
    RelayoutFixture f;
    f.set.report.cls = purify::PurifyClass::kV;
    for (int page = 0; page < kPages; ++page) {
        purify::PurifiedPage purified;
        purified.index = page;
        purified.source_id = "page_" + std::to_string(page + 1) + ".png";
        purified.image = white_image(kPageWidth, kPageHeight);
        fill_rect(purified.image, common::Rect{0, 0, kPageWidth, kPageHeight}, 200);
        for (int local = 0; local < kSystemsPerPage; ++local) {
            const int system = page * kSystemsPerPage + local + 1;
            fill_rect(purified.image, common::Rect{0, band_y(system), kPageWidth, 26},
                      static_cast<std::uint8_t>(40 + system * 13));
            fill_rect(purified.image, common::Rect{12 + local * 20, band_y(system) + 6, 6, 6}, 20);
            purify::ScoreSystem score_system;
            score_system.index = system;
            score_system.page = page;
            purified.systems.push_back(score_system);
            purify::PurifiedSystem record;
            record.system = score_system;
            record.frame.image = white_image(kPageWidth, 26);
            record.frame.page_rect = common::Rect{0, band_y(system), kPageWidth, 26};
            f.set.systems.push_back(std::move(record));
        }
        purified.seams = {2, 45 + page, 80};
        f.set.pages.push_back(std::move(purified));
    }
    skeleton::ScoreMeta& meta = f.skeleton.meta;
    meta.string_count = 4;
    for (int system = 1; system <= kSystemCount; ++system) {
        const int page = (system - 1) / kSystemsPerPage;
        skeleton::SystemLayout layout;
        layout.index = system;
        layout.page = page;
        layout.band = common::Rect{0, band_y(system), kPageWidth, 20};
        layout.deg = 10.0f;
        meta.systems.push_back(layout);
        skeleton::SignatureGlyph glyph;
        glyph.measure = system;
        glyph.page = page + 1;
        glyph.system = system;
        glyph.row_index = 0;
        glyph.kind = skeleton::SignatureKind::kClef;
        glyph.clef = skeleton::Clef::kBass;
        glyph.box = common::Rect{2, band_y(system) + 2, 8, 11};
        glyph.confidence = 0.9;
        meta.signature_glyphs.push_back(glyph);

        skeleton::MeasureCrop crop;
        crop.index = system;
        crop.printed = system;
        crop.page = page;
        crop.system = system;
        crop.box = common::Rect{4, band_y(system) + 2, 40, 24};
        crop.tab_box = common::Rect{10, band_y(system) + 16, 30, 8};
        crop.staff_local_box = common::Rect{6, 4, 30, 12};
        crop.tab_local_box = common::Rect{6, 14, 30, 8};
        crop.deg = 10.0f;
        crop.staff_lines = {4, 8, 12, 16, 20};
        crop.tab_lines = {4, 8, 12, 16};
        skeleton::MeasureRow row;
        row.kind = skeleton::RowKind::kStaff;
        row.box = crop.box;
        row.local_box = common::Rect{0, 0, 40, 24};
        row.lines = {4, 8, 12, 16, 20};
        row.target = true;
        row.staff = 0;
        row.row_index = 0;
        row.track = "bass";
        crop.rows.push_back(row);
        crop.time_beats = 4;
        crop.time_beat_type = 4;
        f.skeleton.measures.push_back(std::move(crop));

        measure::StaffSymbols symbols;
        symbols.index = system;
        measure::NoteHead head;
        head.box = common::Rect{2, 2, 6, 4};
        head.ellipse_width_deg = 0.6f;
        head.ellipse_height_deg = 0.4f;
        head.ellipse_angle_deg = 10.0f;
        symbols.noteheads.push_back(head);
        measure::Stem stem;
        stem.box = common::Rect{1, 1, 2, 8};
        symbols.stems.push_back(stem);
        measure::FlagMark flag;
        flag.hook_index = 2;
        flag.box = common::Rect{2, 4, 4, 5};
        flag.centerline = {common::PointF{3, 5}, common::PointF{4, 7}};
        flag.ink = {common::PointF{3, 5}, common::PointF{4, 6}, common::PointF{5, 7}};
        symbols.flags.push_back(flag);
        if (system % 2 == 0) {
            measure::BeamMark beam;
            beam.quad = {common::PointF{1, 1}, common::PointF{6, 1}, common::PointF{6, 3},
                         common::PointF{1, 3}};
            symbols.beams.push_back(beam);
        } else {
            measure::ConnectorMark connector;
            connector.kind = "slur";
            connector.box = common::Rect{2, 2, 8, 4};
            connector.points = {common::PointF{2, 3}, common::PointF{5, 1}, common::PointF{8, 3}};
            symbols.connectors.push_back(connector);
            measure::StaffSlide slide;
            slide.box = common::Rect{3, 4, 4, 3};
            slide.points = {common::PointF{3, 5}, common::PointF{6, 6}};
            symbols.slides.push_back(slide);
        }
        measure::Accidental accidental;
        accidental.box = common::Rect{1, 4, 3, 5};
        symbols.accidentals.push_back(accidental);
        measure::DotMark dot;
        dot.box = common::Rect{8, 4, 2, 2};
        symbols.dots.push_back(dot);
        f.symbols.push_back(std::move(symbols));

        measure::MeasureCell cell;
        measure::MeasureData tab;
        tab.index = system;
        tab.time_beats = 4;
        tab.time_beat_type = 4;
        measure::Evidence digit;
        digit.kind = "tab_digit";
        digit.box = common::Rect{4, 2, 6, 6};
        digit.label = "A:3";
        digit.confidence = 0.9;
        tab.evidence.push_back(digit);
        tab.evidence.push_back(
            {"glyph_unreadable", common::Rect{2, 12, 6, 6}, 0.0, "abstain glyph_unreadable"});
        tab.evidence.push_back({"tab_scan_unavailable", common::Rect{2, 20, 6, 6}, 0.0, ""});
        tab.abstain = measure::Abstain{"tab_scan_unavailable"};
        cell.measure = std::move(tab);
        if (system % 3 == 0) {
            measure::RestData rests;
            rests.index = system;
            measure::StaffRest rest;
            rest.kind = measure::RestKind::kEighth;
            rest.box = common::Rect{8, 12, 4, 8};
            rest.confidence = 0.75;
            rest.line_index = 2;
            rests.rests.push_back(rest);
            rests.abstain = measure::Abstain{"rest_row_failed"};
            cell.rests = std::move(rests);
        }
        f.result.cells.push_back(std::move(cell));
    }
    skeleton::TimeSigEvent courtesy;
    courtesy.measure = 5;
    courtesy.page = 3;
    courtesy.system = 5;
    courtesy.row_index = 0;
    courtesy.box = common::Rect{82, band_y(5) + 2, 12, 10};
    courtesy.beats = 3;
    courtesy.beat_type = 4;
    courtesy.source = skeleton::TimeSigSource::kCourtesy;
    courtesy.confidence = 0.9;
    meta.time_sig_events.push_back(courtesy);
    return f;
}

// 第 5 页（page.index=4）无 system、无 crop/symbol/cell，但仍有 seam（页级 items）→
// 整批重排在 relayout_review_pages 计数不一致时回退源页；writer 必须在写盘前报错。
RelayoutFixture make_v_fixture_last_page_without_systems() {
    RelayoutFixture f = make_v_fixture();
    const auto keep = [](const auto& item) { return item.index <= 8; };
    f.skeleton.meta.systems.erase(
        std::remove_if(f.skeleton.meta.systems.begin(), f.skeleton.meta.systems.end(),
                       [](const skeleton::SystemLayout& layout) { return layout.index > 8; }),
        f.skeleton.meta.systems.end());
    f.skeleton.meta.signature_glyphs.erase(
        std::remove_if(f.skeleton.meta.signature_glyphs.begin(),
                       f.skeleton.meta.signature_glyphs.end(),
                       [](const skeleton::SignatureGlyph& glyph) { return glyph.system > 8; }),
        f.skeleton.meta.signature_glyphs.end());
    f.skeleton.measures.erase(
        std::remove_if(f.skeleton.measures.begin(), f.skeleton.measures.end(),
                       [](const skeleton::MeasureCrop& crop) { return crop.index > 8; }),
        f.skeleton.measures.end());
    f.symbols.erase(std::remove_if(f.symbols.begin(), f.symbols.end(), keep), f.symbols.end());
    f.result.cells.erase(
        std::remove_if(f.result.cells.begin(), f.result.cells.end(),
                       [](const measure::MeasureCell& cell) { return cell.index() > 8; }),
        f.result.cells.end());
    f.set.pages.back().systems.clear();
    f.set.systems.erase(std::remove_if(f.set.systems.begin(), f.set.systems.end(),
                                       [](const purify::PurifiedSystem& record) {
                                           return record.system.index > 8;
                                       }),
                        f.set.systems.end());
    return f;
}

cli::ReviewWindow make_window(const RelayoutFixture& f, int offset, int count) {
    const auto first = static_cast<std::size_t>(offset) * static_cast<std::size_t>(kSystemsPerPage);
    const auto crops = static_cast<std::size_t>(count) * kSystemsPerPage;
    cli::ReviewWindow window;
    window.pages = std::span<const purify::PurifiedPage>(f.set.pages)
                       .subspan(static_cast<std::size_t>(offset), static_cast<std::size_t>(count));
    window.report = &f.set.report;
    window.meta = &f.skeleton.meta;
    window.measures =
        std::span<const skeleton::MeasureCrop>(f.skeleton.measures).subspan(first, crops);
    window.cells = std::span<const measure::MeasureCell>(f.result.cells).subspan(first, crops);
    window.symbols = std::span<const measure::StaffSymbols>(f.symbols).subspan(first, crops);
    return window;
}

std::map<std::string, std::vector<std::uint8_t>> tree_bytes(const fs::path& root) {
    std::map<std::string, std::vector<std::uint8_t>> files;
    if (!fs::is_directory(root)) {
        return files;
    }
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        if (entry.is_regular_file()) {
            files[fs::relative(entry.path(), root).generic_string()] = read_bytes(entry.path());
        }
    }
    return files;
}

bool has_reason(const common::Json& items, const std::string& kind, const std::string& label,
                const std::string& reason) {
    for (const auto& item : items) {
        if (item.at("kind") == kind && item.at("label") == label) {
            return item.at("reason") == reason;
        }
    }
    return false;
}

} // namespace

TEST_CASE("V relayout writer: 逐窗口与整批重排字节一致（K=1/2/4，skeleton/staff/measure）",
          "[cli][review][relayout]") {
    ScratchDir root("cli_relayout_writer_synth");
    const RelayoutFixture fixture = make_v_fixture();
    CHECK(cli::review_pages_support_row_relayout(fixture.set));
    // T4 默认：系统页 page.image 为空，review 后续才 project_pages；系统页仍满足 writer 前置。
    RelayoutFixture t4 = make_v_fixture();
    for (purify::PurifiedPage& page : t4.set.pages) {
        page.image = common::Image{};
    }
    CHECK(cli::review_pages_support_row_relayout(t4.set));
    for (const cli::ReviewStage stage :
         {cli::ReviewStage::kSkeleton, cli::ReviewStage::kStaff, cli::ReviewStage::kMeasure}) {
        const std::string name = cli::review_stage_name(stage);
        INFO("stage " << name);
        const fs::path batch_dir = root / "batch" / name / "unit";
        cli::ReviewWindow all = make_window(fixture, 0, kPages);
        all.allow_row_relayout = true;
        const auto batch = cli::write_review_window(all, stage, batch_dir, 0, false);
        REQUIRE(batch.ok());
        REQUIRE(batch.value().pages == 2);
        const auto expected = tree_bytes(batch_dir);
        REQUIRE(expected.count("json/annotations." + name + ".review.json") == 1);
        REQUIRE(expected.count(page_file(1, stage)) == 1);
        REQUIRE(expected.count(page_file(2, stage)) == 1);
        for (const int k : {1, 2, 4}) {
            INFO("K=" << k);
            const fs::path dir = root / ("k" + std::to_string(k)) / name / "unit";
            cli::RowRelayoutReviewWriter writer(stage, dir);
            long long written = 0;
            for (int offset = 0; offset < kPages; offset += k) {
                const int count = std::min(k, kPages - offset);
                const auto appended =
                    writer.append_window(make_window(fixture, offset, count), offset);
                REQUIRE(appended.ok());
                written += appended.value().pages;
            }
            const auto finished = writer.finish();
            REQUIRE(finished.ok());
            written += finished.value().pages;
            CHECK(written == 2);
            CHECK(finished.value().pages == 1); // 最后一张目标页在 finish 写出
            const auto actual = tree_bytes(dir);
            REQUIRE(actual.size() == expected.size());
            for (const auto& [file, bytes] : expected) {
                INFO("file: " << file);
                const auto found = actual.find(file);
                REQUIRE(found != actual.end());
                CHECK(found->second == bytes);
            }
            CHECK_FALSE(fs::exists(dir / "annotations.json"));
        }
        if (stage != cli::ReviewStage::kStaff) {
            // 目标页 1 收源页 0/1/2 的 5 行（每行一个 measure 框），目标页 2 收行 6..10。
            const auto parsed = common::parse_json_file(batch_dir / "json" /
                                                        ("annotations." + name + ".review.json"));
            REQUIRE(parsed.ok());
            std::map<std::string, std::vector<std::string>> labels;
            for (const auto& item : parsed.value().at("items")) {
                if (item.at("kind").get<std::string>() == "measure") {
                    labels[item.at("image").get<std::string>()].push_back(
                        item.at("label").get<std::string>());
                }
            }
            CHECK(labels[page_file(1, stage)] ==
                  std::vector<std::string>{"M1", "M2", "M3", "M4", "M5"});
            CHECK(labels[page_file(2, stage)] ==
                  std::vector<std::string>{"M6", "M7", "M8", "M9", "M10"});
            const auto& items = parsed.value().at("items");
            if (stage == cli::ReviewStage::kMeasure) {
                CHECK(has_reason(items, "abstain", "abstain glyph_unreadable", "glyph_unreadable"));
                CHECK(has_reason(items, "failure", "failure tab_scan_unavailable",
                                 "tab_scan_unavailable"));
                CHECK(has_reason(items, "abstain", "abstain tab_scan_unavailable",
                                 "tab_scan_unavailable"));
                CHECK(has_reason(items, "abstain", "abstain rest_row_failed", "rest_row_failed"));
            }
        }
    }
}

TEST_CASE("V relayout writer: 前置条件不满足时报错且不写半成品", "[cli][review][relayout][error]") {
    ScratchDir root("cli_relayout_writer_errors");
    SECTION("page_offset 不从 0 连续覆盖 → 报错且失败态粘滞") {
        const RelayoutFixture f = make_v_fixture();
        cli::RowRelayoutReviewWriter writer(cli::ReviewStage::kMeasure, root / "offset" / "unit");
        const auto bad = writer.append_window(make_window(f, 1, 1), 1);
        REQUIRE_FALSE(bad.ok());
        CHECK(bad.error().code == common::ErrorCode::kToolError);
        CHECK_FALSE(writer.append_window(make_window(f, 0, 1), 0).ok());
        CHECK_FALSE(writer.finish().ok());
        CHECK_FALSE(fs::exists(root / "offset" / "unit" / "page_001.measure.review.png"));
    }
    SECTION("窗口页无图 → 报错") {
        RelayoutFixture f = make_v_fixture();
        f.set.pages[1].image = common::Image{};
        cli::RowRelayoutReviewWriter writer(cli::ReviewStage::kMeasure, root / "noimage" / "unit");
        const auto bad = writer.append_window(make_window(f, 0, 2), 0);
        REQUIRE_FALSE(bad.ok());
        CHECK_FALSE(fs::exists(root / "noimage" / "unit" / "page_001.measure.review.png"));
    }
    SECTION("源页有 items 但没有 system/行 → writer 报错；整批回退源页") {
        RelayoutFixture f = make_v_fixture_last_page_without_systems();
        cli::ReviewWindow window;
        window.pages = f.set.pages;
        window.report = &f.set.report;
        window.meta = &f.skeleton.meta;
        window.measures = f.skeleton.measures;
        window.cells = f.result.cells;
        window.symbols = f.symbols;
        cli::RowRelayoutReviewWriter writer(cli::ReviewStage::kMeasure, root / "norow" / "unit");
        CHECK_FALSE(cli::review_pages_support_row_relayout(f.set));
        CHECK(cli::review_pages_support_row_relayout(make_v_fixture().set));
        const auto bad = writer.append_window(window, 0);
        REQUIRE_FALSE(bad.ok());
        CHECK_FALSE(fs::exists(root / "norow" / "unit"));
        // 同样输入整批允许回退到源页（5 页）；CLI 预检要避开这条路径。
        window.allow_row_relayout = true;
        const auto batch = cli::write_review_window(window, cli::ReviewStage::kMeasure,
                                                    root / "norow_batch" / "unit", 0, false);
        REQUIRE(batch.ok());
        CHECK(batch.value().pages == kPages);
    }
    SECTION("未 finish 析构不写盘") {
        const RelayoutFixture f = make_v_fixture();
        const fs::path dir = root / "nofinish" / "unit";
        {
            cli::RowRelayoutReviewWriter writer(cli::ReviewStage::kMeasure, dir);
            const auto appended = writer.append_window(make_window(f, 0, 1), 0);
            REQUIRE(appended.ok());
            CHECK(appended.value().pages == 0); // 目标页未完成，尚未写出
        }
        CHECK_FALSE(fs::exists(dir));
    }
}

TEST_CASE("review window annotations: 非规范 target 回退 parse/append/dump、损坏 target 报错",
          "[cli][review][relayout][annotations]") {
    ScratchDir root("cli_review_annotations_fallback");
    const RelayoutFixture f = make_v_fixture();
    const fs::path relative = fs::path("json") / "annotations.measure.review.json";
    // 本窗 canonical items：先写到独立目录取回。
    const fs::path fresh_dir = root / "fresh" / "unit";
    REQUIRE(cli::write_review_window(make_window(f, 0, 1), cli::ReviewStage::kMeasure, fresh_dir, 0,
                                     false)
                .ok());
    const auto fresh = common::parse_json_file(fresh_dir / relative);
    REQUIRE(fresh.ok());
    // 非规范但合法的既有 target（compact JSON + 1 个旧 item）：append=true 必须回退
    // parse+append+dump，结果为旧 items + 本窗 items 的规范 dump(2)。
    const fs::path dir = root / "fallback" / "unit";
    fs::create_directories(dir / "json");
    const std::string old_text =
        "{\"items\":[{\"bbox\":[0,0,1,1],\"color\":\"#40A9FF\",\"image\":\"legacy.png\","
        "\"kind\":\"measure\",\"label\":\"old\",\"scale\":1.0}],\"layer\":\"measure\","
        "\"schema_version\":1,\"stage_dir\":\"unit\"}";
    REQUIRE(write_text(dir / relative, old_text));
    REQUIRE(cli::write_review_window(make_window(f, 0, 1), cli::ReviewStage::kMeasure, dir, 0, true)
                .ok());
    common::Json expected = common::Json::parse(old_text);
    for (const auto& item : fresh.value().at("items")) {
        expected["items"].push_back(item);
    }
    CHECK(read_text(dir / relative) == expected.dump(2) + "\n");
    CHECK_FALSE(fs::exists(dir / "annotations.json"));
    // 损坏 target：回退 parse 路径仍报 kToolError，不覆盖既有文件。
    const fs::path broken = root / "broken" / "unit";
    fs::create_directories(broken / "json");
    REQUIRE(write_text(broken / relative, "{not json"));
    const auto bad =
        cli::write_review_window(make_window(f, 0, 1), cli::ReviewStage::kMeasure, broken, 0, true);
    REQUIRE_FALSE(bad.ok());
    CHECK(bad.error().code == common::ErrorCode::kInputError);
    CHECK(read_text(broken / relative) == "{not json");
}

TEST_CASE("review hardening: flag 空 ink 走 centerline polyline 分支", "[cli][review][hardening]") {
    ScratchDir root("cli_review_flag_polyline_tmp");
    measure::FlagMark flag;
    flag.hook_index = 1;
    flag.box = common::Rect{8, 8, 16, 8};
    flag.centerline = {common::PointF{10, 10}, common::PointF{22, 10}};
    const common::ReviewItem item = aiaomr::cli::review_detail::flag_review_item(flag, 0, 0);
    CHECK_FALSE(item.points.has_value());
    REQUIRE(item.polyline.has_value());
    CHECK(item.bbox.x == 10);
    CHECK(item.bbox.y == 10);
    CHECK(item.bbox.width == 12);
    CHECK(item.bbox.height == 1);
    skeleton::MeasureCrop crop;
    crop.index = 1;
    crop.deg = 10.0f;
    skeleton::MeasureCropImages images;
    images.staff_image = white_image(40, 32);
    fill_rect(images.staff_image, common::Rect{10, 9, 12, 3}, 20);
    measure::StaffSymbols symbols;
    symbols.flags.push_back(flag);
    const fs::path path = root / "flag" / "measure_1.staff.review.png";
    REQUIRE(aiaomr::cli::write_single_measure_review(crop, images, symbols, path).ok());
    const auto decoded = common::decode_image(path);
    REQUIRE(decoded.ok());
    CHECK(decoded.value().pixel(12, 10)[0] > 40);
}
