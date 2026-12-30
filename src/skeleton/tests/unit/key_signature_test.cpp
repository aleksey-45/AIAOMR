// T21：调号字形分类（T01 sharp/flat/natural 原型 + T02 binary F1 + 谱线 mask）、
// header 链拒绝正文符干、♮ 换调取消/已知 fifths=0、混合/未确认 → unknown、mid-measure 证据。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/glyph_match/clef_acc_match.hpp"
#include "aiaomr/common/glyph_match/glyph_match.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../../internal/header.hpp"
#include "../../internal/image.hpp"
#include "../../internal/system_detect.hpp"
#include "../support.hpp"

namespace common = aiaomr::common;
namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;

namespace {

constexpr int kPageWidth = 500;
constexpr int kPageHeight = 360;
constexpr double kCut = 128.0;
constexpr uint8_t kInk = 0;

std::vector<float> bass_lines() {
    return {200.0f, 219.0f, 238.0f, 257.0f, 276.0f}; // deg 19
}

void draw_staff(detail::Gray& gray, const std::vector<float>& lines) {
    for (const float line : lines) {
        const int y = static_cast<int>(std::lround(line));
        for (int x = 60; x < 460; ++x) {
            aiaomr::skeleton::test_support::plot(gray, x, y, kInk);
        }
    }
}

void draw_soft(detail::Gray& gray, const common::glyph_match::SoftTemplate& tmpl, int x0, int y0,
               int width, int height) {
    const common::glyph_match::SoftTemplate scaled =
        common::glyph_match::resample_soft_template(tmpl, width, height);
    for (int row = 0; row < scaled.height; ++row) {
        for (int column = 0; column < scaled.width; ++column) {
            if (scaled.at(column, row) >= 0.5f) {
                aiaomr::skeleton::test_support::plot(gray, x0 + column, y0 + row, kInk);
            }
        }
    }
}

void draw_binary(detail::Gray& gray, const common::glyph_match::BinaryTemplate& tmpl, int x0,
                 int y0, int width, int height) {
    const common::glyph_match::BinaryTemplate scaled =
        common::glyph_match::resample_binary_template(tmpl, width, height);
    for (int row = 0; row < scaled.height; ++row) {
        for (int column = 0; column < scaled.width; ++column) {
            if (scaled.at(column, row) != 0) {
                aiaomr::skeleton::test_support::plot(gray, x0 + column, y0 + row, kInk);
            }
        }
    }
}

// 与 treble_clef_test 同源：T01 fClef 原型自带宽高比与 F 圆点对。
void draw_bass(detail::Gray& gray, int x0) {
    const std::vector<float> lines = bass_lines();
    const double deg = 19.0;
    const int width = static_cast<int>(std::lround(2.776 * deg));
    const int height = static_cast<int>(std::lround(3.471 * deg));
    const double mid = (lines.front() + lines.back()) / 2.0;
    const int y0 = static_cast<int>(std::lround(mid - height / 2.0));
    draw_soft(gray, common::glyph_match::clef_acc_soft_prototypes()[2], x0, y0, width, height);
}

enum class KeyDraw { kFlat, kNatural, kSharp };

struct DrawnKey {
    int x0{0};
    int x1{0};
};

// 用 T01 原型画调号字形：flat 0.865×2.484 / natural 0.668×2.871 / sharp 0.984×2.772 deg，
// 纵向按真实页标准调号 bbox 中心位置（CP5-C 实测）：bass ♯中心=音位[1.0,2.5,...]、
// ♭中心=音位−0.52（首位 2.48、次位 0.98）、♮中心=被取消音位（♭ 取消串首位 3.0、次位 1.5）。
DrawnKey draw_key(detail::Gray& gray, KeyDraw kind, int x0, int ordinal) {
    const std::vector<float> lines = bass_lines();
    const double deg = 19.0;
    static const double kFlatSlots[7] = {2.48, 0.98, 2.98, 1.48, 3.48, 1.98, 0.48};
    static const double kSharpSlots[7] = {1.0, 2.5, 0.5, 2.0, 3.5, 1.5, 3.0};
    static const double kNaturalSlots[7] = {3.0, 1.5, 3.5, 2.0, 4.0, 2.5, 1.0};
    const double slot = kind == KeyDraw::kFlat    ? kFlatSlots[ordinal]
                        : kind == KeyDraw::kSharp ? kSharpSlots[ordinal]
                                                  : kNaturalSlots[ordinal];
    struct Dims {
        const common::glyph_match::BinaryTemplate* tmpl;
        double width_deg;
        double height_deg;
    };
    const auto& bank = common::glyph_match::clef_acc_binary_prototypes();
    Dims dims{};
    if (kind == KeyDraw::kFlat) {
        dims = {&bank[5], 0.865, 2.484};
    } else if (kind == KeyDraw::kNatural) {
        dims = {&bank[7], 0.668, 2.871};
    } else {
        dims = {&bank[4], 0.984, 2.772};
    }
    const int width = static_cast<int>(std::lround(dims.width_deg * deg));
    const int height = static_cast<int>(std::lround(dims.height_deg * deg));
    const int y0 = static_cast<int>(std::lround(lines.front() + slot * deg - height / 2.0));
    draw_binary(gray, *dims.tmpl, x0, y0, width, height);
    return DrawnKey{x0, x0 + width};
}

detail::SystemCore make_core() {
    detail::SystemCore core;
    core.deg = 19.0f;
    core.staff_lines = bass_lines();
    skeleton::SystemRow row;
    row.kind = common::RowKind::kStaff;
    row.lines = bass_lines();
    core.rows.push_back(std::move(row));
    return core;
}

bool has_warning(const detail::SystemHeader& header, const char* code) {
    return std::any_of(
        header.warnings.begin(), header.warnings.end(),
        [code](const skeleton::SkeletonWarning& warning) { return warning.code == code; });
}

// 画 clef + 一串 key 字形（x 从 kKeyStart 起，间距 gap_px）；返回最后一个 key 的 x1。
template <typename... Kinds>
int draw_keys(detail::Gray& gray, std::vector<DrawnKey>& drawn, int gap_px, Kinds... kinds) {
    int x = 135;
    int flat_ord = 0;
    int sharp_ord = 0;
    int natural_ord = 0;
    for (const KeyDraw kind : {kinds...}) {
        const int ordinal = kind == KeyDraw::kFlat    ? flat_ord++
                            : kind == KeyDraw::kSharp ? sharp_ord++
                                                      : natural_ord++;
        drawn.push_back(draw_key(gray, kind, x, ordinal));
        x = drawn.back().x1 + gap_px;
    }
    return drawn.empty() ? 135 : drawn.back().x1;
}

// 真实 false positive 的形状：符干 + 符梁残段（列 run 宽 ~1.2deg、高 ~2.6deg，对应 tenshi
// x193..215 / night_dancer x320..355）。旧单笔启发计成降号；模板门应拒绝。
void draw_beamed_stem(detail::Gray& gray, int x0) {
    for (int y = 207; y <= 211; ++y) {
        for (int x = x0; x < x0 + 23; ++x) {
            aiaomr::skeleton::test_support::plot(gray, x, y, kInk);
        }
    }
    for (int y = 212; y <= 255; ++y) {
        for (int x = x0; x < x0 + 4; ++x) {
            aiaomr::skeleton::test_support::plot(gray, x, y, kInk);
        }
    }
}

// 细直符干（4px≈0.21deg 宽）：T02 binary F1 会把重采样后的 4px 实心竖条认成 ♯，必须由
// key_match_min_width_deg=0.45 的宽度门排除。
void draw_thin_stem(detail::Gray& gray, int x0) {
    for (int y = 207; y <= 255; ++y) {
        for (int x = x0; x < x0 + 4; ++x) {
            aiaomr::skeleton::test_support::plot(gray, x, y, kInk);
        }
    }
}

// 实心符头椭圆（宽 ~1.2deg、高 ~0.9deg，fill≈0.78），用于 CP5-B 紧贴符头门回归。
void draw_notehead(detail::Gray& gray, int center_x, int center_y) {
    for (int dy = -8; dy <= 8; ++dy) {
        for (int dx = -11; dx <= 11; ++dx) {
            if ((dx * dx) / 121.0 + (dy * dy) / 64.0 <= 1.0) {
                aiaomr::skeleton::test_support::plot(gray, center_x + dx, center_y + dy, kInk);
            }
        }
    }
}

// 宽空心符头椭圆（全音符/二分音符，宽 ~1.68deg、高 ~1.0deg、fill≈0.45），
// 用于 eternal_flame m10 的“紧贴 ♯ 临时号 + 宽空心头”回归。
void draw_wide_hollow_head(detail::Gray& gray, int center_x, int center_y) {
    for (int dy = -9; dy <= 9; ++dy) {
        for (int dx = -16; dx <= 16; ++dx) {
            const double outer = (dx * dx) / 256.0 + (dy * dy) / 81.0;
            const double inner =
                (dx * dx) / (256.0 * 0.72 * 0.72) + (dy * dy) / (81.0 * 0.72 * 0.72);
            if (outer <= 1.0 && inner > 1.0) {
                aiaomr::skeleton::test_support::plot(gray, center_x + dx, center_y + dy, kInk);
            }
        }
    }
}

} // namespace

