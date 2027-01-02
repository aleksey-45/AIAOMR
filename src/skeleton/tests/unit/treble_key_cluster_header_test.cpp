// 高音谱表 header 调号/拍号回归：3♯ 调号簇（F♯/C♯/G♯ 紧邻成一个宽 3deg 的列段）在
// treble 下可高出顶线 ~1.8deg、离谱号 ~1.13deg；不得被固定 treble band pad / 串内 gap /
// 单字形宽度带卡住。用实际字形 bbox 定 band，用簇的竖笔成对 + 标准 ♯ 槽位作为结构证据；
// 后面的 4/4 拍号须进入 header 链；低音谱表的同形 3♯ 对照不误读。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/glyph_match/clef_acc_match.hpp"
#include "aiaomr/common/glyph_match/glyph_match.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../../api/internal.hpp"
#include "../../internal/header.hpp"
#include "../../internal/image.hpp"
#include "../../internal/system_detect.hpp"
#include "../../system/common.hpp"
#include "../../system/timesig_digits.hpp"
#include "../support.hpp"

namespace common = aiaomr::common;
namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;

namespace {

constexpr int kPageWidth = 720;
constexpr int kPageHeight = 480;
constexpr double kCut = 128.0;
constexpr uint8_t kInk = 0;

std::vector<float> treble_lines() {
    return {80.0f, 110.0f, 140.0f, 170.0f, 200.0f}; // deg 30
}

std::vector<float> bass_lines() {
    return {300.0f, 330.0f, 360.0f, 390.0f, 420.0f}; // deg 30
}

void draw_staff(detail::Gray& gray, const std::vector<float>& lines) {
    for (const float line : lines) {
        const int y = static_cast<int>(std::lround(line));
        for (int x = 60; x < 620; ++x) {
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

struct InkBox {
    int x0{0};
    int x1{-1};
    int y0{0};
    int y1{-1};
    bool empty() const {
        return x1 < x0 || y1 < y0;
    }
};

void include(InkBox& box, int x, int y) {
    if (box.empty()) {
        box.x0 = box.x1 = x;
        box.y0 = box.y1 = y;
        return;
    }
    box.x0 = std::min(box.x0, x);
    box.x1 = std::max(box.x1, x);
    box.y0 = std::min(box.y0, y);
    box.y1 = std::max(box.y1, y);
}

InkBox draw_binary(detail::Gray& gray, const common::glyph_match::BinaryTemplate& tmpl, int x0,
                   int y0, int width, int height) {
    const common::glyph_match::BinaryTemplate scaled =
        common::glyph_match::resample_binary_template(tmpl, width, height);
    InkBox box;
    for (int row = 0; row < scaled.height; ++row) {
        for (int column = 0; column < scaled.width; ++column) {
            if (scaled.at(column, row) != 0) {
                aiaomr::skeleton::test_support::plot(gray, x0 + column, y0 + row, kInk);
                include(box, x0 + column, y0 + row);
            }
        }
    }
    return box;
}

InkBox draw_treble(detail::Gray& gray, const std::vector<float>& lines, int x0) {
    const double deg = (lines.back() - lines.front()) / 4.0;
    const int width = static_cast<int>(std::lround(2.661 * deg));
    const int height = static_cast<int>(std::lround(7.198 * deg));
    const double mid = (lines.front() + lines.back()) / 2.0;
    draw_soft(gray, common::glyph_match::clef_acc_soft_prototypes()[0], x0,
              static_cast<int>(std::lround(mid - height / 2.0)), width, height);
    return InkBox{x0, x0 + width - 1, static_cast<int>(std::lround(mid - height / 2.0)),
                  static_cast<int>(std::lround(mid - height / 2.0)) + height - 1};
}

InkBox draw_bass(detail::Gray& gray, const std::vector<float>& lines, int x0) {
    const double deg = (lines.back() - lines.front()) / 4.0;
    const int width = static_cast<int>(std::lround(2.776 * deg));
    const int height = static_cast<int>(std::lround(3.471 * deg));
    const double mid = (lines.front() + lines.back()) / 2.0;
    const int y0 = static_cast<int>(std::lround(mid - height / 2.0));
    draw_soft(gray, common::glyph_match::clef_acc_soft_prototypes()[2], x0, y0, width, height);
    const int center_x = x0 + width + 7;
    const int centers_y[2] = {static_cast<int>(std::lround((lines[0] + lines[1]) / 2.0)),
                              static_cast<int>(std::lround((lines[1] + lines[2]) / 2.0))};
    for (const int center_y : centers_y) {
        for (int dy = -4; dy <= 4; ++dy) {
            for (int dx = -4; dx <= 4; ++dx) {
                if (dx * dx + dy * dy <= 16) {
                    aiaomr::skeleton::test_support::plot(gray, center_x + dx, center_y + dy, kInk);
                }
            }
        }
    }
    return InkBox{x0, center_x + 4, y0, y0 + height - 1};
}

// T01 ♯ 原型（0.984×2.772deg），按标准 ♯ bbox 槽位画：treble {0.0,1.5,-0.5} /
// bass {1.0,2.5,0.5}。相邻 x0 紧贴 → 整簇成为一个连续列段。
InkBox draw_sharp(detail::Gray& gray, const std::vector<float>& lines, int x0, double slot) {
    const double deg = (lines.back() - lines.front()) / 4.0;
    const int width = static_cast<int>(std::lround(0.984 * deg));
    const int height = static_cast<int>(std::lround(2.772 * deg));
    const int y0 = static_cast<int>(std::lround(lines.front() + slot * deg - height / 2.0));
    return draw_binary(gray, common::glyph_match::clef_acc_binary_prototypes()[4], x0, y0, width,
                       height);
}

// 用拍号数字模板画 4/4：上下同形对齐；数字墨迹高宽比 0.889 与模板一致。
InkBox draw_four_four(detail::Gray& gray, double mid_y, int x0, int half) {
    const detail::TimesigDigitBank& bank = detail::timesig_digit_bank();
    const detail::GlyphCanvas four =
        bank.candidates[bank.begin[4] + detail::kTimesigProposalCandidate];
    InkBox src;
    src.x0 = detail::GlyphCanvas::kWidth;
    src.y0 = detail::GlyphCanvas::kHeight;
    for (int row = 0; row < detail::GlyphCanvas::kHeight; ++row) {
        for (int column = 0; column < detail::GlyphCanvas::kWidth; ++column) {
            if (four.values[static_cast<std::size_t>(row) * detail::GlyphCanvas::kWidth +
                            static_cast<std::size_t>(column)] < 0.5f) {
                continue;
            }
            src.x0 = std::min(src.x0, column);
            src.x1 = std::max(src.x1, column);
            src.y0 = std::min(src.y0, row);
            src.y1 = std::max(src.y1, row);
        }
    }
    const int src_w = src.x1 - src.x0 + 1;
    const int src_h = src.y1 - src.y0 + 1;
    const int width = static_cast<int>(std::lround(half * 0.889));
    const int mid = static_cast<int>(std::lround(mid_y));
    InkBox total;
    for (int digit = 0; digit < 2; ++digit) {
        const int y0 = digit == 0 ? mid - 1 - half : mid + 3;
        for (int row = 0; row < half; ++row) {
            for (int column = 0; column < width; ++column) {
                const int src_column = src.x0 + std::min(src_w - 1, column * src_w / width);
                const int src_row = src.y0 + std::min(src_h - 1, row * src_h / half);
                if (four.values[static_cast<std::size_t>(src_row) * detail::GlyphCanvas::kWidth +
                                static_cast<std::size_t>(src_column)] < 0.5f) {
                    continue;
                }
                aiaomr::skeleton::test_support::plot(gray, x0 + column, y0 + row, kInk);
                include(total, x0 + column, y0 + row);
            }
        }
    }
    return total;
}

// 首音（符头 + 4px 宽长符干）：非单调号几何（宽 1deg < cluster min）/非拍号（5deg 高），
// 用来断言 header_right / 切线不会越过 time glyph 吃到它。
InkBox draw_first_note(detail::Gray& gray, int x0, const std::vector<float>& lines) {
    const int top = static_cast<int>(std::lround(lines.front()));
    const int bottom = static_cast<int>(std::lround(lines.back()));
    const int center_y = static_cast<int>(std::lround((lines.front() + lines.back()) / 2.0));
    InkBox box;
    for (int dy = -9; dy <= 9; ++dy) {
        for (int dx = -11; dx <= 11; ++dx) {
            if (dx * dx * 81 + dy * dy * 121 <= 81 * 121) {
                aiaomr::skeleton::test_support::plot(gray, x0 + 11 + dx, center_y + dy, kInk);
                include(box, x0 + 11 + dx, center_y + dy);
            }
        }
    }
    for (int x = x0 + 28; x <= x0 + 31; ++x) {
        for (int y = top - 10; y <= bottom + 22; ++y) {
            aiaomr::skeleton::test_support::plot(gray, x, y, kInk);
            include(box, x, y);
        }
    }
    return box;
}

detail::SystemCore make_core() {
    detail::SystemCore core;
    core.deg = 30.0f;
    core.staff_lines = treble_lines();
    skeleton::SystemRow treble;
    treble.kind = common::RowKind::kStaff;
    treble.lines = treble_lines();
    core.rows.push_back(treble);
    skeleton::SystemRow bass;
    bass.kind = common::RowKind::kStaff;
    bass.lines = bass_lines();
    core.rows.push_back(bass);
    return core;
}

bool has_warning(const detail::SystemHeader& header, const char* code) {
    return std::any_of(
        header.warnings.begin(), header.warnings.end(),
        [code](const skeleton::SkeletonWarning& warning) { return warning.code == code; });
}

} // namespace

TEST_CASE(
    "header: top treble 3♯ cluster（高出顶线 1.8deg、离谱号 1.13deg）读 key+time，bass 对照不误读",
    "[skeleton][meta][key][header-cluster]") {
    detail::Gray gray = aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
    const std::vector<float> treble = treble_lines();
    const std::vector<float> bass = bass_lines();
    draw_staff(gray, treble);
    draw_staff(gray, bass);
    draw_treble(gray, treble, 68);
    draw_bass(gray, bass, 68);
    detail::SystemCore core = make_core();

    // 先只放谱号，读取实际 clef bbox 右缘，再按真实排版间距（treble 1.13deg / bass 1.03deg）
    // 放 3♯ 簇与 4/4。
    const detail::SystemHeader clef_only =
        detail::detect_system_header(gray, core, kCut, skeleton::SkeletonThresholds{});
    REQUIRE(clef_only.rows.size() == 2);
    REQUIRE(clef_only.rows[0].clef == skeleton::Clef::kTreble);
    REQUIRE(clef_only.rows[1].clef == skeleton::Clef::kBass);
    const int treble_clef_right = clef_only.rows[0].clef_box.x1();
    const int bass_clef_right = clef_only.rows[1].clef_box.x1();

    const int treble_key_x0 = treble_clef_right + 34; // 34px / 30deg = 1.133deg
    const int bass_key_x0 = bass_clef_right + 31;     // 31px / 30deg = 1.033deg
    auto draw_cluster = [&](const std::vector<float>& lines, int x0, bool treble_clef) {
        const double slots[3] = {treble_clef ? 0.0 : 1.0, treble_clef ? 1.5 : 2.5,
                                 treble_clef ? -0.5 : 0.5};
        InkBox cluster;
        int x = x0;
        for (int index = 0; index < 3; ++index) {
            // 紧贴/咬合前一字形实际墨迹右缘（不留空列）→ 三枚 ♯ 连成一个宽列段（与真实页一致）。
            const InkBox glyph = draw_sharp(gray, lines, x, slots[index]);
            x = glyph.x1;
            if (cluster.empty()) {
                cluster = glyph;
            } else {
                include(cluster, glyph.x0, glyph.y0);
                include(cluster, glyph.x1, glyph.y1);
            }
        }
        return cluster;
    };
    const InkBox treble_key = draw_cluster(treble, treble_key_x0, /*treble_clef=*/true);
    const InkBox bass_key = draw_cluster(bass, bass_key_x0, /*treble_clef=*/false);
    const int treble_time_x0 = treble_key.x1 + 1 + 30; // 调号后有 30px（1deg）留白
    const int bass_time_x0 = bass_key.x1 + 1 + 30;
    const InkBox treble_time = draw_four_four(gray, 140.0, treble_time_x0, 56);
    const InkBox bass_time = draw_four_four(gray, 360.0, bass_time_x0, 56);
    // 拍号后留 60px 再放首音。
    const InkBox treble_note = draw_first_note(gray, treble_time.x1 + 1 + 60, treble);
    const InkBox bass_note = draw_first_note(gray, bass_time.x1 + 1 + 60, bass);
    INFO("treble key=" << treble_key.x0 << ".." << treble_key.x1 << " y=" << treble_key.y0 << ".."
                       << treble_key.y1 << " gap=" << treble_key_x0 - treble_clef_right
                       << "px; bass key=" << bass_key.x0 << ".." << bass_key.x1
                       << " gap=" << bass_key_x0 - bass_clef_right << "px");

    const detail::SystemHeader header =
        detail::detect_system_header(gray, core, kCut, skeleton::SkeletonThresholds{});
    REQUIRE(header.rows.size() == 2);
    CHECK_FALSE(has_warning(header, "key_uncertain"));
    CHECK_FALSE(has_warning(header, "key_region_uncertain"));
    CHECK_FALSE(has_warning(header, "time_uncertain"));

    const detail::RowHeader& top = header.rows[0];
    INFO("top key=" << top.key_box.x << "," << top.key_box.y << "," << top.key_box.width << ","
                    << top.key_box.height << " time=" << top.time_box.x << "," << top.time_box.y
                    << "," << top.time_box.width << "," << top.time_box.height << " fifths="
                    << top.key_fifths << " beats=" << top.beats << "/" << top.beat_type);
    CHECK(top.clef == skeleton::Clef::kTreble);
    CHECK(top.key_explicit);
    CHECK(top.key_fifths == 3);
    REQUIRE_FALSE(top.key_box.empty());
    CHECK_FALSE(top.time_box.empty());
    CHECK(top.time_explicit);
    CHECK(top.beats == 4);
    CHECK(top.beat_type == 4);
    // 实际 bbox：调号簇顶（高出顶线 1.8deg）不能像固定 1.7deg pad 那样被裁 3px。
    CHECK(top.key_box.y <= treble_key.y0 + 1);
    CHECK(top.key_box.x <= treble_key.x0 + 1);
    CHECK(top.key_box.x1() >= treble_key.x1 - 1);
    CHECK(top.time_box.x >= treble_time.x0 - 1);
    CHECK(top.time_box.x1() <= treble_time.x1 + 2);
    CHECK(top.header_right > top.time_right);
    CHECK(top.header_right < treble_note.x0);

    const detail::RowHeader& bottom = header.rows[1];
    INFO("bottom key=" << bottom.key_box.x << "," << bottom.key_box.y << "," << bottom.key_box.width
                       << "," << bottom.key_box.height << " time=" << bottom.time_box.x << ","
                       << bottom.time_box.y << "," << bottom.time_box.width << ","
                       << bottom.time_box.height << " fifths=" << bottom.key_fifths
                       << " beats=" << bottom.beats << "/" << bottom.beat_type);
    CHECK(bottom.clef == skeleton::Clef::kBass);
    CHECK(bottom.key_explicit);
    CHECK(bottom.key_fifths == 3);
    REQUIRE_FALSE(bottom.key_box.empty());
    CHECK(bottom.key_box.y <= bass_key.y0 + 1);
    CHECK_FALSE(bottom.time_box.empty());
    CHECK(bottom.time_explicit);
    CHECK(bottom.beats == 4);
    CHECK(bottom.beat_type == 4);
    CHECK(bottom.time_box.x >= bass_time.x0 - 1);
    CHECK(bottom.time_box.x1() <= bass_time.x1 + 2);
    CHECK(bottom.header_right < bass_note.x0);

    // 逐行 header 切线也不能吃首音。
    std::vector<common::Rect> boxes = {common::Rect{94, 40, 560, 410}};
    const common::Rect content{60, 40, 560, 410};
    skeleton::SkeletonResult result;
    const detail::HeaderCut cut = detail::cut_system_header(
        gray, core, header, boxes, content, kCut, skeleton::SkeletonThresholds{}, result);
    REQUIRE(cut.row_cut_x.size() == 2);
    INFO("row_cut_x=" << cut.row_cut_x[0] << "," << cut.row_cut_x[1]);
    CHECK(cut.row_cut_x[0] > treble_time.x1);
    CHECK(cut.row_cut_x[0] < treble_note.x0);
    CHECK(cut.row_cut_x[1] > bass_time.x1);
    CHECK(cut.row_cut_x[1] < bass_note.x0);
}

TEST_CASE("header: 3♯ 被 1px 空列拆成单 F♯ + 续接 C♯/G♯ 宽块时仍读 3♯ 并接上 4/4",
          "[skeleton][meta][key][header-cluster]") {
    detail::Gray gray = aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
    const std::vector<float> treble = treble_lines();
    draw_staff(gray, treble);
    draw_treble(gray, treble, 68);
    detail::SystemCore core = make_core();
    core.rows.pop_back();
    const detail::SystemHeader clef_only =
        detail::detect_system_header(gray, core, kCut, skeleton::SkeletonThresholds{});
    REQUIRE(clef_only.rows.size() == 1);
    REQUIRE(clef_only.rows[0].clef == skeleton::Clef::kTreble);
    const int clef_right = clef_only.rows[0].clef_box.x1();
    // F♯ 紧邻 clef（gap=1.13deg），随后留 1px 空列，再接 C♯+G♯ 紧贴宽块（临时页 sys1 形态）。
    const InkBox f_sharp = draw_sharp(gray, treble, clef_right + 34, 0.0);
    const InkBox c_sharp = draw_sharp(gray, treble, f_sharp.x1 + 2, 1.5);
    const InkBox g_sharp = draw_sharp(gray, treble, c_sharp.x1, -0.5);
    const int time_x0 = std::max(c_sharp.x1, g_sharp.x1) + 1 + 30;
    const InkBox time = draw_four_four(gray, 140.0, time_x0, 56);
    const InkBox note = draw_first_note(gray, time.x1 + 1 + 60, treble);

    const detail::SystemHeader header =
        detail::detect_system_header(gray, core, kCut, skeleton::SkeletonThresholds{});
    REQUIRE(header.rows.size() == 1);
    CHECK_FALSE(has_warning(header, "key_uncertain"));
    CHECK_FALSE(has_warning(header, "key_region_uncertain"));
    CHECK_FALSE(has_warning(header, "time_uncertain"));
    const detail::RowHeader& row = header.rows.front();
    INFO("split key_box=" << row.key_box.x << "," << row.key_box.y << "," << row.key_box.width
                          << "," << row.key_box.height << " time=" << row.time_box.x << ","
                          << row.time_box.y << "," << row.time_box.width << ","
                          << row.time_box.height << " fifths=" << row.key_fifths
                          << " beats=" << row.beats << "/" << row.beat_type);
    CHECK(row.key_explicit);
    CHECK(row.key_fifths == 3);
    REQUIRE_FALSE(row.key_box.empty());
    CHECK(row.key_box.x <= f_sharp.x0 + 1);
    CHECK(row.key_box.x1() >= std::max(c_sharp.x1, g_sharp.x1) - 1);
    CHECK(row.key_box.y <= std::min(f_sharp.y0, g_sharp.y0) + 1);
    CHECK(row.time_explicit);
    CHECK(row.beats == 4);
    CHECK(row.beat_type == 4);
    CHECK(row.time_box.x >= time.x0 - 1);
    CHECK(row.time_box.x1() <= time.x1 + 2);
    CHECK(row.header_right < note.x0);
}

TEST_CASE("header: treble 无调号时 4/4 仍可读、key 为已知 C（0），不把首音当调号",
          "[skeleton][meta][key][header-cluster]") {
    detail::Gray gray = aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
    const std::vector<float> treble = treble_lines();
    draw_staff(gray, treble);
    draw_treble(gray, treble, 68);
    detail::SystemCore core = make_core();
    core.rows.pop_back(); // 只要 treble 一行
    const detail::SystemHeader clef_only =
        detail::detect_system_header(gray, core, kCut, skeleton::SkeletonThresholds{});
    REQUIRE(clef_only.rows.size() == 1);
    REQUIRE(clef_only.rows[0].clef == skeleton::Clef::kTreble);
    const int time_x0 = clef_only.rows[0].clef_box.x1() + 34; // 与调号正常起始位相同
    const InkBox time = draw_four_four(gray, 140.0, time_x0, 56);
    const InkBox note = draw_first_note(gray, time.x1 + 1 + 24, treble);

    const detail::SystemHeader header =
        detail::detect_system_header(gray, core, kCut, skeleton::SkeletonThresholds{});
    REQUIRE(header.rows.size() == 1);
    const detail::RowHeader& row = header.rows.front();
    INFO("row key_box=" << row.key_box.x << "," << row.key_box.y << "," << row.key_box.width << ","
                        << row.key_box.height << " time_box=" << row.time_box.x << ","
                        << row.time_box.y << "," << row.time_box.width << "," << row.time_box.height
                        << " fifths=" << row.key_fifths << " beats=" << row.beats << "/"
                        << row.beat_type);
    CHECK(row.key_box.empty());
    CHECK(row.key_explicit);
    CHECK(row.key_fifths == 0);
    CHECK(row.time_explicit);
    CHECK(row.beats == 4);
    CHECK(row.beat_type == 4);
    CHECK_FALSE(row.time_box.empty());
    CHECK(row.header_right < note.x0);
}

TEST_CASE("header: 谱线旁 1px 抗锯齿 halo 把截断的 G♯ 粘成宽块时仍补带读 3♯",
          "[skeleton][meta][key][header-cluster]") {
    detail::Gray gray = aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
    const std::vector<float> treble = treble_lines();
    draw_staff(gray, treble);
    draw_treble(gray, treble, 68);
    detail::SystemCore core = make_core();
    core.rows.pop_back(); // 只要 treble 一行
    const detail::SystemHeader clef_only =
        detail::detect_system_header(gray, core, kCut, skeleton::SkeletonThresholds{});
    REQUIRE(clef_only.rows.size() == 1);
    REQUIRE(clef_only.rows[0].clef == skeleton::Clef::kTreble);
    const int clef_right = clef_only.rows[0].clef_box.x1();
    // F♯ 紧邻 clef；C♯ 与其紧贴成簇；G♯ 前留 2px 空列（实图 sys6 形态）。
    const InkBox f_sharp = draw_sharp(gray, treble, clef_right + 34, 0.0);
    const InkBox c_sharp = draw_sharp(gray, treble, f_sharp.x1, 1.5);
    const InkBox g_sharp = draw_sharp(gray, treble, c_sharp.x1 + 2, -0.5);
    const int time_x0 = g_sharp.x1 + 1 + 45;
    const InkBox time = draw_four_four(gray, 140.0, time_x0, 56);
    const InkBox note = draw_first_note(gray, time.x1 + 1 + 60, treble);
    // 抗锯齿单行残墨：紧邻顶线（y=80）下方 1 行，从 G♯ 列向右延伸一段（不碰 4/4）。
    // 列连通若把它当字形，被 base band 顶截断到 1.6deg 的 G♯ 会与 halo 列段粘成宽块；
    // 补带按 key 形状逐项探测时该项高度不足 key_min → 不补带 → G♯ 继续被截（2♯）。
    const int halo_y = static_cast<int>(std::lround(treble.front())) + 1;
    for (int x = g_sharp.x0; x <= g_sharp.x1 + 30; ++x) {
        aiaomr::skeleton::test_support::plot(gray, x, halo_y, kInk);
    }

    const detail::SystemHeader header =
        detail::detect_system_header(gray, core, kCut, skeleton::SkeletonThresholds{});
    REQUIRE(header.rows.size() == 1);
    const detail::RowHeader& row = header.rows.front();
    INFO("halo key_box=" << row.key_box.x << "," << row.key_box.y << "," << row.key_box.width << ","
                         << row.key_box.height << " time=" << row.time_box.x << ","
                         << row.time_box.y << "," << row.time_box.width << ","
                         << row.time_box.height << " fifths=" << row.key_fifths << " beats="
                         << row.beats << "/" << row.beat_type << " gsharp_y0=" << g_sharp.y0);
    CHECK(row.clef == skeleton::Clef::kTreble);
    CHECK_FALSE(has_warning(header, "key_region_uncertain"));
    CHECK(row.key_explicit);
    CHECK(row.key_fifths == 3);
    REQUIRE_FALSE(row.key_box.empty());
    CHECK(row.key_box.y <= g_sharp.y0 + 1);
    CHECK(row.time_explicit);
    CHECK(row.beats == 4);
    CHECK(row.beat_type == 4);
    CHECK(row.header_right < note.x0);
}
