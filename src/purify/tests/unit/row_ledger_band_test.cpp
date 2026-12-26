// 行归属工作窗扩展到 band 外：只收与 band 内 ink 相交/连续的 own low/high 加线音符，不吞
// 与 band 分离的括线/踏板/下一系统编号/上一系统残墨。
// 已知限制（D4）：与 band 无连通的 band 外加线音符（如无符干全音符）同样按装饰处理、不进裁片
// （本 fixture 的加线音符都带伸入 band 的符干/梁，因此与 band 连通）。
#include "catch_amalgamated.hpp"

#include <optional>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../../system/cut.hpp"

namespace {

using aiaomr::common::Image;
using aiaomr::common::Rect;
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

bool crop_at(const RowCrop& crop, int page_x, int page_y, bool& dark) {
    if (page_x < crop.box.x || page_x >= crop.box.x1() || page_y < crop.box.y ||
        page_y >= crop.box.y1()) {
        return false;
    }
    const int lx = page_x - crop.box.x;
    const int ly = page_y - crop.box.y;
    const uint8_t* p = crop.image.pixel(lx, ly);
    dark = p[0] < 128 && p[1] < 128 && p[2] < 128;
    return true;
}

// 两 staff 页：band [28,194)；row0 五线 40..80 + 上方加线高音（伸到 y=8，band 顶 28 之外）；
// row1 五线 140..180 + 下方加线低音（符头 y194..206、ledger y200，band 底 194 之外，符干/梁
// 从 band 内连出）。band 下方另有分离的力度字样/全宽括线/下一系统编号，上方有分离残墨，
// 都在工作窗内但完全不触原 band，必须被 own-ink 过滤掉，不得撑大行裁片。
PurifiedPage ledger_page() {
    PurifiedPage page;
    page.index = 0;
    page.image = blank_rgb(300, 280);
    paint_staff(page.image, 40, 10, 20, 280);
    paint_staff(page.image, 140, 10, 20, 280);
    // 共享小节线（跨两行连续竖 run）。
    paint_rect(page.image, 270, 40, 270, 180);

    // row1 下方 own ink：两个带加线的低音（2 spaces below）+ 上伸符干 + 梁。
    paint_rect(page.image, 70, 194, 82, 206); // 低音头 A
    paint_rect(page.image, 66, 200, 86, 200); // ledger A（与符头重叠=同一 component）
    paint_rect(page.image, 81, 132, 82, 206); // stem A（穿过 row1 五线并从 band 底连出）
    paint_rect(page.image, 110, 194, 122, 206);
    paint_rect(page.image, 106, 200, 126, 200);
    paint_rect(page.image, 121, 132, 122, 206);
    paint_rect(page.image, 81, 132, 122, 135); // 梁 A/B（band 内）

    // row0 上方 own ink：高音加线符头（y8..21，高过 band 顶 28）+ 下伸符干进入五线。
    paint_rect(page.image, 190, 8, 202, 21);
    paint_rect(page.image, 186, 10, 206, 10); // ledger
    paint_rect(page.image, 186, 20, 206, 20); // ledger
    paint_rect(page.image, 201, 8, 202, 60);  // stem（穿过 row0 五线）

    // 与 band 分离的装饰/邻系统 ink（全在工作窗 wy0..wy1 内）：
    paint_rect(page.image, 30, 2, 42, 8);       // 上一系统/标题残墨
    paint_rect(page.image, 150, 214, 162, 224); // 力度字样（距低音 8 行但不连通）
    paint_rect(page.image, 24, 232, 276, 236);  // 全宽括线/踏板
    paint_rect(page.image, 24, 228, 26, 236);   // 括线左 tick
    paint_rect(page.image, 274, 228, 276, 236); // 括线右 tick
    paint_rect(page.image, 24, 246, 38, 254);   // 下一系统编号

    ScoreSystem system;
    system.index = 1;
    system.page = 0;
    system.band = Rect{0, 28, 300, 166}; // y 28..194
    system.core = Rect{0, 40, 300, 141};
    system.deg = 10.0f;
    RowLine a;
    a.kind = RowKind::kStaff;
    a.lines = {40.0f, 50.0f, 60.0f, 70.0f, 80.0f};
    a.instrument = aiaomr::common::Instrument::kPiano;
    a.track = "rh";
    RowLine b;
    b.kind = RowKind::kStaff;
    b.lines = {140.0f, 150.0f, 160.0f, 170.0f, 180.0f};
    b.instrument = aiaomr::common::Instrument::kPiano;
    b.track = "lh";
    system.rows = {a, b};
    page.systems = {system};
    return page;
}

} // namespace

TEST_CASE("purify row_ownership: band 外 own 加线音符随连通分量入行，分离装饰不入行",
          "[purify][row_ownership][task-14]") {
    PurifiedPage page = ledger_page();
    cut_row_ownership(page);
    REQUIRE(page.systems.size() == 1);
    const ScoreSystem& system = page.systems[0];
    REQUIRE(system.rows.size() == 2);
    REQUIRE(system.rows[0].crop.has_value());
    REQUIRE(system.rows[1].crop.has_value());
    const RowCrop& top = *system.rows[0].crop;
    const RowCrop& bottom = *system.rows[1].crop;

    // 高音加线头（band 顶 28 之上）完整进入 row0 裁片。
    CHECK(top.box.y < 28);
    CHECK(top.box.y <= 10);
    bool dark = false;
    CHECK(crop_at(top, 196, 12, dark));
    CHECK(dark);
    CHECK(crop_at(top, 192, 10, dark));
    CHECK(dark);

    // 低音加线头/ledger（band 底 194 之下）完整进入 row1 裁片。
    CHECK(bottom.box.y1() > 194);
    CHECK(bottom.box.y1() >= 207);
    CHECK(bottom.box.y1() <= 212);
    CHECK(crop_at(bottom, 76, 200, dark));
    CHECK(dark);
    CHECK(crop_at(bottom, 74, 205, dark));
    CHECK(dark);
    CHECK(crop_at(bottom, 116, 202, dark));
    CHECK(dark);
    CHECK(crop_at(bottom, 100, 133, dark)); // 梁也在 row1 裁片
    CHECK(dark);
    // 裁片边缘离 band 边留白安全：row0 顶 < band 顶，row1 底 > band 底。
    CHECK(top.box.y1() <= 84);
    CHECK(bottom.box.y <= 131);

    // 分离的力度/全宽括线/下一系统编号/上一系统残墨不得进入任何行裁片。
    CHECK(bottom.box.y1() <= 212); // 力度在 214..224
    bool ignored = false;
    CHECK(!crop_at(bottom, 156, 219, ignored));
    CHECK(!crop_at(bottom, 40, 234, ignored));
    CHECK(!crop_at(bottom, 30, 250, ignored));
    CHECK(!crop_at(top, 36, 4, ignored));
}