TEST_CASE("T21: header 调号读 ♭/♯/♮（模板门）与已知 fifths=0", "[skeleton][meta][key]") {
    SECTION("2 降号 → fifths -2，key_box 只覆盖两枚 ♭") {
        detail::Gray gray =
            aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
        draw_staff(gray, bass_lines());
        draw_bass(gray, 68);
        std::vector<DrawnKey> drawn;
        draw_keys(gray, drawn, 6, KeyDraw::kFlat, KeyDraw::kFlat);
        const detail::SystemHeader header =
            detail::detect_system_header(gray, make_core(), kCut, skeleton::SkeletonThresholds{});
        REQUIRE(header.rows.size() == 1);
        const detail::RowHeader& row = header.rows.front();
        CHECK(row.clef == skeleton::Clef::kBass);
        CHECK(row.key_explicit);
        CHECK(row.key_fifths == -2);
        CHECK_FALSE(row.key_box.empty());
        CHECK(row.key_box.x <= drawn.front().x0 + 2);
        CHECK(row.key_box.x >= drawn.front().x0 - 2);
        CHECK(row.key_box.x1() >= drawn.back().x1 - 3);
        CHECK(row.key_box.x1() <= drawn.back().x1 + 2);
        CHECK_FALSE(has_warning(header, "key_uncertain"));
        CHECK_FALSE(has_warning(header, "key_region_uncertain"));
    }
    SECTION("5 降号 → fifths -5（第五枚在低音谱表底线 G♭ 槽位）") {
        detail::Gray gray =
            aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
        draw_staff(gray, bass_lines());
        draw_bass(gray, 68);
        std::vector<DrawnKey> drawn;
        draw_keys(gray, drawn, 2, KeyDraw::kFlat, KeyDraw::kFlat, KeyDraw::kFlat, KeyDraw::kFlat,
                  KeyDraw::kFlat);
        const detail::SystemHeader header =
            detail::detect_system_header(gray, make_core(), kCut, skeleton::SkeletonThresholds{});
        REQUIRE(header.rows.size() == 1);
        const detail::RowHeader& row = header.rows.front();
        CHECK(row.key_explicit);
        CHECK(row.key_fifths == -5);
        CHECK_FALSE(has_warning(header, "key_region_uncertain"));
    }
    SECTION("2 升号 → fifths +2") {
        detail::Gray gray =
            aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
        draw_staff(gray, bass_lines());
        draw_bass(gray, 68);
        std::vector<DrawnKey> drawn;
        draw_keys(gray, drawn, 6, KeyDraw::kSharp, KeyDraw::kSharp);
        const detail::SystemHeader header =
            detail::detect_system_header(gray, make_core(), kCut, skeleton::SkeletonThresholds{});
        REQUIRE(header.rows.size() == 1);
        CHECK(header.rows.front().key_explicit);
        CHECK(header.rows.front().key_fifths == 2);
    }
    SECTION("换调：♮♮ + 1 降号（旧调 -2 → 新调 -1）") {
        detail::Gray gray =
            aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
        draw_staff(gray, bass_lines());
        draw_bass(gray, 68);
        std::vector<DrawnKey> drawn;
        draw_keys(gray, drawn, 6, KeyDraw::kNatural, KeyDraw::kNatural, KeyDraw::kFlat);
        const detail::SystemHeader header =
            detail::detect_system_header(gray, make_core(), kCut, skeleton::SkeletonThresholds{});
        REQUIRE(header.rows.size() == 1);
        CHECK(header.rows.front().key_explicit);
        CHECK(header.rows.front().key_fifths == -1);
        CHECK_FALSE(has_warning(header, "key_uncertain"));
    }
    SECTION("仅 ♮♮：取消到已知 C/Am（fifths=0 且 explicit，不是 unknown）") {
        detail::Gray gray =
            aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
        draw_staff(gray, bass_lines());
        draw_bass(gray, 68);
        std::vector<DrawnKey> drawn;
        draw_keys(gray, drawn, 6, KeyDraw::kNatural, KeyDraw::kNatural);
        const detail::SystemHeader header =
            detail::detect_system_header(gray, make_core(), kCut, skeleton::SkeletonThresholds{});
        REQUIRE(header.rows.size() == 1);
        CHECK(header.rows.front().key_explicit);
        CHECK(header.rows.front().key_fifths == 0);
        CHECK_FALSE(header.rows.front().key_box.empty());
    }
}

