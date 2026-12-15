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

#include "../../staff/marks/dot_scan.hpp"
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

void draw_ring(cv::Mat& binary, int center_x, int center_y, int outer_radius, int inner_radius) {
    for (int dy = -outer_radius; dy <= outer_radius; ++dy) {
        for (int dx = -outer_radius; dx <= outer_radius; ++dx) {
            const int distance_squared = dx * dx + dy * dy;
            if (distance_squared <= outer_radius * outer_radius &&
                distance_squared > inner_radius * inner_radius) {
                set_pixel(binary, center_x + dx, center_y + dy);
            }
        }
    }
}

void draw_cross(cv::Mat& binary, int center_x, int center_y, int half_length) {
    for (int delta = -half_length; delta <= half_length; ++delta) {
        set_pixel(binary, center_x + delta, center_y);
        set_pixel(binary, center_x, center_y + delta);
    }
}

void fill_rect(cv::Mat& binary, int x, int y, int width, int height) {
    for (int row = y; row < y + height; ++row) {
        for (int col = x; col < x + width; ++col) {
            set_pixel(binary, col, row);
        }
    }
}

} // namespace

TEST_CASE("dot scan: 空心环/标点不成为附点，实心点通过", "[measure][staff][dots]") {
    // 纯算法单元测试用小二值 mask（非页面/评估样本）：实心点 + 空心环 + 十字标点。
    cv::Mat binary = cv::Mat::zeros(40, 80, CV_8UC1);
    draw_disc(binary, 15, 20, 3);    // 7x7 实心点：面积 29，fill ≈ 0.59
    draw_ring(binary, 35, 20, 4, 3); // 9x9 空心环：面积 20，fill ≈ 0.25
    draw_cross(binary, 55, 20, 4);   // 9x9 十字标点：面积 17，fill ≈ 0.21

    const measure::StaffSymbolOptions::Dots options;
    const std::vector<staff::DotCandidate> candidates =
        staff::collect_dot_candidates(binary, 20.0, std::vector<float>{}, options);
    REQUIRE(candidates.size() == 1);
    const staff::DotCandidate& dot = candidates.front();
    CHECK(dot.box.x == 12);
    CHECK(dot.box.y == 17);
    CHECK(dot.box.width == 7);
    CHECK(dot.box.height == 7);
    CHECK(dot.ink_area == 29);
    CHECK(dot.fill_ratio == Catch::Approx(29.0 / 49.0));
    CHECK(dot.fill_ratio >= 0.45);
}

TEST_CASE("dot scan: 符头关联按相对尺寸拒收碎片、接受真附点", "[measure][staff][dots]") {
    // 真实样本几何（deg 17–31）：真附点 7–13px ≈ 0.29–0.45 倍符头宽；hanabi 梁边碎屑
    // 3×4/3×5px ≈ 0.14–0.19 倍宽，只按绝对 deg 尺寸带挡不住，必须按相对符头尺寸拒收。
    constexpr double deg = 20.0;
    cv::Mat binary = cv::Mat::zeros(100, 220, CV_8UC1);
    draw_disc(binary, 68, 47, 4);     // 真附点 9x9：符头中心右 0.9deg
    draw_disc(binary, 88, 47, 4);     // 第二个真附点 9x9：1.9deg → 双附点
    fill_rect(binary, 143, 44, 4, 5); // 4x5 碎片，旧 bbox 窗口会放行
    fill_rect(binary, 150, 46, 3, 4); // 3x4 碎片

    std::vector<measure::NoteHead> heads(3);
    heads[0].box = common::Rect{40, 40, 20, 14};
    heads[0].cx = 50.0f;
    heads[0].cy = 47.0f;
    heads[0].position = measure::NoteHeadPosition::kInSpace;
    heads[1].box = common::Rect{120, 40, 20, 14};
    heads[1].cx = 130.0f;
    heads[1].cy = 47.0f;
    heads[1].position = measure::NoteHeadPosition::kInSpace;
    heads[2].box = common::Rect{180, 40, 20, 14};
    heads[2].cx = 190.0f;
    heads[2].cy = 47.0f;
    heads[2].position = measure::NoteHeadPosition::kInSpace;

    std::vector<measure::DotMark> marks;
    staff::detect_dots(binary, deg, std::vector<float>{}, heads,
                       measure::StaffSymbolOptions::Dots{}, marks);
    CHECK(heads[0].dot_count == 2);
    CHECK(heads[0].dotted);
    CHECK(heads[1].dot_count == 0);
    CHECK_FALSE(heads[1].dotted);
    CHECK(heads[2].dot_count == 0);
    CHECK_FALSE(heads[2].dotted);
    REQUIRE(marks.size() == 2);
    CHECK(marks[0].notehead_index == 0);
    CHECK(marks[1].notehead_index == 0);
}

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
                const cv::Mat binary = staff::binary_ink(gray);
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
