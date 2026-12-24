// task-94：右缘补线基准从“整页内容框右端”改为“系统自身竖线证据右端（两带 run 的 max(last))”的
// 合成页契约。σ15 噪声时 purify 内容框在 page 右侧多留白边（2494→2550）：旧基准 near_right 移过
// 真右小节线（2464..2466@deg17），TAB 带缺右端小节线时无法由 staff 带补回，丢最后一个显示格。
// 小页只锁几何/阈值分支，不改任何阈值；真实语料回归由 root 构建后跑网格。
#include "catch_amalgamated.hpp"

#include <cstdint>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../support.hpp"
#include "../../api/internal.hpp"
#include "../../measure_split_internal.hpp"

namespace common = aiaomr::common;
namespace detail = aiaomr::skeleton::detail;
namespace skeleton = aiaomr::skeleton;
namespace test_support = aiaomr::skeleton::test_support;
namespace purify = aiaomr::purify;

namespace {

constexpr double kCut = 128.0;

void draw_bar(detail::Gray& gray, int x, int width, int y0, int y1, uint8_t ink = 0) {
    for (int xx = x; xx < x + width; ++xx) {
        for (int y = y0; y < y1; ++y) {
            test_support::plot(gray, xx, y, ink);
        }
    }
}

bool is_rect(const common::Rect& rect, int x, int y, int width, int height) {
    return rect.x == x && rect.y == y && rect.width == width && rect.height == height;
}

// σ15 1.00 形态（deg=17）：TAB 带缺 x=2464 的右端小节线，staff 带只画右端 2464..2466；
// 页面/内容框右端在 2550（系统自身右端 2466，右白边 84px ≈ σ15 噪声让内容框多留的白边）。
detail::SystemCore make_wide_margin_system() {
    detail::SystemCore system;
    system.page = 0;
    system.top = 20;
    system.bottom = 240;
    system.deg = 17.0f;
    system.staff_lines = {40.0f, 57.0f, 74.0f, 91.0f, 108.0f};
    skeleton::SystemRow staff;
    staff.kind = skeleton::RowKind::kStaff;
    staff.lines = system.staff_lines;
    system.rows.push_back(staff);
    system.tab_lines = {140.0f, 165.0f, 190.0f, 215.0f};
    skeleton::SystemRow tab;
    tab.kind = skeleton::RowKind::kTab;
    tab.lines = system.tab_lines;
    system.rows.push_back(tab);
    return system;
}

constexpr int kWidePageW = 2550;
constexpr int kWidePageH = 260;

detail::Gray make_wide_margin_page(bool staff_right_barline) {
    detail::Gray gray = test_support::blank_page(kWidePageW, kWidePageH, 255);
    // TAB 带：四条内部/左缘小节线，缺右端 2464。
    for (const int x : {84, 750, 1114, 1567, 2014}) {
        draw_bar(gray, x, 3, 138, 218); // tab_top=round(140)-2=138，tab_bottom=round(215)+3=218
    }
    // staff 带：内部线与 TAB 对齐；右端小节线可选（模拟“右缘终止小节线只画在 staff 带”）。
    for (const int x : {84, 750, 1114, 1567, 2014}) {
        draw_bar(gray, x, 3, 38, 111); // staff_top=round(40)-2=38，staff_bottom=round(108)+3=111
    }
    if (staff_right_barline) {
        draw_bar(gray, 2464, 3, 38, 111);
    }
    return gray;
}

std::vector<common::Rect> boxes_of(const detail::Gray& gray, const detail::SystemCore& system,
                                   std::vector<skeleton::SkeletonWarning>& warnings,
                                   const common::Rect& content) {
    return detail::find_measure_boxes(gray, system, content, kCut, warnings, {});
}

} // namespace

TEST_CASE("T15 split: multi-staff 共享小节线补入整带扫描（起始线/brace-only 两形态）",
          "[skeleton][split][target]") {
    detail::SystemCore system;
    system.deg = 17.0f;
    system.top = 20;
    system.bottom = 240;
    system.staff_lines = {40.0f, 57.0f, 74.0f, 91.0f, 108.0f};
    skeleton::SystemRow upper;
    upper.kind = skeleton::RowKind::kStaff;
    upper.lines = system.staff_lines;
    skeleton::SystemRow lower;
    lower.kind = skeleton::RowKind::kStaff;
    lower.lines = {150.0f, 167.0f, 184.0f, 201.0f, 218.0f};
    system.rows = {upper, lower};

    const common::Rect content{0, 0, 800, 260};
    const std::vector<int> shared{150, 300, 520, 700};
    {
        // 只有贯穿整组谱带的起始线（整带 0.90 扫描唯一能看到的 run）+ T14 内部/末线。
        detail::Gray gray = test_support::blank_page(800, 260, 255);
        draw_bar(gray, 20, 3, 38, 211);
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes =
            detail::find_measure_boxes(gray, system, content, kCut, warnings, {}, &shared);
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 4);
        CHECK(is_rect(boxes[0], 21, 20, 129, 220));
        CHECK(is_rect(boxes[1], 150, 20, 150, 220));
        CHECK(is_rect(boxes[2], 300, 20, 220, 220));
        CHECK(is_rect(boxes[3], 520, 20, 180, 220));
    }
    {
        // p12 形态：没有起始 run（brace 未入扫描）→ 用 x0 补左界，不丢首格。
        const detail::Gray gray = test_support::blank_page(800, 260, 255);
        const std::vector<int> interior{100, 260, 480};
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes =
            detail::find_measure_boxes(gray, system, content, kCut, warnings, {}, &interior);
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 3);
        CHECK(is_rect(boxes[0], 0, 20, 100, 220));
        CHECK(is_rect(boxes[1], 100, 20, 160, 220));
        CHECK(is_rect(boxes[2], 260, 20, 220, 220));
    }
}