TEST_CASE("T21: header 链不把正文符干当降号（night_dancer/tenshi 回归）", "[skeleton][meta][key]") {
    auto run = [](bool beamed) {
        detail::Gray gray =
            aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
        draw_staff(gray, bass_lines());
        draw_bass(gray, 68);
        std::vector<DrawnKey> drawn;
        const int key_right = draw_keys(gray, drawn, 6, KeyDraw::kFlat, KeyDraw::kFlat);
        // 紧跟在调号后的第一音：band 内高 2.58deg；符干+符梁残段宽 1.21deg，细直符干宽 0.21deg。
        const int stem_x = key_right + 10;
        if (beamed) {
            draw_beamed_stem(gray, stem_x);
        } else {
            draw_thin_stem(gray, stem_x);
        }
        const detail::SystemHeader header =
            detail::detect_system_header(gray, make_core(), kCut, skeleton::SkeletonThresholds{});
        REQUIRE(header.rows.size() == 1);
        const detail::RowHeader& row = header.rows.front();
        CHECK(row.clef == skeleton::Clef::kBass);
        CHECK(row.key_explicit);
        CHECK(row.key_fifths == -2); // 旧实现会把符干计成第 3 枚降号 → -3
        CHECK_FALSE(row.key_box.empty());
        CHECK(row.key_box.x1() <= key_right + 1); // 符干不并入 key_box
        // header_right 还会被拍号区域探测（独立路径）拉长，这里只断言调号角色右缘不进符干。
        CHECK(row.clef_key_right <= key_right + 1);
    };
    SECTION("符干+符梁残段（1.21deg 宽，模板门拒绝）") {
        run(true);
    }
    SECTION("细直符干（0.21deg 宽，宽度门拒绝）") {
        run(false);
    }
}

