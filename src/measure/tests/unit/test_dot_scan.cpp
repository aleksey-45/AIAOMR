// P0-17：附点填充率必须用连通域真实墨面积（CC_STAT_AREA），不能用 bbox 面积冒充
// （旧写法 box.area()/bbox 恒为 1）。空心小环/标点不得成为附点，实心点通过。
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

#include "../../internal/dot_scan.hpp"
#include "../../staff/staff_common.hpp"

namespace fs = std::filesystem;
namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace staff = aiaomr::measure::detail::staff;

namespace {

void set_pixel(cv::Mat& binary, int x, int y) {
    if (x >= 0 && x < binary.cols && y >= 0 && y < binary.rows) {
        binary.at<uint8_t>(y, x) = 255;
    }
}

void draw_disc(cv::Mat& binary, int center_x, int center_y, int radius) {
    for (int dy = -radius; dy <= radius; ++dy) {
        for (int dx = -radius; dx <= radius; ++dx) {
            if (dx * dx + dy * dy <= radius * radius) {
                set_pixel(binary, center_x + dx, center_y + dy);
            }
        }
    }
}

} // namespace

TEST_CASE("dot scan: 远距离真附点不被旧 0.7deg 上限误拒", "[measure][staff][dots]") {
    // staff_gallery：deg≈30，13x13 真附点距 37x32 符头右缘约 1.2–1.3deg；
    // 线上符头的附点在线上方间（cy 上方 0.5deg）。measure 关联必须保留它。
    constexpr double deg = 30.0;
    cv::Mat binary = cv::Mat::zeros(100, 160, CV_8UC1);
    draw_disc(binary, 114, 41, 6); // 13x13 实心点，距符头右缘 37px ≈ 1.24deg
    std::vector<measure::NoteHead> heads(1);
    heads[0].box = common::Rect{40, 40, 37, 32};
    heads[0].cx = 58.5f;
    heads[0].cy = 56.0f;
    heads[0].position = measure::NoteHeadPosition::kOnLine;

    std::vector<measure::DotMark> marks;
    staff::detect_dots(binary, deg, std::vector<float>{}, heads,
                       measure::StaffSymbolOptions::Dots{}, marks);
    CHECK(heads[0].dot_count == 1);
    CHECK(heads[0].dotted);
    REQUIRE(marks.size() == 1);
    CHECK(marks[0].notehead_index == 0);
    CHECK(marks[0].center_x == Catch::Approx(114.0).margin(0.1));
    CHECK(marks[0].center_y == Catch::Approx(41.0).margin(0.1));
}

TEST_CASE("dot scan fixture: 真实裁片附点候选均为实心", "[measure][staff][dots][fixture]") {
    const char* env = std::getenv("AIAOMR_STAFF_FIXTURE_DIR");
    if (env == nullptr || *env == '\0') {
        SUCCEED("set AIAOMR_STAFF_FIXTURE_DIR to build/tmp/staff_fixtures");
        return;
    }
    const fs::path root(env);
    REQUIRE(fs::is_directory(root));

    std::size_t total_candidates = 0;
    for (const auto& cls : fs::directory_iterator(root)) {
        if (!cls.is_directory()) {
            continue;
        }
        for (const auto& unit : fs::directory_iterator(cls.path())) {
            if (!unit.is_directory()) {
                continue;
            }
            const auto skeleton_json =
                common::parse_json_file(unit.path() / "dump" / "skeleton" / "skeleton.json");
            if (!skeleton_json) {
                continue;
            }
            const common::Json& data = skeleton_json.value();
            std::map<int, const common::Json*> systems;
            for (const auto& system : data.at("systems")) {
                systems[system.at("index").get<int>()] = &system;
            }
            for (const auto& measure : data.at("measures")) {
                if (measure.at("multi_rest_count").get<int>() > 1) {
                    continue;
                }
                const auto system_it = systems.find(measure.at("system").get<int>());
                if (system_it == systems.end()) {
                    continue;
                }
                std::vector<float> staff_lines;
                const int box_y = measure.at("box")[1].get<int>();
                for (const auto& row : system_it->second->at("rows")) {
                    if (row.at("kind").get<std::string>() != "staff") {
                        continue;
                    }
                    for (const auto& line : row.at("lines")) {
                        staff_lines.push_back(line.get<float>() - static_cast<float>(box_y));
                    }
                    break;
                }
                if (staff_lines.size() < 2) {
                    continue;
                }
                const int index = measure.at("index").get<int>();
                const auto image =
                    common::decode_image(unit.path() / "dump" / "skeleton" /
                                         ("measure_" + std::to_string(index) + ".staff.png"));
                if (!image) {
                    continue;
                }
                const cv::Mat gray = staff::to_gray(image.value());
                const cv::Mat binary = measure::detail::make_ink_masks(gray).ink_full;
                const cv::Mat cleaned = staff::glyph_ink_without_staff_lines(binary, staff_lines);
                const std::vector<staff::DotCandidate> candidates =
                    staff::collect_dot_candidates(binary, measure.at("deg").get<float>(),
                                                  staff_lines, measure::StaffSymbolOptions::Dots{});
                for (const staff::DotCandidate& candidate : candidates) {
                    const cv::Rect box(candidate.box.x, candidate.box.y, candidate.box.width,
                                       candidate.box.height);
                    const cv::Rect roi = box & cv::Rect(0, 0, cleaned.cols, cleaned.rows);
                    REQUIRE_FALSE(roi.empty());
                    const int actual_ink = cv::countNonZero(cleaned(roi));
                    const double actual_fill = static_cast<double>(actual_ink) /
                                               static_cast<double>(std::max(
                                                   1, candidate.box.width * candidate.box.height));
                    CHECK(candidate.fill_ratio >= 0.45);
                    CHECK(candidate.ink_area <= actual_ink);
                    CHECK(actual_fill >= 0.45);
                    ++total_candidates;
                }
            }
        }
    }
    CHECK(total_candidates > 0);
}
