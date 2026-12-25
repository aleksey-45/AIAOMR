// 粗筛补漏回归（C3 staff_gallery contrast_p10 / jpeg_q50）：大裁片粗响应里非符头峰多，旧实现
// 每模板只保留粗响应前 64 个峰，真符头峰被挤掉后不进复核 → 漏符头（bar23 的 ♯ 关联也随之丢，
// 因为字形预检到了但没头可关联）。fixture 是 CLI --dump 产出的 staff 行裁片（来自
// assessment/P/bass/staff_gallery，经 C3 光度扰动）：bar76 jpeg_q50 与 bar23 contrast_p10。
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <utility>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;

namespace {

std::filesystem::path fixture_dir() {
    return std::filesystem::path(__FILE__).parent_path().parent_path() / "fixtures";
}

// staff 行裁片的 MeasureInput：staff_lines 取相对裁片 y（与 skeleton 投影给 measure 的
// staff 帧一致；裁片为 CLI --dump 写出的 measure_<n>.staff.png）。
skeleton::MeasureInput load_crop(const char* name, int index, float deg, std::vector<float> lines) {
    auto decoded = common::decode_image(fixture_dir() / name);
    REQUIRE(decoded.ok());
    skeleton::MeasureInput crop;
    crop.index = index;
    crop.deg = deg;
    crop.image = decoded.take();
    crop.staff_lines = std::move(lines);
    return crop;
}

bool has_head_near(const measure::StaffSymbols& symbols, double cx, double cy, double tolerance) {
    for (const measure::NoteHead& head : symbols.noteheads) {
        if (std::hypot(head.cx - cx, head.cy - cy) <= tolerance) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("head scan: 粗筛 top-64 截断掉的符头由 overflow 补漏（jpeg_q50 bar76）",
          "[measure][staff][head][overflow]") {
    // jpeg_q50 bar76：旧实现只检出 13/16（缺下声部 pitch45/48/45 三个头）；补漏后 16/16。
    const skeleton::MeasureInput crop = load_crop("staff_gallery_bar76_jpeg_q50.staff.png", 76,
                                                  29.5f, {146.0f, 175.0f, 204.0f, 234.0f, 263.0f});
    const auto read = measure::read_staff_symbols(crop, measure::StaffSymbolOptions{});
    REQUIRE(read);
    const measure::StaffSymbols& symbols = read.value();
    REQUIRE(symbols.noteheads.size() == 16);
    CHECK(has_head_near(symbols, 390.5, 249.0, 2.0));
    CHECK(has_head_near(symbols, 598.0, 219.5, 2.0));
    CHECK(has_head_near(symbols, 701.5, 249.0, 2.0));
    for (const measure::NoteHead& head : symbols.noteheads) {
        CHECK(head.fill == measure::NoteHeadFill::kFilled);
    }
}

TEST_CASE("head scan: 粗筛补漏恢复 contrast_p10 bar23 的符头与 ♯ 关联",
          "[measure][staff][head][overflow]") {
    // contrast_p10 bar23：旧实现只检出 25/32 头、0 个临时记号；补漏后 32/32，且 pitch70 头
    // 回来使预检 ♯（box 798,1,31,83）重新关联到该头。缺头是根因，不是 ♯ 模板漏检。
    const skeleton::MeasureInput crop = load_crop("staff_gallery_bar23_contrast_p10.staff.png", 23,
                                                  29.5f, {146.0f, 175.0f, 205.0f, 234.0f, 264.0f});
    const auto read = measure::read_staff_symbols(crop, measure::StaffSymbolOptions{});
    REQUIRE(read);
    const measure::StaffSymbols& symbols = read.value();
    REQUIRE(symbols.noteheads.size() == 32);
    CHECK(has_head_near(symbols, 850.5, 42.5, 2.0));
    CHECK(has_head_near(symbols, 1733.5, 42.5, 2.0));
    CHECK(has_head_near(symbols, 2617.5, 42.5, 2.0));
    CHECK(has_head_near(symbols, 3500.5, 42.5, 2.0));
    REQUIRE(symbols.accidentals.size() == 1);
    const measure::Accidental& accidental = symbols.accidentals.front();
    CHECK(accidental.kind == measure::AccidentalKind::kSharp);
    REQUIRE(accidental.notehead_index >= 0);
    REQUIRE(static_cast<std::size_t>(accidental.notehead_index) < symbols.noteheads.size());
    const measure::NoteHead& modified =
        symbols.noteheads[static_cast<std::size_t>(accidental.notehead_index)];
    CHECK(std::abs(modified.cx - 850.5f) <= 2.0f);
    CHECK(std::abs(modified.cy - 42.5f) <= 2.0f);
}