TEST_CASE("T21: 未确认的调号候选不猜 fifths；混合 ♯/♭ unknown", "[skeleton][meta][key]") {
    SECTION("只有符干/无真调号 → key unknown，保留 key_region_uncertain 告警") {
        detail::Gray gray =
            aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
        draw_staff(gray, bass_lines());
        draw_bass(gray, 68);
        // 紧贴谱号圆点（间隙 ≤ join_gap），才会进入 key 链并触发未确认告警。
        draw_beamed_stem(gray, 125);
        const detail::SystemHeader header =
            detail::detect_system_header(gray, make_core(), kCut, skeleton::SkeletonThresholds{});
        REQUIRE(header.rows.size() == 1);
        CHECK(header.rows.front().clef == skeleton::Clef::kBass);
        CHECK_FALSE(header.rows.front().key_explicit);
        CHECK(header.rows.front().key_fifths == 0);
        CHECK(has_warning(header, "key_region_uncertain"));
    }
    SECTION("♭ 后跟 ♯ → key_uncertain，explicit=false") {
        detail::Gray gray =
            aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
        draw_staff(gray, bass_lines());
        draw_bass(gray, 68);
        std::vector<DrawnKey> drawn;
        draw_keys(gray, drawn, 6, KeyDraw::kFlat, KeyDraw::kSharp);
        const detail::SystemHeader header =
            detail::detect_system_header(gray, make_core(), kCut, skeleton::SkeletonThresholds{});
        REQUIRE(header.rows.size() == 1);
        CHECK_FALSE(header.rows.front().key_explicit);
        CHECK(header.rows.front().key_fifths == 0);
        CHECK(has_warning(header, "key_uncertain"));
    }
}

