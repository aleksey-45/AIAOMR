#include "catch_amalgamated.hpp"

#include <algorithm>
#include <optional>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../../system/cut.hpp"

namespace {

using aiaomr::common::Image;
using aiaomr::common::Rect;
using aiaomr::common::RowDisposition;
using aiaomr::common::RowKind;
using aiaomr::purify::PurifiedPage;
using aiaomr::purify::RowCrop;
using aiaomr::purify::RowLine;
using aiaomr::purify::ScoreSystem;
using aiaomr::purify::detail::cut_row_ownership;

Image blank_rgb(int width, int height) {
    Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(image.byte_size(), 255);
    return image;
}

void paint_rect(Image& image, int x0, int y0, int x1, int y1) {
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            if (x < 0 || y < 0 || x >= image.width || y >= image.height) {
                continue;
            }
            uint8_t* p = image.pixel(x, y);
            p[0] = 0;
            p[1] = 0;
            p[2] = 0;
        }
    }
}

void paint_staff(Image& image, int top, int spacing, int x0, int x1) {
    for (int line = 0; line < 5; ++line) {
        paint_rect(image, x0, top + line * spacing, x1, top + line * spacing);
    }
}

void paint_tab(Image& image, int top, int spacing, int x0, int x1) {
    for (int line = 0; line < 4; ++line) {
        paint_rect(image, x0, top + line * spacing, x1, top + line * spacing);
    }
}

// 从 page 坐标读 crop 像素；crop 的 box 之外视为不存在（返回 false）。
bool crop_at(const RowCrop& crop, int page_x, int page_y, bool& white, bool& dark) {
    if (page_x < crop.box.x || page_x >= crop.box.x1() || page_y < crop.box.y ||
        page_y >= crop.box.y1()) {
        return false;
    }
    const int lx = page_x - crop.box.x;
    const int ly = page_y - crop.box.y;
    const uint8_t* p = crop.image.pixel(lx, ly);
    white = p[0] == 255 && p[1] == 255 && p[2] == 255;
    dark = p[0] < 128 && p[1] < 128 && p[2] < 128;
    return true;
}

// 两 staff 的紧凑 gap 页：上行低音(63..74)、下行高音(76..119) 仅隔 1 行白；共享小节线
// 150（单条连续 run 贯穿两行）；170 是两行各自对齐的竖段（旧判据按 run 并集会误判为
// shared barline）；190 每行一条独立竖段（同样不是 shared barline）；gap 中 6 个 soap 块
// 模拟歌词（应被标为 decoration）。
PurifiedPage tight_gap_page() {
    PurifiedPage page;
    page.index = 0;
    page.image = blank_rgb(240, 180);
    paint_staff(page.image, 20, 10, 20, 220);
    paint_staff(page.image, 120, 10, 20, 220);
    // 上行低音（低于 staff A 底 60）：notehead 80..92/64..74 + 上行 stem 90..92/42..74
    paint_rect(page.image, 80, 64, 92, 74);
    paint_rect(page.image, 90, 42, 92, 74);
    // 下行高音（高于 staff B 顶 120）：notehead 120..132/76..86 + 下行 stem 130..132/76..122
    paint_rect(page.image, 120, 76, 132, 86);
    paint_rect(page.image, 130, 76, 132, 122);
    // 6 个实心 glyph（密集基线带歌词）
    for (int k = 0; k < 6; ++k) {
        paint_rect(page.image, 30 + 12 * k, 90, 37 + 12 * k, 97);
    }
    // 小节线：150 连续（跨两行共享 run），190 分 run（每行一条）
    paint_rect(page.image, 150, 20, 150, 160);
    paint_rect(page.image, 190, 20, 190, 60);
    paint_rect(page.image, 190, 120, 190, 160);
    // 两行各自对齐的竖段（如上下谱表符干）：x=170，上段只覆盖行 A、下段只覆盖行 B，
    // 中间 gap 断开；不能拼成 shared barline。
    paint_rect(page.image, 170, 20, 170, 74);
    paint_rect(page.image, 170, 112, 170, 160);

    ScoreSystem system;
    system.index = 1;
    system.page = 0;
    system.band = Rect{0, 0, 240, 180};
    system.core = Rect{0, 20, 240, 141};
    system.deg = 10.0f;
    RowLine a;
    a.kind = RowKind::kStaff;
    a.lines = {20.0f, 30.0f, 40.0f, 50.0f, 60.0f};
    a.instrument = aiaomr::common::Instrument::kUnknown;
    a.track = "gtr-a";
    RowLine b;
    b.kind = RowKind::kStaff;
    b.lines = {120.0f, 130.0f, 140.0f, 150.0f, 160.0f};
    b.instrument = aiaomr::common::Instrument::kUnknown;
    b.track = "gtr-b";
    system.rows = {a, b};
    page.systems = {system};
    return page;
}

