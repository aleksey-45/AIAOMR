#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"

#include "../../internal/image.hpp"
#include "../../staff/rest/rest_template_match.hpp"
#include "../../staff/staff_common.hpp"

namespace fs = std::filesystem;
namespace common = aiaomr::common;
namespace detail = aiaomr::measure::detail;
namespace rest = aiaomr::measure::detail::rest;

TEST_CASE("rest response: 响应图与 score_at 逐点一致", "[measure][staff][rest][response]") {
    const char* env = std::getenv("AIAOMR_STAFF_FIXTURE_DIR");
    if (env == nullptr || *env == '\0') {
        SUCCEED("set AIAOMR_STAFF_FIXTURE_DIR to build/tmp/staff_fixtures");
        return;
    }
    const fs::path path =
        fs::path(env) / "P" / "kletka" / "dump" / "skeleton" / "measure_1.crop.png";
    REQUIRE(fs::is_regular_file(path));
    const auto image = common::decode_image(path);
    REQUIRE(image.ok());
    const cv::Mat gray = detail::to_gray(image.value());
    const cv::Mat binary = detail::binary_ink_hysteresis(gray, 0.4);

    // 取真实裁片里的一个墨迹块当模板，避免合成图；只验证两种评分的等价性。
    int anchor_x = -1;
    int anchor_y = -1;
    for (int y = 0; y < binary.rows && anchor_y < 0; ++y) {
        for (int x = 0; x < binary.cols; ++x) {
            if (binary.at<uint8_t>(y, x) != 0) {
                anchor_x = x;
                anchor_y = y;
                break;
            }
        }
    }
    REQUIRE(anchor_x >= 0);
    constexpr int kTemplateW = 24;
    constexpr int kTemplateH = 32;
    const int x0 = std::clamp(anchor_x - kTemplateW / 2, 0, binary.cols - kTemplateW);
    const int y0 = std::clamp(anchor_y - kTemplateH / 2, 0, binary.rows - kTemplateH);
    std::vector<std::vector<uint8_t>> tmpl(kTemplateH, std::vector<uint8_t>(kTemplateW, 0));
    int ink = 0;
    for (int y = 0; y < kTemplateH; ++y) {
        for (int x = 0; x < kTemplateW; ++x) {
            tmpl[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] =
                binary.at<uint8_t>(y0 + y, x0 + x) != 0 ? 1 : 0;
            ink += tmpl[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)];
        }
    }
    REQUIRE(ink > 0);

    const rest::RestResponse response = rest::build_rest_response(binary, tmpl);
    REQUIRE(response.template_ink == ink);

    int compared = 0;
    bool done = false;
    for (int y = 0; y + kTemplateH <= binary.rows && !done; y += 13) {
        for (int x = 0; x + kTemplateW <= binary.cols; x += 17) {
            const rest::TemplateScore expected = rest::score_at(binary, tmpl, x, y);
            const rest::TemplateScore actual = response.score_at(x, y);
            CHECK(actual.x == expected.x);
            CHECK(actual.y == expected.y);
            CHECK(actual.w == expected.w);
            CHECK(actual.h == expected.h);
            CHECK(actual.coverage == Catch::Approx(expected.coverage).margin(1e-5));
            CHECK(actual.precision == Catch::Approx(expected.precision).margin(1e-5));
            CHECK(actual.score == Catch::Approx(expected.score).margin(1e-5));
            ++compared;
            if (compared >= 400) {
                done = true;
                break;
            }
        }
    }
    CHECK(compared >= 100);
}
