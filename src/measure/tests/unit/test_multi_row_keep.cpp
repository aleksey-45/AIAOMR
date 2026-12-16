// P0-13：多行 + keep_crop_sub_images=false（row.image 为空、仅 local_box/image）。
// 真实多行样本缺失，fixture 级：用现有 P/kletka 真实裁片构造两行等价 staff 行，验证
// rows[].local_box 现裁与 row.image 现成时结果逐字段一致；不合成页面样本。
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace fs = std::filesystem;
namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;

namespace {

struct CellFixture {
    skeleton::MeasureInput crop;
    bool ok{false};
};

CellFixture load_cell(const fs::path& unit_dir, int index) {
    CellFixture out;
    const auto json = common::parse_json_file(unit_dir / "dump" / "skeleton" / "skeleton.json");
    if (!json) {
        return out;
    }
    const common::Json& data = json.value();
    std::map<int, const common::Json*> systems;
    for (const auto& system : data.at("systems")) {
        systems[system.at("index").get<int>()] = &system;
    }
    for (const auto& item : data.at("measures")) {
        if (item.at("index").get<int>() != index) {
            continue;
        }
        skeleton::MeasureInput crop;
        crop.index = index;
        crop.deg = item.at("deg").get<float>();
        const auto box = item.at("box");
        crop.box = common::Rect{box[0].get<int>(), box[1].get<int>(),
                                box[2].get<int>() - box[0].get<int>(),
                                box[3].get<int>() - box[1].get<int>()};
        const auto system_it = systems.find(item.at("system").get<int>());
        if (system_it == systems.end()) {
            return out;
        }
        for (const auto& row : system_it->second->at("rows")) {
            if (row.at("kind").get<std::string>() != "staff") {
                continue;
            }
            for (const auto& line : row.at("lines")) {
                crop.staff_lines.push_back(line.get<float>() - static_cast<float>(crop.box.y));
            }
            break;
        }
        const auto image = common::decode_image(unit_dir / "dump" / "skeleton" /
                                                ("measure_" + std::to_string(index) + ".crop.png"));
        if (!image) {
            return out;
        }
        crop.image = image.value();
        out.crop = std::move(crop);
        out.ok = true;
        return out;
    }
    return out;
}

// 两行指向同一真实裁片区（fixture 级等价多行）；keep=false 时 row.image 为空。
skeleton::MeasureInput make_multi_row(const skeleton::MeasureInput& base, const common::Rect& local,
                                      int row_count, bool keep_images) {
    skeleton::MeasureInput multi;
    multi.index = base.index;
    multi.deg = base.deg;
    multi.image = base.image;
    multi.staff_lines = base.staff_lines;
    multi.staff_local_box = local;
    if (keep_images) {
        multi.staff_image = common::crop_region(base.image, local);
    }
    for (int row_index = 0; row_index < row_count; ++row_index) {
        skeleton::MeasureRow row;
        row.kind = skeleton::RowKind::kStaff;
        row.box =
            common::Rect{base.box.x + local.x, base.box.y + local.y, local.width, local.height};
        row.local_box = local;
        row.lines = base.staff_lines;
        if (keep_images) {
            row.image = common::crop_region(base.image, local);
        }
        multi.rows.push_back(std::move(row));
    }
    return multi;
}

} // namespace