// 大谱表：左侧 header brace（谱线起点之外）、右侧页边装饰（谱线终点之外）、gap 中未决
// shared 兜底块；两行 own ink 不跨行间中点（row0 低音在 gap 上半、row1 高音在下半）。
PurifiedPage grand_staff_brace_page() {
    PurifiedPage page;
    page.index = 0;
    page.image = blank_rgb(240, 220);
    paint_staff(page.image, 30, 10, 20, 220);
    paint_staff(page.image, 130, 10, 20, 220);
    // row0：普通 note + 上方 stem；gap 上半低音 note。
    paint_rect(page.image, 50, 44, 62, 54);
    paint_rect(page.image, 60, 24, 62, 54);
    paint_rect(page.image, 110, 74, 122, 84);
    // row1：gap 下半高音 note；普通 note + 下方 stem。
    paint_rect(page.image, 100, 116, 112, 127);
    paint_rect(page.image, 60, 144, 72, 154);
    paint_rect(page.image, 70, 144, 72, 184);
    // 真共享小节线 x=200：单条连续竖 run 贯穿两行。
    paint_rect(page.image, 199, 30, 201, 170);
    // 左侧 header/brace：x < 谱线起点 20，跨两行（旧路径会被当成 shared 并扩两行 y）。
    for (int y = 10; y <= 190; ++y) {
        const int x = 4 + (y - 10) * 8 / 180;
        paint_rect(page.image, x - 1, y, x + 1, y);
    }
    // 右侧页边装饰：x > 谱线终点 220，跨两行；同样在内容窗之外，不参与归属。
    for (int y = 20; y <= 190; ++y) {
        const int x = 232 + (y - 20) * 6 / 170;
        paint_rect(page.image, x - 1, y, x + 1, y);
    }
    // 未决 gap ink（无 core、无近邻锚）：x=150..180,y=80..120；兜底 shared，但只能按行 y
    // 切片（上/下半各归最近行），不能把整段 bbox 复制给相邻两行。
    paint_rect(page.image, 150, 80, 180, 120);
    ScoreSystem system;
    system.index = 1;
    system.page = 0;
    system.band = Rect{0, 0, 240, 220};
    system.core = Rect{0, 30, 240, 141};
    system.deg = 10.0f;
    RowLine a;
    a.kind = RowKind::kStaff;
    a.lines = {30.0f, 40.0f, 50.0f, 60.0f, 70.0f};
    a.instrument = aiaomr::common::Instrument::kPiano;
    a.track = "rh";
    RowLine b;
    b.kind = RowKind::kStaff;
    b.lines = {130.0f, 140.0f, 150.0f, 160.0f, 170.0f};
    b.instrument = aiaomr::common::Instrument::kPiano;
    b.track = "lh";
    system.rows = {a, b};
    page.systems = {system};
    return page;
}