TEST_CASE("T21: mid-measure 调号证据 confidence/♮ 语义（T23 按 >=0.5 判 known）",
          "[skeleton][meta][key]") {
    detail::Gray gray = aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
    draw_staff(gray, bass_lines());
    std::vector<DrawnKey> drawn;
    draw_keys(gray, drawn, 6, KeyDraw::kNatural, KeyDraw::kNatural, KeyDraw::kFlat);
    const detail::SystemCore core = make_core();
    std::vector<common::Rect> boxes;
    boxes.push_back(common::Rect{130, 185, 120, 100});
    const std::vector<std::vector<skeleton::SignatureGlyph>> groups =
        detail::detect_measure_signature_glyphs(gray, core, boxes, kCut,
                                                skeleton::SkeletonThresholds{});
    REQUIRE(groups.size() == 1);
    int key_count = 0;
    for (const skeleton::SignatureGlyph& glyph : groups[0]) {
        if (glyph.kind != skeleton::SignatureKind::kKey) {
            continue;
        }
        ++key_count;
        CHECK(glyph.confidence >= 0.5);
        CHECK(glyph.fifths == -1); // ♮♮ 消掉旧调，再 1 枚 ♭
    }
    CHECK(key_count == 1);

    // 仅 ♮♮ → 已知 fifths=0（confidence>=0.5），T23 可把它当“换到 C/Am”而不是 unknown。
    detail::Gray natural_page =
        aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
    draw_staff(natural_page, bass_lines());
    std::vector<DrawnKey> natural_drawn;
    draw_keys(natural_page, natural_drawn, 6, KeyDraw::kNatural, KeyDraw::kNatural);
    const std::vector<std::vector<skeleton::SignatureGlyph>> to_zero =
        detail::detect_measure_signature_glyphs(natural_page, core, boxes, kCut,
                                                skeleton::SkeletonThresholds{});
    REQUIRE(to_zero.size() == 1);
    int zero_count = 0;
    for (const skeleton::SignatureGlyph& glyph : to_zero[0]) {
        if (glyph.kind == skeleton::SignatureKind::kKey) {
            ++zero_count;
            CHECK(glyph.confidence >= 0.5);
            CHECK(glyph.fifths == 0);
        }
    }
    CHECK(zero_count == 1);
}

TEST_CASE("T21: apply_signature_meta_changes 保留已知 fifths=0 change、忽略 unknown",
          "[skeleton][meta][key]") {
    skeleton::SkeletonResult result;
    result.meta.key = skeleton::KeySignature{-2, true};
    std::vector<skeleton::SignatureGlyph> glyphs;
    auto add_key = [&glyphs](int measure, int fifths, double confidence) {
        skeleton::SignatureGlyph glyph;
        glyph.kind = skeleton::SignatureKind::kKey;
        glyph.measure = measure;
        glyph.fifths = fifths;
        glyph.confidence = confidence;
        glyph.box = common::Rect{100 + measure, 100, 20, 40};
        glyphs.push_back(glyph);
    };
    add_key(3, 0, 1.0);  // 已知换到 C/Am（仅 ♮ 取消）→ 保留
    add_key(5, -2, 1.0); // 再换回 -2 → 保留
    add_key(7, -3, 0.4); // unknown（模板未确认）→ 不记
    add_key(9, 0, 0.4);  // 同上
    detail::apply_signature_meta_changes(result, glyphs);
    REQUIRE(result.meta.key_changes.size() == 2);
    CHECK(result.meta.key_changes[0].measure == 3);
    CHECK(result.meta.key_changes[0].fifths == 0);
    CHECK(result.meta.key_changes[1].measure == 5);
    CHECK(result.meta.key_changes[1].fifths == -2);
}