TEST_CASE("T15 split: shared_barlines 落在 header 区（如 4/4 竖笔）被丢弃",
          "[skeleton][split][target]") {
    detail::SystemCore system;
    system.deg = 17.0f;
    system.top = 20;
    system.bottom = 240;
    system.staff_lines = {40.0f, 57.0f, 74.0f, 91.0f, 108.0f};
    skeleton::SystemRow upper;
    upper.kind = skeleton::RowKind::kStaff;
    upper.lines = system.staff_lines;
    skeleton::SystemRow lower;
    lower.kind = skeleton::RowKind::kStaff;
    lower.lines = {150.0f, 167.0f, 184.0f, 201.0f, 218.0f};
    system.rows = {upper, lower};

    detail::Gray gray = test_support::blank_page(1600, 260, 255);
    draw_bar(gray, 20, 3, 38, 211);
    detail::SystemPlan plan;
    plan.consumed.core = system;
    // 80 是 header 区内的拍号竖笔（<= header_right=100，必须丢弃）；200/500/900/1400 是真小节线。
    plan.consumed.shared_barlines = {80, 200, 500, 900, 1400};
    purify::PurifiedPage purified;
    detail::PageRuntime page;
    page.page = &purified;
    page.gray = gray;
    page.content = common::Rect{0, 0, 1600, 260};
    page.cut = kCut;
    skeleton::SkeletonOptions options;
    skeleton::SkeletonResult result;
    detail::SystemHeader header;
    detail::RowHeader row;
    row.kind = skeleton::RowKind::kStaff;
    row.row_index = 0;
    row.header_right = 100;
    header.rows.push_back(row);
    detail::ensure_plan_boxes(plan, page, options, result, header);
    CHECK(result.warnings.empty());
    REQUIRE(plan.boxes.size() == 4);
    CHECK(is_rect(plan.boxes[0], 21, 20, 179, 220));
    CHECK(is_rect(plan.boxes[1], 200, 20, 300, 220));
    CHECK(is_rect(plan.boxes[2], 500, 20, 400, 220));
    CHECK(is_rect(plan.boxes[3], 900, 20, 500, 220));
}

TEST_CASE("skeleton 切分 helper: 宽右白边下仍按系统自身竖线右端补回 TAB 缺的右小节线",
          "[skeleton][split][task-94]") {
    const detail::SystemCore system = make_wide_margin_system();
    const detail::Gray gray = make_wide_margin_page(/*staff_right_barline=*/true);

    SECTION("整页内容框右端 2550：旧整页基准拒绝 staff 右端 2464，新基准（系统右端 2466）补入") {
        // 旧基准的可复现失败：near_right = 2550 - round(3.5*17) = 2490 > 2464。
        const skeleton::SkeletonThresholds thresholds;
        const auto staff_runs =
            detail::split_staff_band_runs(gray, system, 0, kWidePageW, kCut, thresholds);
        const auto tab = detail::split_tab_band_runs(gray, system, 0, kWidePageW, kCut, thresholds);
        REQUIRE(tab.trusted);
        std::vector<detail::Run> page_anchored = tab.runs;
        detail::split_extend_runs_to_right_edge(page_anchored, staff_runs, kWidePageW, 17.0,
                                                thresholds);
        CHECK(page_anchored.size() == 5); // 只有 TAB 的 5 条；staff 右端 2464 被旧基准拒

        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes =
            boxes_of(gray, system, warnings, common::Rect{0, 0, kWidePageW, kWidePageH});
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 5);
        CHECK(is_rect(boxes[0], 85, 20, 666, 220));
        CHECK(is_rect(boxes[1], 751, 20, 364, 220));
        CHECK(is_rect(boxes[2], 1115, 20, 453, 220));
        CHECK(is_rect(boxes[3], 1568, 20, 447, 220));
        CHECK(is_rect(boxes[4], 2015, 20, 450, 220));
    }

    SECTION("内容框收紧到 2494（与旧 σ8 同宽）：新基准给出同一组 5 框，不依赖页宽") {
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes = boxes_of(gray, system, warnings, common::Rect{0, 0, 2494, kWidePageH});
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 5);
        CHECK(is_rect(boxes[4], 2015, 20, 450, 220));
    }

    SECTION("没有更右的系统竖线锚：宽右白边不越界多切，保持 TAB 带本身的 4 框") {
        const detail::Gray no_anchor = make_wide_margin_page(/*staff_right_barline=*/false);
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes =
            boxes_of(no_anchor, system, warnings, common::Rect{0, 0, kWidePageW, kWidePageH});
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 4);
        CHECK(is_rect(boxes[3], 1568, 20, 447, 220));
        CHECK(boxes.back().x + boxes.back().width == 2015); // 不把末尾推到页边/白边
    }
}