// 3 staff 行（中间 kDrop）+ kNumber 行：kDrop 参与归属后从 rows 移除，mark_rows 重映射。
PurifiedPage kdrop_page() {
    PurifiedPage page;
    page.index = 0;
    page.image = blank_rgb(240, 240);
    paint_staff(page.image, 20, 10, 20, 220);
    paint_staff(page.image, 90, 10, 20, 220);
    paint_staff(page.image, 160, 10, 20, 220);
    paint_rect(page.image, 50, 35, 62, 45);     // staff A 上的 note
    paint_rect(page.image, 100, 100, 112, 110); // kDrop staff C 上的 note
    paint_rect(page.image, 170, 175, 182, 185); // staff B 上的 note
    ScoreSystem system;
    system.index = 1;
    system.page = 0;
    system.band = Rect{0, 0, 240, 240};
    system.deg = 10.0f;
    RowLine a;
    a.kind = RowKind::kStaff;
    a.lines = {20.0f, 30.0f, 40.0f, 50.0f, 60.0f};
    a.instrument = aiaomr::common::Instrument::kPiano;
    a.track = "keys-rh";
    a.transpose_semitones = -12;
    RowLine c;
    c.kind = RowKind::kStaff;
    c.lines = {90.0f, 100.0f, 110.0f, 120.0f, 130.0f};
    c.disposition = RowDisposition::kDrop;
    RowLine number;
    number.kind = RowKind::kNumber;
    number.target = true; // 元数据必须原样保留（T15 忽略 number）
    RowLine b;
    b.kind = RowKind::kStaff;
    b.lines = {160.0f, 170.0f, 180.0f, 190.0f, 200.0f};
    b.track = "keys-lh";
    system.rows = {a, c, number, b};
    system.mark_rows = {2};
    page.systems = {system};
    return page;
}

} // namespace