TEST_CASE("CP5-B: 紧贴同 y 符头门——线位合法的临时号也不进调号", "[skeleton][meta][key]") {
    detail::Gray gray = aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
    draw_staff(gray, bass_lines());
    draw_bass(gray, 68);
    // 已有 2♭；紧随其后的 ♭ 临时号故意放在第 3 枚 ♭ 的合法 bbox 槽（center rel 2.98），
    // 但右侧 gap 0.21deg 紧跟同 y 实心符头 → 是音符临时号，不得计为第 3 枚 ♭。
    std::vector<DrawnKey> drawn;
    draw_keys(gray, drawn, 6, KeyDraw::kFlat, KeyDraw::kFlat);
    const int accidental_x = drawn.back().x1 + 6;
    const DrawnKey accidental = draw_key(gray, KeyDraw::kFlat, accidental_x, /*ordinal=*/2);
    draw_notehead(gray, accidental.x1 + 14, 257);
    const detail::SystemHeader header =
        detail::detect_system_header(gray, make_core(), kCut, skeleton::SkeletonThresholds{});
    REQUIRE(header.rows.size() == 1);
    const detail::RowHeader& row = header.rows.front();
    CHECK(row.clef == skeleton::Clef::kBass);
    CHECK(row.key_explicit);
    CHECK(row.key_fifths == -2); // 不因合法线位的临时号变成 -3
    CHECK_FALSE(row.key_box.empty());
    CHECK(row.key_box.x1() <= drawn.back().x1 + 1); // 临时号不并入 key_box
}

TEST_CASE("CP5-B: 紧贴的 ♯ 临时号后接宽空心符头也不进调号", "[skeleton][meta][key]") {
    detail::Gray gray = aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
    draw_staff(gray, bass_lines());
    draw_bass(gray, 68);
    std::vector<DrawnKey> drawn;
    draw_keys(gray, drawn, 6, KeyDraw::kSharp); // 1♯ 调号
    // 合法下一序位（C♯ 槽 2.5）的临时 ♯，右侧 gap≈0.27deg 跟宽空心符头（宽1.68×高1.0deg）。
    const DrawnKey accidental = draw_key(gray, KeyDraw::kSharp, drawn.back().x1 + 6, 1);
    draw_wide_hollow_head(gray, accidental.x1 + 1 + 16, 248); // ♯ 槽 2.5 → 行 y=200+47.5
    const detail::SystemHeader header =
        detail::detect_system_header(gray, make_core(), kCut, skeleton::SkeletonThresholds{});
    REQUIRE(header.rows.size() == 1);
    const detail::RowHeader& row = header.rows.front();
    CHECK(row.clef == skeleton::Clef::kBass);
    CHECK(row.key_explicit);
    CHECK(row.key_fifths == 1); // 不因合法线位的临时号变成 +2
    CHECK(row.key_box.x1() <= drawn.back().x1 + 1);
}

TEST_CASE("CP5-B: 粘连 ♯ 簇按双竖笔成对 + 标准 ♯ 序位读出（parade 2♯ / hanabi 5♯）",
          "[skeleton][meta][key]") {
    detail::Gray gray = aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
    draw_staff(gray, bass_lines());
    draw_bass(gray, 68);
    // 两枚 ♯ 紧邻（列段无间隙 → 一个宽 2.0deg、高 4.37deg 的 split 块）：单字形几何失败，
    // 走 ♯ 双竖笔簇分解：两对竖笔中心 rel 1.03/2.50 ≈ F#/C# 标准位 → +2。
    const DrawnKey sharp1 = draw_key(gray, KeyDraw::kSharp, 135, /*ordinal=*/0);
    draw_key(gray, KeyDraw::kSharp, sharp1.x1, /*ordinal=*/1);
    const detail::SystemHeader header =
        detail::detect_system_header(gray, make_core(), kCut, skeleton::SkeletonThresholds{});
    REQUIRE(header.rows.size() == 1);
    CHECK(header.rows.front().clef == skeleton::Clef::kBass);
    CHECK(header.rows.front().key_explicit);
    CHECK(header.rows.front().key_fifths == 2);
    CHECK_FALSE(header.rows.front().key_box.empty());
    CHECK_FALSE(has_warning(header, "key_uncertain"));
    CHECK_FALSE(has_warning(header, "key_region_uncertain"));
}
