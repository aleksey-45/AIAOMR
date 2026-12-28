// T2 系统直供：真实 purify 系统条 + 合成系统条（mask/UI barline、邻居、窗口、sorted V）。
#include "catch_amalgamated.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>
#include "aiaomr/common/api.hpp"
#include "aiaomr/common/row_spec.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../support.hpp"
namespace common = aiaomr::common;
namespace purify = aiaomr::purify;
namespace recognition = aiaomr::recognition;
namespace skeleton = aiaomr::skeleton;
namespace {
constexpr int kPageWidth = 800;
constexpr float kDeg = 13.0f;
constexpr int kSystemStride = 300;
constexpr std::array<int, 5> kStaffRows{100, 113, 126, 139, 152};
constexpr std::array<int, 4> kTabRows{185, 207, 229, 251};
constexpr std::array<int, 4> kBars{100, 420, 590, 620}; // 590|620 是窄尾格（UI 竖线边界）
std::string json_of(const skeleton::SkeletonResult& result) {
    return common::write_json_string(skeleton::to_json(result));
}
common::RowPlan instrument_row_plan(common::Instrument instrument,
                                    std::vector<common::RowKind> kinds) {
    common::InstrumentPlan plan;
    common::InstrumentEntry entry;
    entry.instrument = instrument;
    entry.target = true;
    for (const common::RowKind kind : kinds)
        entry.staves.push_back(common::StaffEntry{kind});
    plan.instruments.push_back(std::move(entry));
    auto normalized = common::row_plan_from_instruments(plan);
    REQUIRE(normalized.ok());
    return normalized.take();
}
purify::PurifiedSet purify_page(const std::filesystem::path& rel, const common::RowPlan* plan) {
    const std::filesystem::path root = aiaomr::skeleton::test_support::repo_root();
    REQUIRE_FALSE(root.empty());
    auto image = common::decode_image(root / rel);
    REQUIRE(image.ok());
    recognition::ImageProfile profile;
    profile.cls = recognition::InputClass::kP;
    if (plan != nullptr)
        profile.row_plan = *plan;
    purify::PurifyOptions options;
    options.enable_denoise = false;
    options.min_deskew_deg = 2.0;
    options.input_max_side_px = 8192;
    options.page_max_side_px = 8192;
    options.detect_systems = true;
    auto purified = purify::purify(image.value(), profile, options);
    REQUIRE(purified.ok());
    return purified.take();
}
skeleton::SkeletonOptions batch_options() {
    skeleton::SkeletonOptions options;
    options.window_pages = 0;
    options.input_class = purify::PurifyClass::kP;
    return options;
}
skeleton::SkeletonResult build_page_path(const purify::PurifiedSet& set,
                                         const skeleton::SkeletonOptions& options) {
    skeleton::SkeletonSession session(options);
    REQUIRE(session.append_window(set.pages, 0).ok());
    auto window = session.take_window();
    REQUIRE(window.ok());
    REQUIRE(session.finish().ok());
    return session.take_result();
}
void plot(common::Image& image, int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if (x < 0 || y < 0 || x >= image.width || y >= image.height)
        return;
    uint8_t* p = image.pixel(x, y);
    p[0] = r;
    p[1] = g;
    p[2] = b;
}
purify::ScoreSystem make_system(int index, int page, int position) {
    const int shift = position * kSystemStride;
    purify::ScoreSystem system;
    system.index = index;
    system.page = page;
    system.source_page = page;
    system.band = common::Rect{0, 70 + shift, kPageWidth, 190};
    system.core = common::Rect{0, 98 + shift, kPageWidth, 166};
    system.deg = kDeg;
    purify::RowLine staff;
    staff.kind = common::RowKind::kStaff;
    for (const int y : kStaffRows)
        staff.lines.push_back(static_cast<float>(y + shift));
    purify::RowLine tab;
    tab.kind = common::RowKind::kTab;
    for (const int y : kTabRows)
        tab.lines.push_back(static_cast<float>(y + shift));
    system.rows.push_back(std::move(staff));
    system.rows.push_back(std::move(tab));
    return system;
}
purify::PurifiedSet make_scene() {
    purify::PurifiedSet set;
    int global_system = 0;
    for (int page_index = 0; page_index < 2; ++page_index) {
        const int positions = page_index == 0 ? 2 : 1;
        const int height = 80 + positions * kSystemStride;
        purify::PurifiedPage page;
        page.index = page_index;
        page.image.width = kPageWidth;
        page.image.height = height;
        page.image.channels = 3;
        page.image.pixels.assign(static_cast<std::size_t>(kPageWidth) * height * 3, 255);
        page.mask.width = kPageWidth;
        page.mask.height = height;
        page.mask.bits.assign(static_cast<std::size_t>(kPageWidth) * height, 0);
        for (int pos = 0; pos < positions; ++pos) {
            const int shift = pos * kSystemStride;
            for (const int y : kStaffRows)
                for (int x = 80; x < 640; ++x)
                    plot(page.image, x, y + shift, 0, 0, 0);
            for (const int y : kTabRows)
                for (int x = 80; x < 640; ++x)
                    plot(page.image, x, y + shift, 0, 0, 0);
            const bool color_ui = page_index == 0 && pos == 0;
            const bool mask_ui = page_index == 0 && pos == 1;
            for (const int x : kBars) {
                for (int y = kStaffRows.front() - 6 + shift; y <= kTabRows.back() + 6 + shift;
                     ++y) {
                    if (x == 590 && color_ui)
                        plot(page.image, x, y, 220, 0, 0);
                    else
                        plot(page.image, x, y, 0, 0, 0);
                }
            }
            if (mask_ui) {
                for (int y = kStaffRows.front() - 8 + shift; y <= kTabRows.back() + 8 + shift; ++y)
                    for (int x = 588; x <= 592; ++x)
                        page.mask.bits[static_cast<std::size_t>(y) * kPageWidth + x] = 255;
            }
            for (int y = 180 + shift; y < 190 + shift; ++y)
                for (int x = 700; x < 715; ++x)
                    page.mask.bits[static_cast<std::size_t>(y) * kPageWidth + x] = 255;
            page.systems.push_back(make_system(++global_system, page_index, pos));
        }
        set.pages.push_back(std::move(page));
        const purify::PurifiedPage& stored = set.pages.back();
        for (std::size_t i = 0; i < stored.systems.size(); ++i) {
            const purify::ScoreSystem& system = stored.systems[i];
            const int page_height = stored.image.height;
            int top = i == 0 ? 0 : std::min(stored.systems[i - 1].band.y1(), system.band.y - 4);
            int bottom = page_height;
            if (i + 1 < stored.systems.size()) {
                const int support =
                    std::max(4, static_cast<int>(std::ceil(std::max(0.0f, system.deg) * 3.0f)));
                bottom = std::max(stored.systems[i + 1].band.y, system.band.y1() + support);
            }
            top = std::clamp(top, 0, std::max(0, page_height - 1));
            bottom = std::clamp(bottom, top + 1, page_height);
            const common::Rect rect{0, top, kPageWidth, bottom - top};
            purify::PurifiedSystem item;
            item.system = system;
            item.frame.image = common::crop_region(stored.image, rect);
            item.frame.mask.width = rect.width;
            item.frame.mask.height = rect.height;
            item.frame.mask.bits.resize(static_cast<std::size_t>(rect.width) * rect.height);
            for (int y = 0; y < rect.height; ++y)
                std::copy(
                    stored.mask.bits.begin() + static_cast<std::ptrdiff_t>(top + y) * kPageWidth,
                    stored.mask.bits.begin() +
                        static_cast<std::ptrdiff_t>(top + y + 1) * kPageWidth,
                    item.frame.mask.bits.begin() + static_cast<std::ptrdiff_t>(y) * rect.width);
            item.frame.page_rect = rect;
            item.frame.page_width = kPageWidth;
            item.frame.page_height = page_height;
            item.frame.neighbor_top = i == 0 ? 0 : stored.systems[i - 1].band.y1();
            item.frame.neighbor_bottom =
                i + 1 < stored.systems.size() ? stored.systems[i + 1].band.y : page_height;
            set.systems.push_back(std::move(item));
        }
    }
    set.report.cls = purify::PurifyClass::kP;
    return set;
}
} // namespace
TEST_CASE("skeleton 系统直供: 真实 purify 系统条与页路径结果/裁片一致", "[skeleton][system]") {
    const purify::PurifiedSet set =
        purify_page("assessment/P/bass/staff_gallery/images/page_002.png", nullptr);
    REQUIRE(set.pages.size() == 1);
    REQUIRE_FALSE(set.systems.empty());
    REQUIRE(set.systems.size() == set.pages.front().systems.size());
    const skeleton::SkeletonOptions options = batch_options();
    const skeleton::SkeletonResult page_result = build_page_path(set, options);
    skeleton::SkeletonSession session(options);
    REQUIRE(session.append_window(set.systems).ok());
    auto window = session.take_window();
    REQUIRE(window.ok());
    REQUIRE(session.finish().ok());
    const skeleton::SkeletonResult result = session.take_result();
    REQUIRE(result.measures.size() == 35);
    CHECK(json_of(result) == json_of(page_result));
    const purify::PurifiedPage& page = set.pages.front();
    for (std::size_t i = 0; i < set.systems.size(); ++i) {
        const purify::PurifiedSystem& item = set.systems[i];
        const common::Rect& rect = item.frame.page_rect;
        CHECK((rect.x == 0 && rect.width == page.image.width &&
               item.frame.page_width == page.image.width));
        CHECK((item.frame.page_height == page.image.height &&
               item.frame.image.width == rect.width && item.frame.image.height == rect.height));
        CHECK(rect.y <= item.system.band.y);
        CHECK(rect.y + rect.height >= item.system.band.y1());
        CHECK(item.frame.neighbor_top == (i == 0 ? 0 : set.systems[i - 1].system.band.y1()));
        CHECK(item.frame.neighbor_bottom ==
              (i + 1 == set.systems.size() ? page.image.height : set.systems[i + 1].system.band.y));
    }
    CHECK(set.systems[1].frame.page_rect.y > 0); // 非首系统：按 page_rect.y 平移取像素
    REQUIRE(window.value().images.size() == result.measures.size());
    for (std::size_t i = 0; i < result.measures.size(); ++i) {
        const skeleton::MeasureCrop& m = result.measures[i];
        const common::Image& crop = window.value().images[i].image;
        REQUIRE(crop.width == m.box.width);
        REQUIRE(crop.height == m.box.height);
        for (const auto& [dx, dy] :
             {std::pair{0, 0}, std::pair{m.box.width - 1, m.box.height - 1}}) {
            for (int c = 0; c < crop.channels; ++c) {
                const std::size_t s = static_cast<std::size_t>(m.box.y + dy) * page.image.stride() +
                                      static_cast<std::size_t>(m.box.x + dx) * page.image.channels +
                                      c;
                const std::size_t d = static_cast<std::size_t>(dy) * crop.stride() +
                                      static_cast<std::size_t>(dx) * crop.channels + c;
                CHECK(crop.pixels[d] == page.image.pixels[s]);
            }
        }
    }
    const common::RowPlan plan = instrument_row_plan(
        common::Instrument::kPiano, {common::RowKind::kStaff, common::RowKind::kStaff});
    const purify::PurifiedSet multi =
        purify_page("assessment/P/piano/parade/images/page_001.png", &plan);
    skeleton::SkeletonOptions multi_options = options;
    multi_options.window_pages = 1;
    const skeleton::SkeletonResult multi_page = build_page_path(multi, multi_options);
    auto multi_system = skeleton::build_skeleton(multi.systems, multi_options);
    REQUIRE(multi_system.ok());
    CHECK(json_of(multi_system.value()) == json_of(multi_page));
    REQUIRE(multi_system.value().measures.size() == 3);
    for (const skeleton::MeasureCrop& m : multi_system.value().measures)
        CHECK(m.rows.size() == 2);
}
TEST_CASE("skeleton 系统直供: 系统条 mask/UI barline、邻居、窗口与 sorted V",
          "[skeleton][system]") {
    const purify::PurifiedSet set = make_scene();
    REQUIRE(set.pages.size() == 2);
    REQUIRE(set.systems.size() == 3);
    const skeleton::SkeletonOptions options = batch_options();
    const skeleton::SkeletonResult page_result = build_page_path(set, options);
    // 首窄格被 header 裁掉：无 UI 3 格；彩色/mask UI 各并掉窄尾格 → 2 格；共 7 格。
    REQUIRE(page_result.measures.size() == 7);
    auto full = skeleton::build_skeleton(set.systems, options);
    REQUIRE(full.ok());
    CHECK(json_of(full.value()) == json_of(page_result));
    skeleton::SkeletonSession session(options);
    REQUIRE(
        session.append_window(std::span<const purify::PurifiedSystem>(set.systems.data(), 2)).ok());
    REQUIRE(session.take_window().ok());
    REQUIRE(
        session.append_window(std::span<const purify::PurifiedSystem>(set.systems.data() + 2, 1))
            .ok());
    REQUIRE(session.take_window().ok());
    REQUIRE(session.finish().ok());
    CHECK(json_of(session.take_result()) == json_of(page_result));
    // 不完整页（只给页 0 的第一条）显式拒绝，不静默用条带级 cut。
    skeleton::SkeletonSession partial(options);
    auto rejected =
        partial.append_window(std::span<const purify::PurifiedSystem>(set.systems.data(), 1));
    REQUIRE_FALSE(rejected.ok());
    CHECK(rejected.error().message.find("complete systems") != std::string::npos);
    skeleton::SkeletonOptions by_page = options;
    by_page.window_pages = 1;
    auto paged = skeleton::build_skeleton(set.systems, by_page);
    REQUIRE(paged.ok());
    CHECK(json_of(paged.value()) == json_of(page_result));
    std::vector<purify::PurifiedSystem> no_mask = set.systems;
    for (purify::PurifiedSystem& item : no_mask)
        item.frame.mask = purify::Mask{};
    auto bare = skeleton::build_skeleton(no_mask, options);
    REQUIRE(bare.ok());
    CHECK(bare.value().measures.size() == 8);
    CHECK(json_of(bare.value()) != json_of(page_result));
    skeleton::SkeletonOptions sorted = options;
    sorted.system_sort_printed = true;
    const skeleton::SkeletonResult sorted_page = build_page_path(set, sorted);
    auto sorted_systems = skeleton::build_skeleton(set.systems, sorted);
    REQUIRE(sorted_systems.ok());
    CHECK(json_of(sorted_systems.value()) == json_of(sorted_page));
}