TEST_CASE("T14 cut: tight two-staff gap keeps own low/high ink and excludes foreign ink") {
    PurifiedPage page = tight_gap_page();
    cut_row_ownership(page);
    REQUIRE(page.systems.size() == 1);
    ScoreSystem& system = page.systems[0];
    REQUIRE(system.rows.size() == 2);
    REQUIRE(system.rows[0].crop.has_value());
    REQUIRE(system.rows[1].crop.has_value());
    const RowCrop& ca = *system.rows[0].crop;
    const RowCrop& cb = *system.rows[1].crop;

    // box 宽度/行线语义：page 坐标 lines 不变；crop.lines 相对 crop image。
    CHECK(ca.box.x == 0);
    CHECK(ca.box.width == 240);
    CHECK(cb.box.x == 0);
    CHECK(cb.box.width == 240);
    CHECK(ca.image.width == 240);
    CHECK(cb.image.width == 240);
    REQUIRE(ca.lines.size() == 5);
    REQUIRE(cb.lines.size() == 5);
    CHECK(ca.lines[0] == Catch::Approx(system.rows[0].lines[0] - ca.box.y));
    CHECK(ca.lines[4] == Catch::Approx(system.rows[0].lines[4] - ca.box.y));
    CHECK(cb.lines[0] == Catch::Approx(system.rows[1].lines[0] - cb.box.y));
    CHECK(system.rows[0].lines[0] == 20.0f);
    CHECK(system.rows[1].lines[4] == 160.0f);

    // 本行低音在 A crop，不在 B；本行高音在 B crop，不在 A。
    bool white = false, dark = false;
    REQUIRE(crop_at(ca, 86, 68, white, dark));
    CHECK(dark);
    if (crop_at(cb, 86, 68, white, dark)) {
        CHECK(white);
    }
    REQUIRE(crop_at(cb, 126, 82, white, dark));
    CHECK(dark);
    if (crop_at(ca, 126, 82, white, dark)) {
        CHECK(white);
    }
    // 低音 stem 超出 / 高音 stem 超出都不串行：A 的 76..119 区域在 A crop 之外或无墨。
    for (int y = 78; y <= 118; y += 5) {
        if (crop_at(ca, 131, y, white, dark)) {
            CHECK(white);
        }
    }

    // 歌词（6 glyph 密集基线带）不进任何行。
    for (int k = 0; k < 6; ++k) {
        const int x = 33 + 12 * k;
        if (crop_at(ca, x, 93, white, dark)) {
            CHECK(white);
        }
        REQUIRE(crop_at(cb, x, 93, white, dark));
        CHECK(white);
    }

    // 共享小节线：150 连续 run 在各自行 band 内都必须保留；170（两行对齐竖段）与 190
    // （每行独立竖段）都不是单条贯穿 run，不能进 shared_barlines。
    REQUIRE(crop_at(ca, 150, 40, white, dark));
    CHECK(dark);
    REQUIRE(crop_at(cb, 150, 140, white, dark));
    CHECK(dark);
    REQUIRE(crop_at(ca, 190, 40, white, dark));
    CHECK(dark);
    REQUIRE(crop_at(cb, 190, 140, white, dark));
    CHECK(dark);
    CHECK((system.shared_barlines == std::vector<int>{150}));
    for (const int x : {170, 190}) {
        CHECK(std::find(system.shared_barlines.begin(), system.shared_barlines.end(), x) ==
              system.shared_barlines.end());
    }
    // 对齐竖段之间（gap 中 y=93）不得连成竖线：两行 crop 都不含该 x 的暗像素。
    for (int y = 76; y <= 110; y += 6) {
        if (crop_at(ca, 170, y, white, dark)) {
            CHECK(white);
        }
        if (crop_at(cb, 170, y, white, dark)) {
            CHECK(white);
        }
    }
    // 两行各自的竖段 ink 仍保留在本行 crop（非谱线行 y=45 / y=145）。
    REQUIRE(crop_at(ca, 170, 45, white, dark));
    CHECK(dark);
    REQUIRE(crop_at(cb, 170, 145, white, dark));
    CHECK(dark);

    // staff 线保留在本行 crop（line band 内）。
    REQUIRE(crop_at(ca, 40, 20, white, dark));
    CHECK(dark);
    REQUIRE(crop_at(ca, 40, 60, white, dark));
    CHECK(dark);
    REQUIRE(crop_at(cb, 40, 120, white, dark));
    CHECK(dark);
    REQUIRE(crop_at(cb, 40, 160, white, dark));
    CHECK(dark);
    // 他行 staff 线不在本行 crop 中（A crop 不覆盖 y=120）。
    CHECK(ca.box.y1() <= 100);
    CHECK(cb.box.y >= 70);
    CHECK(system.rows[0].track.has_value());
    CHECK(*system.rows[0].track == "gtr-a");
    CHECK(*system.rows[1].track == "gtr-b");
}

