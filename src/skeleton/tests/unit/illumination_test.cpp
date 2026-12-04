// 光照/渐变归一化回归：纸底均匀页必须逐字节不动；渐变页要把纸底拉平，让淡笔画落到阈值之下。
#include "catch_amalgamated.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

#include "../support.hpp"
#include "../../internal/image.hpp"

using aiaomr::skeleton::test_support::blank_page;
using aiaomr::skeleton::test_support::plot;

namespace detail = aiaomr::skeleton::detail;

namespace {

// 横向亮度渐变：纸底从 left_paper 线性升到 right_paper。
detail::Gray gradient_page(int width, int height, int left_paper, int right_paper) {
    detail::Gray gray = blank_page(width, height, 255);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const double t = static_cast<double>(x) / static_cast<double>(width - 1);
            const double paper =
                static_cast<double>(left_paper) * (1.0 - t) + static_cast<double>(right_paper) * t;
            plot(gray, x, y, static_cast<uint8_t>(paper));
        }
    }
    return gray;
}

// 某列区域内的纸底亮度（取 p90 近似：这里整列同值，直接取中位数行）。
int paper_at(const detail::Gray& gray, int x) {
    std::vector<uint8_t> column;
    column.reserve(static_cast<std::size_t>(gray.height));
    for (int y = 0; y < gray.height; ++y) {
        column.push_back(gray.at(x, y));
    }
    std::vector<uint8_t> sorted = column;
    std::sort(sorted.begin(), sorted.end());
    return sorted[sorted.size() / 2];
}

} // namespace

TEST_CASE("illumination: 纸底均匀的页不动一个像素", "[skeleton][illumination]") {
    detail::Gray gray = blank_page(400, 300, 250);
    for (int x = 40; x < 300; ++x) {
        plot(gray, x, 120, 60);
    }
    const std::vector<uint8_t> before = gray.pixels;
    detail::flatten_illumination(gray);
    CHECK(gray.pixels == before);
}

TEST_CASE("illumination: 横向渐变页把纸底拉平", "[skeleton][illumination]") {
    detail::Gray gray = gradient_page(400, 300, /*left_paper=*/210, /*right_paper=*/255);
    CHECK(paper_at(gray, 5) <= 212);
    CHECK(paper_at(gray, 394) >= 253);
    detail::flatten_illumination(gray);
    const int left = paper_at(gray, 60);
    const int right = paper_at(gray, 340);
    CHECK(left >= 240);
    CHECK(right >= 240);
    CHECK(std::abs(left - right) <= 12);
}

TEST_CASE("illumination: 暗纸底区域归一化后不再被当成墨", "[skeleton][illumination]") {
    // 左半页纸底压到 180（半透明 UI/光照衰减留下的渐变）：页级 cut≈190 时整片纸底都算墨，
    // 归一化后纸底回到 250，只有真墨仍在阈值之下。
    detail::Gray gray = gradient_page(400, 300, /*left_paper=*/160, /*right_paper=*/255);
    for (int y = 120; y < 140; ++y) {
        for (int x = 40; x < 120; ++x) {
            plot(gray, x, y, 40); // 真墨块
        }
    }
    const double cut_before = detail::adaptive_cut(gray);
    CHECK(static_cast<double>(gray.at(20, 200)) < cut_before); // 暗纸底被当成墨
    detail::flatten_illumination(gray);
    const double cut_after = detail::adaptive_cut(gray);
    CHECK(static_cast<double>(gray.at(20, 200)) >= cut_after); // 纸底不再算墨
    CHECK(static_cast<double>(gray.at(60, 130)) < cut_after);  // 真墨仍是墨
}