TEST_CASE("skeleton 切分 helper: 不重复补线；远端伪线不补；无更右竖线锚时不补",
          "[skeleton][split][task-94]") {
    const skeleton::SkeletonThresholds thresholds;
    const double deg = 17.0;

    SECTION("TAB 带自带右端小节线（系统右端已在选中带）：不重复补线，仍是 5 框") {
        detail::Gray gray = make_wide_margin_page(/*staff_right_barline=*/true);
        draw_bar(gray, 2464, 3, 138, 218); // TAB 带也有右端 2464..2466
        const detail::SystemCore system = make_wide_margin_system();
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes =
            boxes_of(gray, system, warnings, common::Rect{0, 0, kWidePageW, kWidePageH});
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 5);
        CHECK(is_rect(boxes[4], 2015, 20, 450, 220));
    }

    SECTION("只有 TAB 带有竖线（staff 带无 run）：没有更右锚，不越界多切，保持 4 框") {
        detail::Gray gray = test_support::blank_page(kWidePageW, kWidePageH, 255);
        for (const int x : {84, 750, 1114, 1567, 2014}) {
            draw_bar(gray, x, 3, 138, 218);
        }
        const detail::SystemCore system = make_wide_margin_system();
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes =
            boxes_of(gray, system, warnings, common::Rect{0, 0, kWidePageW, kWidePageH});
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 4);
        CHECK(boxes.back().x + boxes.back().width == 2015);
    }

    SECTION("候选线超出 right_edge+edge_take 时不补（调用方给内容右端时防画面边缘伪线）") {
        // right_edge=2466：near_right=2406、far_right=2466+round(3.5*17)=2526。
        std::vector<detail::Run> runs{{84, 86}, {2014, 2016}};
        const std::vector<detail::Run> near{{2464, 2466}};
        detail::split_extend_runs_to_right_edge(runs, near, /*right_edge=*/2466, deg, thresholds);
        REQUIRE(runs.size() == 3);
        CHECK(runs[2].first == 2464);
        CHECK(runs[2].last == 2466);
        // 2530 > far_right=2526 → 不补；真正贴右端的 2464 仍在（循环继续到它）。
        std::vector<detail::Run> runs2{{84, 86}, {2014, 2016}};
        const std::vector<detail::Run> mixed{{2530, 2532}, {2464, 2466}};
        detail::split_extend_runs_to_right_edge(runs2, mixed, /*right_edge=*/2466, deg, thresholds);
        REQUIRE(runs2.size() == 3);
        CHECK(runs2[2].first == 2464);
        // 只有 far 之外的一条：不补。
        std::vector<detail::Run> runs3{{84, 86}, {2014, 2016}};
        const std::vector<detail::Run> far{{2530, 2532}};
        detail::split_extend_runs_to_right_edge(runs3, far, /*right_edge=*/2466, deg, thresholds);
        CHECK(runs3.size() == 2);
    }
}

TEST_CASE("skeleton split: 谱表上方印刷小节号短横笔不算符干附着，长梁仍拒绝",
          "[skeleton][split][isolated]") {
    constexpr int kW = 1200;
    constexpr int kH = 260;
    detail::Gray gray = test_support::blank_page(kW, kH, 255);
    const std::vector<float> lines = {40.0f, 57.0f, 74.0f, 91.0f, 108.0f};
    for (const float line : lines) {
        draw_bar(gray, 0, kW, static_cast<int>(line), static_cast<int>(line) + 1);
    }
    for (const int x : {100, 600, 1100}) {
        draw_bar(gray, x, 3, 38, 111);
    }
    // 谱表顶线上方 (~0.8deg) 贴住中间小节线的短横笔：像印刷小节号数字，arm=20px (<1.5deg)。
    draw_bar(gray, 580, 23, 25, 27);
    // 符干 + 谱表上方长梁：arm ~67px (>1.5deg)，仍须判成符干、不能当小节线。
    draw_bar(gray, 900, 4, 10, 115);
    draw_bar(gray, 870, 71, 8, 12);

    detail::SystemCore system;
    system.page = 0;
    system.top = 20;
    system.bottom = 240;
    system.deg = 17.0f;
    system.staff_lines = lines;
    skeleton::SystemRow staff;
    staff.kind = skeleton::RowKind::kStaff;
    staff.lines = lines;
    system.rows.push_back(staff);

    std::vector<skeleton::SkeletonWarning> warnings;
    const auto boxes = boxes_of(gray, system, warnings, common::Rect{0, 0, kW, kH});
    REQUIRE(boxes.size() == 2);
    CHECK(boxes[0].x == 101);
    CHECK(boxes[0].width == 500);
    CHECK(boxes[1].x == 601);
    CHECK(boxes[1].width == 500);
}