TEST_CASE("T14 cut: brace/header and tall shared component cannot expand row crops across rows") {
    PurifiedPage page = grand_staff_brace_page();
    cut_row_ownership(page);
    REQUIRE(page.systems.size() == 1);
    ScoreSystem& system = page.systems[0];
    REQUIRE(system.rows.size() == 2);
    REQUIRE(system.rows[0].crop.has_value());
    REQUIRE(system.rows[1].crop.has_value());
    const RowCrop& ca = *system.rows[0].crop;
    const RowCrop& cb = *system.rows[1].crop;

    // 行 crop 不重叠：兜底 shared 块按行 y 切片，row0 上界只到行间中点，row1 从切分点
    // 下方开始（不是整 system）；左/右页边装饰在内容窗外，不扩界。
    CHECK(ca.box.y1() <= cb.box.y);
    CHECK(ca.box.y == 23);     // own stem top 24 - 1；左侧 brace y=10 不扩界
    CHECK(cb.box.y1() == 186); // own stem bottom 184 + 2；左/右装饰 y=190 不扩界
    CHECK(ca.image.height == ca.box.height);
    CHECK(cb.image.height == cb.box.height);

    bool white = false, dark = false;
    // 本行音符保留：row0 普通/低音 note、row1 高音/普通 note。
    REQUIRE(crop_at(ca, 56, 49, white, dark));
    CHECK(dark);
    REQUIRE(crop_at(ca, 116, 79, white, dark));
    CHECK(dark);
    REQUIRE(crop_at(cb, 106, 121, white, dark));
    CHECK(dark);
    REQUIRE(crop_at(cb, 66, 149, white, dark));
    CHECK(dark);
    // 他行 own note 不在本行 crop（box 外）。
    CHECK_FALSE(crop_at(ca, 106, 121, white, dark));
    CHECK_FALSE(crop_at(cb, 116, 79, white, dark));

    // 左侧 brace/header 在谱线起点 20 之外：不进任何行 crop。
    REQUIRE(crop_at(ca, 8, 90, white, dark));
    CHECK(white);
    REQUIRE(crop_at(cb, 10, 140, white, dark));
    CHECK(white);

    // 右侧页边装饰在谱线终点 220 之外：同样不进任何行 crop。
    REQUIRE(crop_at(ca, 234, 100, white, dark));
    CHECK(white);
    REQUIRE(crop_at(cb, 236, 150, white, dark));
    CHECK(white);

    // gap 中未决 shared 兜底块按行 y 切片：上半只进 row0、下半只进 row1（不整段复制）。
    REQUIRE(crop_at(ca, 165, 90, white, dark));
    CHECK(dark);
    REQUIRE(crop_at(cb, 165, 110, white, dark));
    CHECK(dark);
    CHECK_FALSE(crop_at(ca, 165, 110, white, dark));
    CHECK_FALSE(crop_at(cb, 165, 90, white, dark));

    // 真共享小节线（x=200 单条连续 run 贯穿两行）仍被检出并按行保留。
    CHECK((system.shared_barlines == std::vector<int>{200}));
    REQUIRE(crop_at(ca, 200, 45, white, dark));
    CHECK(dark);
    REQUIRE(crop_at(cb, 200, 145, white, dark));
    CHECK(dark);
}

TEST_CASE("T14 cut: kDrop row participates then is removed; kept order/metadata/lines stay") {
    PurifiedPage page = kdrop_page();
    cut_row_ownership(page);
    REQUIRE(page.systems.size() == 1);
    ScoreSystem& system = page.systems[0];
    // rows: A(keep), C(drop), number(keep), B(keep) -> A, number, B
    REQUIRE(system.rows.size() == 3);
    CHECK(system.rows[0].kind == RowKind::kStaff);
    CHECK(system.rows[1].kind == RowKind::kNumber);
    CHECK(system.rows[2].kind == RowKind::kStaff);
    CHECK(system.rows[0].disposition == RowDisposition::kKeep);
    CHECK(system.rows[2].disposition == RowDisposition::kKeep);
    CHECK(system.rows[0].instrument == aiaomr::common::Instrument::kPiano);
    CHECK(system.rows[0].track.has_value());
    CHECK(*system.rows[0].track == "keys-rh");
    CHECK(system.rows[0].transpose_semitones.has_value());
    CHECK(*system.rows[0].transpose_semitones == -12);
    CHECK(system.rows[2].track.has_value());
    CHECK(*system.rows[2].track == "keys-lh");
    CHECK((system.rows[0].lines == std::vector<float>{20.0f, 30.0f, 40.0f, 50.0f, 60.0f}));
    CHECK((system.rows[2].lines == std::vector<float>{160.0f, 170.0f, 180.0f, 190.0f, 200.0f}));
    CHECK((system.mark_rows == std::vector<int>{1}));

    REQUIRE(system.rows[0].crop.has_value());
    CHECK_FALSE(system.rows[1].crop.has_value());
    REQUIRE(system.rows[2].crop.has_value());
    const RowCrop& ca = *system.rows[0].crop;
    const RowCrop& cb = *system.rows[2].crop;

    bool white = false, dark = false;
    REQUIRE(crop_at(ca, 56, 38, white, dark));
    CHECK(dark);
    REQUIRE(crop_at(cb, 176, 178, white, dark));
    CHECK(dark);
    // kDrop staff C 的 note 不进入任何 kept 行 crop（含 bbox 范围也不覆盖）。
    if (crop_at(ca, 106, 104, white, dark)) {
        CHECK(white);
    }
    if (crop_at(cb, 106, 104, white, dark)) {
        CHECK(white);
    }
    CHECK(ca.box.y1() <= 90);
    CHECK(cb.box.y >= 140);
    CHECK(system.shared_barlines.empty());
}

