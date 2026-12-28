// P0-3：尾格页面边框伪格判定与窄尾小节保留回归。
// 真实页 fixture 取 assessment/P/bass/staff_gallery/images/page_002.png（不生成新图），按 CLI
// class=P 的 purify 参数净化并开启 purify 系统行识别（detect_systems），走生产路径 purify systems →
// build_skeleton：bar 26（6/8 换拍后的窄尾格）必须保留，旧“尾格宽×2 < 中位数”规则会把它丢掉。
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

namespace common = aiaomr::common;
namespace detail = aiaomr::skeleton::detail;
namespace purification = aiaomr::purify;
namespace recognition = aiaomr::recognition;
namespace skeleton = aiaomr::skeleton;
namespace test_support = aiaomr::skeleton::test_support;

// P0-3 入口定义在 measure_split.cpp；内部头未暴露该入口，测试按签名前向声明。
namespace aiaomr::skeleton::detail {
bool tail_box_has_content_ink(const Gray& gray, const common::Rect& box,
                              const std::vector<float>& line_ys, double cut, int edge_px);
bool column_run_spans_content(const Gray& gray, int x_begin, int x_end, const common::Rect& content,
                              double cut, int edge_px);
} // namespace aiaomr::skeleton::detail

TEST_CASE("skeleton 切分: staff_gallery 页 2 保留 bar 26 窄尾格（6/8 换拍）",
          "[skeleton][split][fixture]") {
    const std::filesystem::path root = test_support::repo_root();
    REQUIRE_FALSE(root.empty());
    const auto image = common::decode_image(root / "assessment" / "P" / "bass" / "staff_gallery" /
                                            "images" / "page_002.png");
    REQUIRE(image.ok());

    // 与 CLI class=P 的净化参数一致（configs/purify.toml + prepare_purify_options 的 P 覆盖）。
    purification::PurifyOptions purify_options;
    purify_options.enable_denoise = false;
    purify_options.min_deskew_deg = 2.0;
    purify_options.input_max_side_px = 8192;
    purify_options.page_max_side_px = 8192;
    purify_options.source_ids = {"page_002.png"};
    purify_options.detect_systems = true;
    recognition::ImageProfile profile;
    profile.cls = recognition::InputClass::kP;
    const auto purified = purification::purify(image.value(), profile, purify_options);
    REQUIRE(purified.ok());
    REQUIRE(purified.value().pages.size() == 1);
    REQUIRE_FALSE(purified.value().pages.front().systems.empty());

    const auto built = skeleton::build_skeleton(purified.value(), skeleton::SkeletonOptions{});
    REQUIRE(built.ok());
    const skeleton::SkeletonResult& result = built.value();
    // 页 2 truth 共 35 格（bar 23..57）；旧比例规则丢 bar 26 后只有 34 格。
    CHECK(result.measures.size() == 35);
    REQUIRE(result.meta.systems.size() == 8);
    // 整曲系统 9 = 本页第 2 行（单页运行编号为 2）：bar 24/25/26 三格。
    const skeleton::SystemLayout& row = result.meta.systems[1];
    CHECK(row.from_purify);
    CHECK(row.index == 2);
    std::vector<const skeleton::MeasureCrop*> cells;
    for (const skeleton::MeasureCrop& measure : result.measures) {
        if (measure.system == row.index) {
            cells.push_back(&measure);
        }
    }
    REQUIRE(cells.size() == 3);
    // 尾格是 6/8 换拍后的窄小节（宽约为首格一半）。
    CHECK(cells.back()->box.width * 2 < cells.front()->box.width);
    CHECK(cells.back()->time_beats == 6);
    CHECK(cells.back()->time_beat_type == 8);

    // 尾格有内容墨迹，且右边界只是谱带内小节线（不贯穿整页）→ 保留。
    // T4：默认不保留页图，按需投影后再做像素检查。
    const std::vector<int> page_indices{0};
    auto projected = purification::compose_pages(purified.value(), page_indices, true);
    REQUIRE(projected.ok());
    const common::Image& page_image = projected.value().front().image;
    detail::Gray gray;
    gray.width = page_image.width;
    gray.height = page_image.height;
    gray.pixels.resize(static_cast<std::size_t>(page_image.width) * page_image.height);
    common::gray_pixels(page_image, gray.pixels.data());
    REQUIRE_FALSE(gray.empty());
    const double cut = detail::flatten_and_adaptive_cut(gray);
    std::vector<float> line_ys;
    for (const skeleton::SystemRow& system_row : row.rows) {
        line_ys.insert(line_ys.end(), system_row.lines.begin(), system_row.lines.end());
    }
    const int edge_px = std::max(4, static_cast<int>(std::lround(0.5 * row.deg)));
    const int span_tol = std::max(2, static_cast<int>(std::lround(0.5 * row.deg)));
    const common::Rect content{0, 0, gray.width, gray.height};
    CHECK(detail::tail_box_has_content_ink(gray, cells.back()->box, line_ys, cut, edge_px));
    CHECK_FALSE(detail::column_run_spans_content(
        gray, cells.back()->box.x1() - 2, cells.back()->box.x1() + 2, content, cut, span_tol));
}
