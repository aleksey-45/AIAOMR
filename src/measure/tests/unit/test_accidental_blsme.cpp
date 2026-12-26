// T22：BLSME 临时记号 5 原型银行 / proposal→verify 门 / ♭-八分休止复判 的 marks 单测。
// 只用 T01 BLSME 原型与 BLSME rest8th 渲染；无真实裁片。
#include "catch_amalgamated.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/common/glyph_match/clef_acc_match.hpp"
#include "aiaomr/common/glyph_templates/clef_acc_templates.hpp"
#include "../../internal/rest_glyph.hpp"
#include "../../staff/marks/accidental_scan.hpp"

namespace gm = aiaomr::common::glyph_match;
namespace gt = aiaomr::common::glyph_templates;
namespace staff = aiaomr::measure::detail::staff;
namespace measure = aiaomr::measure;

namespace {

constexpr double kDeg = 17.0;

cv::Mat render_prototype(const gm::BinaryTemplate& base, int width, int height) {
    const gm::BinaryTemplate scaled = gm::resample_binary_template(base, width, height);
    cv::Mat image(height + 8, width + 8, CV_8U, cv::Scalar(0));
    for (int y = 0; y < scaled.height; ++y) {
        for (int x = 0; x < scaled.width; ++x) {
            if (scaled.at(x, y) != 0) {
                image.at<std::uint8_t>(y + 4, x + 4) = 1;
            }
        }
    }
    return image;
}

} // namespace

TEST_CASE("accidental: BLSME 5 prototypes classify sharp/flat/natural at deg=17",
          "[measure][marks][accidental]") {
    const auto& records = gt::clef_acc_prototypes();
    const auto bank = gm::clef_acc_binary_prototypes();
    const measure::StaffSymbolOptions options;
    // bank[4..8] = sharp_0, flat_0, flat_1, natural_0, natural_1（proposal + verifiers）。
    const std::array<std::pair<int, measure::AccidentalKind>, 5> cases = {{
        {4, measure::AccidentalKind::kSharp},
        {5, measure::AccidentalKind::kFlat},
        {6, measure::AccidentalKind::kFlat},
        {7, measure::AccidentalKind::kNatural},
        {8, measure::AccidentalKind::kNatural},
    }};
    for (const auto& [index, expected] : cases) {
        const auto& record = records[static_cast<std::size_t>(index)];
        const cv::Mat image =
            render_prototype(bank[static_cast<std::size_t>(index)], record.image_width_px_at_17,
                             record.image_height_px_at_17);
        cv::Mat glyph_ink = image.clone();
        const std::vector<measure::Accidental> glyphs =
            staff::find_accidental_glyphs(image, glyph_ink, kDeg, 2, options.accidentals);
        REQUIRE(glyphs.size() == 1);
        CHECK(glyphs.front().kind == expected);
        CHECK(glyphs.front().confidence >= 0.85);
        CHECK(glyphs.front().notehead_index == -1);
    }
}

TEST_CASE("accidental: eighth-rest glyph is rejected by flat-vs-rest gate",
          "[measure][marks][accidental]") {
    const auto& rest = aiaomr::measure::detail::rest::eighth_rest_glyph();
    REQUIRE(rest.width > 0);
    REQUIRE(rest.height > 0);
    cv::Mat image(rest.height + 8, rest.width + 8, CV_8U, cv::Scalar(0));
    for (int y = 0; y < rest.height; ++y) {
        for (int x = 0; x < rest.width; ++x) {
            if (rest.rows[y][x] == '#') {
                image.at<std::uint8_t>(y + 4, x + 4) = 1;
            }
        }
    }
    const measure::StaffSymbolOptions options;
    cv::Mat glyph_ink = image.clone();
    const std::vector<measure::Accidental> glyphs =
        staff::find_accidental_glyphs(image, glyph_ink, kDeg, 2, options.accidentals);
    CHECK(glyphs.empty());
}
