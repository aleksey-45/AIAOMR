// P0-3：尾格页面边框伪格判定与窄尾小节保留回归。
// 真实页 fixture 取 assessment/P/staff_gallery/images/page_002.png（不生成新图），按 CLI class=P
// 的 purify 参数净化后走 legacy find_systems + find_measure_boxes：bar 26（6/8 换拍后的窄尾格）
// 必须保留，旧“尾格宽×2 < 中位数”规则会把它丢掉。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../support.hpp"
#include "../../internal/image.hpp"
#include "../../internal/system_detect.hpp"

namespace common = aiaomr::common;
namespace detail = aiaomr::skeleton::detail;
namespace purification = aiaomr::purify;
namespace recognition = aiaomr::recognition;
namespace skeleton = aiaomr::skeleton;
namespace test_support = aiaomr::skeleton::test_support;

// P0-3 纯判定入口定义在 measure_split.cpp；内部头未暴露该入口，测试按签名前向声明。
namespace aiaomr::skeleton::detail {
bool page_border_tail_is_pseudocell(bool tail_has_content_ink, bool right_boundary_spans_page);
bool tail_box_has_content_ink(const Gray& gray, const common::Rect& box,
                              const std::vector<float>& line_ys, double cut, int edge_px);
bool column_run_spans_content(const Gray& gray, int x_begin, int x_end, const common::Rect& content,
                              double cut, int edge_px);
} // namespace aiaomr::skeleton::detail

TEST_CASE("skeleton 切分: 尾格只丢空白整页边框伪格，真窄小节保留", "[skeleton][split]") {
    // 真窄小节：格内有内容墨迹，右边界只是谱带内小节线（bar 26 形态）。
    CHECK_FALSE(detail::page_border_tail_is_pseudocell(/*tail_has_content_ink=*/true,
                                                       /*right_boundary_spans_page=*/false));
    // 有内容墨迹时即使右边界像整页边框也保留（宁可不丢真小节）。
    CHECK_FALSE(detail::page_border_tail_is_pseudocell(true, true));
    // 空白但右边界是普通小节线的真尾格（整小节空白）也保留。
    CHECK_FALSE(detail::page_border_tail_is_pseudocell(false, false));
    // 空白尾格 + 贯穿整页的边框线：页面边框伪格，丢弃。
    CHECK(detail::page_border_tail_is_pseudocell(false, true));
}

TEST_CASE("skeleton 切分: staff_gallery 系统 9 保留 bar 26 窄尾格（6/8 换拍）",
          "[skeleton][split][fixture]") {
    const std::filesystem::path root = test_support::repo_root();
    REQUIRE_FALSE(root.empty());
    const auto image = common::decode_image(root / "assessment" / "P" / "staff_gallery" / "images" /
                                            "page_002.png");
    REQUIRE(image.ok());

    // 与 CLI class=P 的净化参数一致（configs/purify.toml + prepare_purify_options 的 P 覆盖）。
    purification::PurifyOptions purify_options;
    purify_options.enable_denoise = false;
    purify_options.min_deskew_deg = 2.0;
    purify_options.input_max_side_px = 8192;
    purify_options.page_max_side_px = 8192;
    purify_options.source_ids = {"page_002.png"};
    recognition::ImageProfile profile;
    profile.cls = recognition::InputClass::kP;
    const auto purified = purification::purify(image.value(), profile, purify_options);
    REQUIRE(purified.ok());
    REQUIRE(purified.value().pages.size() == 1);

    detail::Gray gray = detail::to_gray(purified.value().pages.front().image);
    REQUIRE_FALSE(gray.empty());
    detail::flatten_illumination(gray);
    const double cut = detail::adaptive_cut(gray);
    std::vector<skeleton::SkeletonWarning> warnings;
    const skeleton::SkeletonThresholds thresholds;
    const std::vector<detail::SystemCore> systems =
        detail::find_systems(gray, /*page_index=*/1, warnings, thresholds, {}, cut);
    REQUIRE(systems.size() == 8);

    const common::Rect content{0, 0, gray.width, gray.height};
    int total_boxes = 0;
    std::vector<std::vector<common::Rect>> boxes_by_system;
    boxes_by_system.reserve(systems.size());
    for (const detail::SystemCore& system : systems) {
        std::vector<common::Rect> boxes =
            detail::find_measure_boxes(gray, system, content, cut, warnings, thresholds);
        total_boxes += static_cast<int>(boxes.size());
        boxes_by_system.push_back(std::move(boxes));
    }
    // 页 2 truth 共 35 格（bar 23..57）；旧比例规则丢 bar 26 后只有 34 格。
    CHECK(total_boxes == 35);
    // 系统 9 = 本页第 2 行：bar 24/25/26 三格；尾格是 6/8 换拍后的窄小节（宽约为首格一半）。
    REQUIRE(boxes_by_system.size() >= 2);
    const std::vector<common::Rect>& row = boxes_by_system[1];
    REQUIRE(row.size() == 3);
    CHECK(row.back().width * 2 < row.front().width);

    // 尾格有内容墨迹，且右边界只是谱带内小节线（不贯穿整页）→ 保留。
    std::vector<float> line_ys;
    for (const skeleton::SystemRow& system_row : systems[1].rows) {
        line_ys.insert(line_ys.end(), system_row.lines.begin(), system_row.lines.end());
    }
    if (line_ys.empty()) {
        line_ys = systems[1].staff_lines;
        line_ys.insert(line_ys.end(), systems[1].tab_lines.begin(), systems[1].tab_lines.end());
    }
    const int edge_px = std::max(4, static_cast<int>(std::lround(0.5 * systems[1].deg)));
    const int span_tol = std::max(2, static_cast<int>(std::lround(0.5 * systems[1].deg)));
    CHECK(detail::tail_box_has_content_ink(gray, row.back(), line_ys, cut, edge_px));
    CHECK_FALSE(detail::column_run_spans_content(gray, row.back().x1() - 2, row.back().x1() + 2,
                                                 content, cut, span_tol));
}

TEST_CASE("skeleton 切分: 整页边框竖线证据（assessment 真实页）", "[skeleton][split][fixture]") {
    const std::filesystem::path root = test_support::repo_root();
    REQUIRE_FALSE(root.empty());
    // parade page_001 左缘 x=0..2 有贯穿整页（100% 内容高度）的竖线，是页面边框特征。
    const auto image =
        common::decode_image(root / "assessment" / "P" / "parade" / "images" / "page_001.png");
    REQUIRE(image.ok());
    detail::Gray gray = detail::to_gray(image.value());
    REQUIRE_FALSE(gray.empty());
    const double cut = detail::adaptive_cut(gray);
    const common::Rect content{0, 0, gray.width, gray.height};
    CHECK(detail::column_run_spans_content(gray, 0, 2, content, cut, /*edge_px=*/8));
    CHECK_FALSE(detail::column_run_spans_content(gray, 10, 12, content, cut, /*edge_px=*/8));
}
