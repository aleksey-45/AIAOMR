// header cut 回归：多 staff 系统的 header 右缘只能来自已识别 header 字形（谱号/调号/拍号）
// + end_pad，不能把紧邻拍号的首音（符干）当成拍号区域或 header 串的一部分；safe_header_cut
// 也不能因为谱线估计偏差留下的整行残线而让该行退化到不切。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/glyph_match/clef_acc_match.hpp"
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

constexpr int kPageWidth = 520;
constexpr int kPageHeight = 420;
constexpr double kCut = 128.0;
constexpr uint8_t kInk = 0;

std::vector<float> treble_lines() {
    return {70.0f, 86.0f, 102.0f, 118.0f, 134.0f}; // deg 16
}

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

void draw_clef(detail::Gray& gray, const common::glyph_match::SoftTemplate& tmpl, int x0, int y0,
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

void draw_treble(detail::Gray& gray, const std::vector<float>& lines, int x0) {
    const double deg = (lines.back() - lines.front()) / 4.0;
    const int width = static_cast<int>(std::lround(2.661 * deg));
    const int height = static_cast<int>(std::lround(7.198 * deg));
    const double mid = (lines.front() + lines.back()) / 2.0;
    draw_clef(gray, common::glyph_match::clef_acc_soft_prototypes()[0], x0,
              static_cast<int>(std::lround(mid - height / 2.0)), width, height);
}

void draw_bass(detail::Gray& gray, const std::vector<float>& lines, int x0) {
    const double deg = (lines.back() - lines.front()) / 4.0;
    const int width = static_cast<int>(std::lround(2.776 * deg));
    const int height = static_cast<int>(std::lround(3.471 * deg));
    const double mid = (lines.front() + lines.back()) / 2.0;
    draw_clef(gray, common::glyph_match::clef_acc_soft_prototypes()[2], x0,
              static_cast<int>(std::lround(mid - height / 2.0)), width, height);
    // F 圆点对（与 treble_clef_test 同一画法）：F 线上下两个间各一枚。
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
}

struct InkBox {
    int x0{0};
    int x1{-1};
    int y0{0};
    int y1{-1};
};

// 用拍号数字模板画一个数字：先把模板墨迹 bbox 等比映射到 target_w×target_h，再返回实际墨迹框。
InkBox draw_digit(detail::Gray& gray, const detail::GlyphCanvas& canvas, int x0, int y0,
                  int target_w, int target_h) {
    InkBox src;
    src.x0 = detail::GlyphCanvas::kWidth;
    src.y0 = detail::GlyphCanvas::kHeight;
    for (int row = 0; row < detail::GlyphCanvas::kHeight; ++row) {
        for (int column = 0; column < detail::GlyphCanvas::kWidth; ++column) {
            if (canvas.values[static_cast<std::size_t>(row) * detail::GlyphCanvas::kWidth +
                              static_cast<std::size_t>(column)] < 0.5f) {
                continue;
            }
            src.x0 = std::min(src.x0, column);
            src.x1 = std::max(src.x1, column);
            src.y0 = std::min(src.y0, row);
            src.y1 = std::max(src.y1, row);
        }
    }
    REQUIRE(src.x1 >= src.x0);
    REQUIRE(src.y1 >= src.y0);
    const int src_w = src.x1 - src.x0 + 1;
    const int src_h = src.y1 - src.y0 + 1;
    InkBox out;
    out.x0 = gray.width;
    out.y0 = gray.height;
    for (int row = 0; row < target_h; ++row) {
        for (int column = 0; column < target_w; ++column) {
            const int src_column = src.x0 + std::min(src_w - 1, column * src_w / target_w);
            const int src_row = src.y0 + std::min(src_h - 1, row * src_h / target_h);
            if (canvas.values[static_cast<std::size_t>(src_row) * detail::GlyphCanvas::kWidth +
                              static_cast<std::size_t>(src_column)] < 0.5f) {
                continue;
            }
            aiaomr::skeleton::test_support::plot(gray, x0 + column, y0 + row, kInk);
            out.x0 = std::min(out.x0, x0 + column);
            out.x1 = std::max(out.x1, x0 + column);
            out.y0 = std::min(out.y0, y0 + row);
            out.y1 = std::max(out.y1, y0 + row);
        }
    }
    return out;
}

// 4/4：上下两个 4 对齐叠放（每个数字墨迹高宽比 0.889 与模板一致，digit_canvas 等比归一化
// 才能匹配），整字形落在拍号几何带内且数字模板可读；返回拍号墨迹右缘。
int draw_four_four(detail::Gray& gray, double mid_y, double deg, int x0, int half) {
    const detail::TimesigDigitBank& bank = detail::timesig_digit_bank();
    const detail::GlyphCanvas four =
        bank.candidates[bank.begin[4] + detail::kTimesigProposalCandidate];
    const int width = static_cast<int>(std::lround(half * 0.889));
    const int mid = static_cast<int>(std::lround(mid_y));
    const InkBox top = draw_digit(gray, four, x0, mid - 1 - half, width, half);
    REQUIRE(top.x1 >= top.x0);
    // 下半数字与上半同形同宽：同 x0 即可保持中心 x 对齐；mid+3 避开谱线擦除行。
    const InkBox bottom = draw_digit(gray, four, x0, mid + 3, width, half);
    REQUIRE(bottom.x1 >= bottom.x0);
    const double height_deg = static_cast<double>(bottom.y1 - top.y0 + 1) / deg;
    INFO("time glyph height deg=" << height_deg);
    CHECK(height_deg >= 3.2);
    CHECK(height_deg <= 4.2);
    return std::max(top.x1, bottom.x1);
}

// 首音：符头 + 4px 宽长符干（模拟低清/抗锯齿下被 detect_timesig_region_right 当拍号区域的竖墨列）。
void draw_first_note(detail::Gray& gray, int x0, const std::vector<float>& lines) {
    const int top = static_cast<int>(std::lround(lines.front()));
    const int bottom = static_cast<int>(std::lround(lines.back()));
    const int center_y = static_cast<int>(std::lround((lines.front() + lines.back()) / 2.0));
    for (int dy = -7; dy <= 7; ++dy) {
        for (int dx = -9; dx <= 9; ++dx) {
            if (dx * dx * 49 + dy * dy * 81 <= 49 * 81) {
                aiaomr::skeleton::test_support::plot(gray, x0 + 9 + dx, center_y + dy, kInk);
            }
        }
    }
    for (int x = x0 + 26; x <= x0 + 29; ++x) {
        for (int y = top - 10; y <= bottom + 22; ++y) {
            aiaomr::skeleton::test_support::plot(gray, x, y, kInk);
        }
    }
}

detail::SystemCore make_core() {
    detail::SystemCore core;
    core.deg = 16.0f;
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

} // namespace

TEST_CASE("header cut: 首音紧邻 4/4 时 time_right/header_right/切线都不得吃首音",
          "[skeleton][header-cut]") {
    detail::Gray gray = aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
    const std::vector<float> treble = treble_lines();
    const std::vector<float> bass = bass_lines();
    draw_staff(gray, treble);
    draw_staff(gray, bass);
    draw_treble(gray, treble, 68);
    draw_bass(gray, bass, 68);
    draw_four_four(gray, 102.0, 16.0, 114, 27);
    draw_four_four(gray, 238.0, 19.0, 114, 36);
    // 首音左缘紧跟拍号（row0 gap=17px、row1 gap=9px，均 < join_gap=1.1deg），
    // 符干 4px 宽且贯穿谱带。
    const int first_note_x0 = 154;
    draw_first_note(gray, first_note_x0, treble);
    draw_first_note(gray, first_note_x0, bass);
    detail::SystemCore core = make_core();

    const detail::SystemHeader header =
        detail::detect_system_header(gray, core, kCut, skeleton::SkeletonThresholds{});
    REQUIRE(header.rows.size() == 2);
    for (std::size_t row_index = 0; row_index < header.rows.size(); ++row_index) {
        const detail::RowHeader& row = header.rows[row_index];
        INFO("row=" << row_index << " time_right=" << row.time_right
                    << " header_right=" << row.header_right);
        CHECK(row.clef_explicit);
        CHECK(row.time_explicit);
        CHECK(row.beats == 4);
        CHECK(row.beat_type == 4);
        // 拍号字形右缘约 142 前；拍号区域探测不得把首音符干（x≈168..171）算进来。
        CHECK(row.time_right < first_note_x0);
        // 多 staff 不再用墨块并串 fallback 扩 header_right（fallback 会把首音并进串）。
        CHECK(row.header_right < first_note_x0);
    }

    std::vector<common::Rect> boxes = {common::Rect{60, 55, 380, 250}};
    const common::Rect content{60, 55, 380, 250};
    skeleton::SkeletonResult result;
    const detail::HeaderCut cut = detail::cut_system_header(
        gray, core, header, boxes, content, kCut, skeleton::SkeletonThresholds{}, result);
    REQUIRE(cut.row_cut_x.size() == 2);
    INFO("row_cut_x=" << cut.row_cut_x[0] << "," << cut.row_cut_x[1]);
    for (const int row_cut : cut.row_cut_x) {
        CHECK(row_cut > 0);
        CHECK(row_cut > header.rows[0].clef_key_right);
        CHECK(row_cut < first_note_x0);
    }
    CHECK(cut.header_clipped);
}

TEST_CASE("header cut: 谱线估计偏移留下整行残墨时，多 staff 底行仍能切 header",
          "[skeleton][header-cut]") {
    detail::Gray gray = aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
    const std::vector<float> treble = treble_lines();
    const std::vector<float> bass = bass_lines();
    draw_staff(gray, treble);
    // 底行第 4 线实际墨迹 259..262（4px 粗），而骨架行线值 257：±2 的 line mask 只盖到 259，
    // 260..262 成为贯穿整行的残墨；旧 safe_header_cut 因此认为每一列都有墨 → 返回 0 不切。
    for (const int y : {200, 219, 238}) {
        for (int x = 60; x < 460; ++x) {
            aiaomr::skeleton::test_support::plot(gray, x, y, kInk);
        }
    }
    for (int y = 259; y <= 262; ++y) {
        for (int x = 60; x < 460; ++x) {
            aiaomr::skeleton::test_support::plot(gray, x, y, kInk);
        }
    }
    for (int x = 60; x < 460; ++x) {
        aiaomr::skeleton::test_support::plot(gray, x, 276, kInk);
    }
    detail::SystemCore core = make_core();
    detail::SystemHeader header;
    for (int row_index = 0; row_index < 2; ++row_index) {
        detail::RowHeader row;
        row.kind = common::RowKind::kStaff;
        row.row_index = row_index;
        row.header_right = 150;
        header.rows.push_back(row);
    }
    std::vector<common::Rect> boxes = {common::Rect{60, 55, 380, 250}};
    const common::Rect content{60, 55, 380, 250};
    skeleton::SkeletonResult result;
    const detail::HeaderCut cut = detail::cut_system_header(
        gray, core, header, boxes, content, kCut, skeleton::SkeletonThresholds{}, result);
    REQUIRE(cut.row_cut_x.size() == 2);
    INFO("row_cut_x=" << cut.row_cut_x[0] << "," << cut.row_cut_x[1]);
    CHECK(cut.row_cut_x[0] == 150);
    CHECK(cut.row_cut_x[1] == 150);
    CHECK(cut.header_clipped);
}

TEST_CASE("header cut: 短 last-system 的整行残墨按系统 x 范围算覆盖率", "[skeleton][header-cut]") {
    detail::Gray gray = aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
    const std::vector<float> treble = treble_lines();
    draw_staff(gray, treble);
    // 底行谱线 + 4px 残墨只画到 x=200（短系统），整页 content 仍宽到 440：按整页算残墨行覆盖率
    // 不足 80% → 不 mask → 每列有墨 → 不切；按系统 x 范围算 → mask → 切线成立。
    for (const int y : {200, 219, 238}) {
        for (int x = 60; x < 200; ++x) {
            aiaomr::skeleton::test_support::plot(gray, x, y, kInk);
        }
    }
    for (int y = 259; y <= 262; ++y) {
        for (int x = 60; x < 200; ++x) {
            aiaomr::skeleton::test_support::plot(gray, x, y, kInk);
        }
    }
    for (int x = 60; x < 200; ++x) {
        aiaomr::skeleton::test_support::plot(gray, x, 276, kInk);
    }
    detail::SystemCore core = make_core();
    detail::SystemHeader header;
    for (int row_index = 0; row_index < 2; ++row_index) {
        detail::RowHeader row;
        row.kind = common::RowKind::kStaff;
        row.row_index = row_index;
        row.header_right = 150;
        header.rows.push_back(row);
    }
    std::vector<common::Rect> boxes = {common::Rect{60, 55, 140, 250}}; // 短系统：x 60..200
    const common::Rect content{60, 55, 380, 250};                       // 整页 content：x 60..440
    skeleton::SkeletonResult result;
    const detail::HeaderCut cut = detail::cut_system_header(
        gray, core, header, boxes, content, kCut, skeleton::SkeletonThresholds{}, result);
    REQUIRE(cut.row_cut_x.size() == 2);
    INFO("row_cut_x=" << cut.row_cut_x[0] << "," << cut.row_cut_x[1]);
    CHECK(cut.row_cut_x[1] == 150);
    CHECK(cut.header_clipped);
}