TEST_CASE("multi-row keep=false: read_staff_symbols 按 local_box 现裁并合并，与 keep=true 一致",
          "[measure][staff][merge][fixture]") {
    const char* env = std::getenv("AIAOMR_STAFF_FIXTURE_DIR");
    if (env == nullptr || *env == '\0') {
        SUCCEED("set AIAOMR_STAFF_FIXTURE_DIR to build/tmp/staff_fixtures");
        return;
    }
    const fs::path unit_dir = fs::path(env) / "P" / "kletka";
    CellFixture cell = load_cell(unit_dir, 3);
    REQUIRE(cell.ok);
    const auto staff_png =
        common::decode_image(unit_dir / "dump" / "skeleton" / "measure_3.staff.png");
    REQUIRE(staff_png.ok());
    // 真实 staff 子图与谱线位（staff_local_box.y=0，行线相对 staff 图）。
    skeleton::MeasureInput base = cell.crop;
    base.image = staff_png.value();
    REQUIRE(base.staff_lines.size() >= 2);
    const common::Rect local{12, 0, base.image.width - 12, base.image.height};
    // 基线：同一 local_box 裁出的单行 staff 图。
    skeleton::MeasureInput baseline;
    baseline.index = base.index;
    baseline.deg = base.deg;
    baseline.image = common::crop_region(base.image, local);
    baseline.staff_lines = base.staff_lines;

    const skeleton::MeasureInput keep_false = make_multi_row(base, local, 2, false);
    const skeleton::MeasureInput keep_true = make_multi_row(base, local, 2, true);
    REQUIRE(keep_false.rows.size() == 2);
    REQUIRE(keep_false.rows[0].image.empty());
    REQUIRE_FALSE(keep_true.rows[0].image.empty());

    measure::StaffSymbolOptions options;
    const auto base_result = measure::read_staff_symbols(baseline, options);
    REQUIRE(base_result);
    const auto off_result = measure::read_staff_symbols(keep_false, options);
    REQUIRE(off_result);
    const auto on_result = measure::read_staff_symbols(keep_true, options);
    REQUIRE(on_result);

    // keep=false 与 keep=true 逐字段一致（to_json 不含 timings/counts）。
    CHECK(common::write_json_string(measure::to_json(off_result.value())) ==
          common::write_json_string(measure::to_json(on_result.value())));
    const measure::StaffSymbols& base_symbols = base_result.value();
    const measure::StaffSymbols& merged = off_result.value();
    REQUIRE_FALSE(base_symbols.noteheads.empty());
    REQUIRE(merged.noteheads.size() == base_symbols.noteheads.size() * 2);
    for (std::size_t i = 0; i < merged.noteheads.size(); ++i) {
        const measure::NoteHead& expected =
            base_symbols.noteheads[i % base_symbols.noteheads.size()];
        const measure::NoteHead& actual = merged.noteheads[i];
        CHECK(actual.box.x == expected.box.x + local.x);
        CHECK(actual.box.y == expected.box.y + local.y);
        CHECK(actual.cx == Catch::Approx(expected.cx + static_cast<float>(local.x)));
        CHECK(actual.cy == Catch::Approx(expected.cy + static_cast<float>(local.y)));
    }
}

TEST_CASE("multi-row keep=false: read_rests 按 local_box 现裁并合并，与 keep=true 一致",
          "[measure][rest][fixture]") {
    const char* env = std::getenv("AIAOMR_STAFF_FIXTURE_DIR");
    if (env == nullptr || *env == '\0') {
        SUCCEED("set AIAOMR_STAFF_FIXTURE_DIR to build/tmp/staff_fixtures");
        return;
    }
    CellFixture cell = load_cell(fs::path(env) / "P" / "kletka", 1);
    REQUIRE(cell.ok);
    skeleton::MeasureInput base = cell.crop;
    REQUIRE(base.staff_lines.size() >= 2);
    const common::Rect local{12, 0, base.image.width - 12, base.image.height};

    skeleton::MeasureInput baseline;
    baseline.index = base.index;
    baseline.deg = base.deg;
    baseline.image = common::crop_region(base.image, local);
    baseline.staff_lines = base.staff_lines;

    const skeleton::MeasureInput keep_false = make_multi_row(base, local, 2, false);
    const skeleton::MeasureInput keep_true = make_multi_row(base, local, 2, true);
    REQUIRE(keep_false.rows[0].image.empty());
    REQUIRE_FALSE(keep_true.rows[0].image.empty());

    measure::MeasureData tab;
    measure::RestOptions options;
    const auto base_result = measure::read_rests(baseline, tab, options, nullptr);
    REQUIRE(base_result);
    const auto off_result = measure::read_rests(keep_false, tab, options, nullptr);
    REQUIRE(off_result);
    const auto on_result = measure::read_rests(keep_true, tab, options, nullptr);
    REQUIRE(on_result);

    CHECK(common::write_json_string(measure::to_json(off_result.value())) ==
          common::write_json_string(measure::to_json(on_result.value())));
    const measure::RestData& base_rests = base_result.value();
    const measure::RestData& merged = off_result.value();
    REQUIRE_FALSE(base_rests.rests.empty());
    REQUIRE(merged.rests.size() == base_rests.rests.size() * 2);
    for (std::size_t i = 0; i < merged.rests.size(); ++i) {
        const measure::StaffRest& expected = base_rests.rests[i % base_rests.rests.size()];
        const measure::StaffRest& actual = merged.rests[i];
        CHECK(actual.box.x == expected.box.x + local.x);
        CHECK(actual.box.y == expected.box.y + local.y);
        CHECK(actual.kind == expected.kind);
    }
}