TEST_CASE("T14 cut: legacy single staff + TAB is untouched (no crop, same rows/lines)") {
    PurifiedPage page;
    page.index = 0;
    page.image = blank_rgb(200, 140);
    paint_staff(page.image, 10, 8, 10, 190);
    paint_tab(page.image, 70, 12, 10, 190);
    ScoreSystem system;
    system.index = 1;
    system.band = Rect{0, 0, 200, 140};
    system.deg = 8.0f;
    RowLine staff;
    staff.kind = RowKind::kStaff;
    staff.lines = {10.0f, 18.0f, 26.0f, 34.0f, 42.0f};
    RowLine tab;
    tab.kind = RowKind::kTab;
    tab.lines = {70.0f, 82.0f, 94.0f, 106.0f};
    system.rows = {staff, tab};
    page.systems = {system};
    cut_row_ownership(page);
    REQUIRE(page.systems[0].rows.size() == 2);
    CHECK(page.systems[0].rows[0].kind == RowKind::kStaff);
    CHECK(page.systems[0].rows[1].kind == RowKind::kTab);
    CHECK_FALSE(page.systems[0].rows[0].crop.has_value());
    CHECK_FALSE(page.systems[0].rows[1].crop.has_value());
    CHECK(page.systems[0].shared_barlines.empty());
    CHECK((page.systems[0].rows[0].lines == std::vector<float>{10.0f, 18.0f, 26.0f, 34.0f, 42.0f}));
    CHECK((page.systems[0].rows[1].lines == std::vector<float>{70.0f, 82.0f, 94.0f, 106.0f}));

    // legacy 中的 kDrop（如丢弃的 TAB）仍必须移除；不因单 staff 而残留。
    PurifiedPage drop_page = page;
    drop_page.systems[0].rows[1].disposition = RowDisposition::kDrop;
    cut_row_ownership(drop_page);
    REQUIRE(drop_page.systems[0].rows.size() == 1);
    CHECK(drop_page.systems[0].rows[0].kind == RowKind::kStaff);
    CHECK_FALSE(drop_page.systems[0].rows[0].crop.has_value());
}

TEST_CASE("S34 cut: 兜底 shared 块的每个像素至少出现在一行 crop（半开边界）",
          "[purify][row_ownership][band]") {
    PurifiedPage page = grand_staff_brace_page();
    cut_row_ownership(page);
    ScoreSystem& system = page.systems[0];
    REQUIRE(system.rows[0].crop.has_value());
    REQUIRE(system.rows[1].crop.has_value());
    const RowCrop& ca = *system.rows[0].crop;
    const RowCrop& cb = *system.rows[1].crop;
    // 未决 gap ink：x=150..180, y=80..120。回归：shared_band 此前上行 hi=mid-1、下行 lo=mid+2，
    // 切分点两行不属于任何行，兜底块像素会整行丢失。
    int missing = 0;
    for (int y = 80; y <= 120; ++y) {
        for (int x = 150; x <= 180; ++x) {
            bool white_a = false;
            bool dark_a = false;
            bool white_b = false;
            bool dark_b = false;
            const bool in_a = crop_at(ca, x, y, white_a, dark_a) && dark_a;
            const bool in_b = crop_at(cb, x, y, white_b, dark_b) && dark_b;
            if (!in_a && !in_b) {
                ++missing;
            }
        }
    }
    CHECK(missing == 0);
}