namespace {

// 小型合成掩膜只验证多小节条几何门（不是页面样本）：600x200 灰底 + 5 条谱线 + 一条
// 斜向细长条（每行墨宽远小于半图，绕开 find_components 的整行谱线擦除）。
common::Image make_multi_bar_image(int bar_x0, int bar_x1) {
    common::Image image;
    image.width = 600;
    image.height = 200;
    image.channels = 1;
    image.pixels.assign(600 * 200, 245);
    const auto plot = [&image](int x, int y) {
        if (x >= 0 && x < image.width && y >= 0 && y < image.height) {
            image.row(y)[x] = 30;
        }
    };
    for (int line = 0; line < 5; ++line) {
        const int y = 60 + line * 20;
        for (int x = 0; x < image.width; ++x) {
            plot(x, y);
        }
    }
    const int span = std::max(1, bar_x1 - bar_x0);
    for (int x = bar_x0; x <= bar_x1; ++x) {
        const int y = 88 + (x - bar_x0) * 6 / span;
        for (int dy = 0; dy < 3; ++dy) {
            plot(x, y + dy);
        }
    }
    return image;
}

skeleton::MeasureInput make_multi_bar_crop(int bar_x0, int bar_x1, bool with_content_box) {
    skeleton::MeasureInput crop;
    crop.index = 1;
    crop.deg = 20.0f;
    crop.image = make_multi_bar_image(bar_x0, bar_x1);
    crop.staff_lines = {60.0f, 80.0f, 100.0f, 120.0f, 140.0f};
    if (with_content_box) {
        crop.staff_local_box = common::Rect{0, 0, 300, 200};
    }
    return crop;
}

bool has_rest_evidence(const measure::RestData& data, const std::string& kind,
                       const std::string& label) {
    for (const measure::Evidence& evidence : data.evidence) {
        if (evidence.kind == kind && (label.empty() || evidence.label == label)) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("rest multi-bar: 多小节条门按 staff_local_box 内容宽，缺框不猜页宽",
          "[measure][rest][multirest]") {
    measure::MeasureData tab;
    const measure::RestOptions options;
    SECTION("内容框宽 300px：200px 条=10deg >= 0.5*15deg → multi_rest_bar") {
        // 旧门用整格 image.width=600px：0.5*600/20=15deg，10deg 会被漏成 size_gate。
        const auto read =
            measure::read_rests(make_multi_bar_crop(50, 249, true), tab, options, nullptr);
        REQUIRE(read);
        CHECK(read.value().rests.empty());
        CHECK(has_rest_evidence(read.value(), "multi_rest_bar", "multi_rest_bar"));
        CHECK_FALSE(has_rest_evidence(read.value(), "rest_shape_unknown", "size_gate"));
    }
    SECTION("同一内容框下 100px 条=5deg < 7.5deg → 不走多小节条门") {
        const auto read =
            measure::read_rests(make_multi_bar_crop(50, 149, true), tab, options, nullptr);
        REQUIRE(read);
        CHECK(read.value().rests.empty());
        CHECK_FALSE(has_rest_evidence(read.value(), "multi_rest_bar", ""));
        CHECK(has_rest_evidence(read.value(), "rest_shape_unknown", "size_gate"));
    }
    SECTION("缺内容框：不拿 600px 整格宽判多小节条，记 evidence 并走常规门控") {
        // 320px 条=16deg >= 旧整格门 15deg；缺框时必须跳过而不是按整格/页宽放行。
        const auto read =
            measure::read_rests(make_multi_bar_crop(50, 369, false), tab, options, nullptr);
        REQUIRE(read);
        CHECK(read.value().rests.empty());
        CHECK_FALSE(has_rest_evidence(read.value(), "multi_rest_bar", ""));
        CHECK(has_rest_evidence(read.value(), "rest_content_box_missing",
                                "multi_rest_bar_threshold_skipped"));
        CHECK(has_rest_evidence(read.value(), "rest_shape_unknown", "size_gate"));
    }
}
