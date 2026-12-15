// WZNCC 公共核心回归：符头与休止合并到同一份加权 ZNCC 后，分数必须与旧两份实现一致。
// 旧实现副本只在本测试内作等价 oracle；覆盖正/负相关、常量图、权重与掩码降权、尺寸/边界
// 退化、符头 ±2px 局部对齐、休止整行降权适配，并在真实裁片可用时做同口径对拍。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"

#include "../../internal/image.hpp"
#include "../../staff/head/internal.hpp"
#include "../../staff/rest/rest_template_match.hpp"
#include "../../staff/wzncc.hpp"

namespace fs = std::filesystem;
namespace common = aiaomr::common;
namespace detail = aiaomr::measure::detail;
namespace headscan = aiaomr::measure::detail::headscan;
namespace rest = aiaomr::measure::detail::rest;
namespace wzncc = aiaomr::measure::detail::wzncc;

namespace {

// 旧 head weighted_zncc 的逐行副本（oracle）：验证公共核心的权重、归一化与退化边界不变。
double legacy_head_zncc(const cv::Mat& patch_ink, const cv::Mat& templ_image, const cv::Mat& weight,
                        const cv::Mat* line_mask_patch, double line_weight) {
    if (patch_ink.empty() || templ_image.size() != patch_ink.size() ||
        weight.size() != patch_ink.size()) {
        return 0.0;
    }
    double sum_w = 0.0;
    double sum_i = 0.0;
    double sum_t = 0.0;
    for (int y = 0; y < patch_ink.rows; ++y) {
        const float* ink_row = patch_ink.ptr<float>(y);
        const float* templ_row = templ_image.ptr<float>(y);
        const float* weight_row = weight.ptr<float>(y);
        const uint8_t* line_row =
            line_mask_patch != nullptr ? line_mask_patch->ptr<uint8_t>(y) : nullptr;
        for (int x = 0; x < patch_ink.cols; ++x) {
            double w = weight_row[x];
            if (line_row != nullptr && line_row[x] != 0) {
                w *= line_weight;
            }
            if (w <= 1e-4) {
                continue;
            }
            sum_w += w;
            sum_i += w * ink_row[x];
            sum_t += w * templ_row[x];
        }
    }
    if (sum_w <= 1e-6) {
        return 0.0;
    }
    const double mean_i = sum_i / sum_w;
    const double mean_t = sum_t / sum_w;
    double cov = 0.0;
    double var_i = 0.0;
    double var_t = 0.0;
    for (int y = 0; y < patch_ink.rows; ++y) {
        const float* ink_row = patch_ink.ptr<float>(y);
        const float* templ_row = templ_image.ptr<float>(y);
        const float* weight_row = weight.ptr<float>(y);
        const uint8_t* line_row =
            line_mask_patch != nullptr ? line_mask_patch->ptr<uint8_t>(y) : nullptr;
        for (int x = 0; x < patch_ink.cols; ++x) {
            double w = weight_row[x];
            if (line_row != nullptr && line_row[x] != 0) {
                w *= line_weight;
            }
            if (w <= 1e-4) {
                continue;
            }
            const double di = ink_row[x] - mean_i;
            const double dt = templ_row[x] - mean_t;
            cov += w * di * dt;
            var_i += w * di * di;
            var_t += w * dt * dt;
        }
    }
    const double denominator = std::sqrt(var_i * var_t);
    return denominator > 1e-12 ? cov / denominator : 0.0;
}

// 旧 head weighted_zncc_best 的逐行副本（oracle）：±2px 局部对齐取最大。
double legacy_head_best(const cv::Mat& ink, const cv::Mat& templ_image, const cv::Mat& weight,
                        const cv::Mat& line_mask, const cv::Rect& patch_rect, double line_weight) {
    double best = 0.0;
    constexpr int kShift = 2;
    for (int dy = -kShift; dy <= kShift; ++dy) {
        for (int dx = -kShift; dx <= kShift; ++dx) {
            const cv::Rect rect(patch_rect.x + dx, patch_rect.y + dy, patch_rect.width,
                                patch_rect.height);
            if (rect.x < 0 || rect.y < 0 || rect.br().x > ink.cols || rect.br().y > ink.rows) {
                continue;
            }
            const cv::Mat line_patch = line_mask(rect);
            const double value =
                legacy_head_zncc(ink(rect), templ_image, weight, &line_patch, line_weight);
            best = std::max(best, value);
        }
    }
    return best;
}

// 旧 rest_weighted_zncc 的逐行副本（oracle）：整行全黑乘 0.25。
double legacy_rest_zncc(const cv::Mat& binary, const rest::RestTemplateMasks& masks, int x, int y) {
    const int h = masks.templ.rows;
    const int w = masks.templ.cols;
    if (h <= 0 || w <= 0 || x < 0 || y < 0 || x + w > binary.cols || y + h > binary.rows) {
        return 0.0;
    }
    double sum_w = 0.0;
    double sum_i = 0.0;
    double sum_t = 0.0;
    for (int ty = 0; ty < h; ++ty) {
        const uint8_t* row = binary.ptr<uint8_t>(y + ty);
        const float* weight_row = masks.weight.ptr<float>(ty);
        const float* templ_row = masks.templ.ptr<float>(ty);
        int dark_count = 0;
        for (int tx = 0; tx < w; ++tx) {
            if (row[x + tx] != 0) {
                ++dark_count;
            }
        }
        const double row_factor = dark_count == w ? 0.25 : 1.0;
        for (int tx = 0; tx < w; ++tx) {
            const double vw = weight_row[tx] * row_factor;
            if (vw <= 1e-4) {
                continue;
            }
            sum_w += vw;
            sum_i += vw * (row[x + tx] != 0 ? 1.0 : 0.0);
            sum_t += vw * templ_row[tx];
        }
    }
    if (sum_w <= 1e-6) {
        return 0.0;
    }
    const double mean_i = sum_i / sum_w;
    const double mean_t = sum_t / sum_w;
    double cov = 0.0;
    double var_i = 0.0;
    double var_t = 0.0;
    for (int ty = 0; ty < h; ++ty) {
        const uint8_t* row = binary.ptr<uint8_t>(y + ty);
        const float* weight_row = masks.weight.ptr<float>(ty);
        const float* templ_row = masks.templ.ptr<float>(ty);
        int dark_count = 0;
        for (int tx = 0; tx < w; ++tx) {
            if (row[x + tx] != 0) {
                ++dark_count;
            }
        }
        const double row_factor = dark_count == w ? 0.25 : 1.0;
        for (int tx = 0; tx < w; ++tx) {
            const double vw = weight_row[tx] * row_factor;
            if (vw <= 1e-4) {
                continue;
            }
            const double di = (row[x + tx] != 0 ? 1.0 : 0.0) - mean_i;
            const double dt = templ_row[tx] - mean_t;
            cov += vw * di * dt;
            var_i += vw * di * di;
            var_t += vw * dt * dt;
        }
    }
    const double denominator = std::sqrt(var_i * var_t);
    return denominator > 1e-12 ? cov / denominator : 0.0;
}

long quantize4(double value) {
    return std::lround(value * 10000.0);
}

// 等价判据：差 <= 1e-12（远小于 4 位量化步长），且按 JSON 4 位量化后完全相等。
void check_same_score(double actual, double expected) {
    CHECK(actual == Catch::Approx(expected).margin(1e-12));
    CHECK(quantize4(actual) == quantize4(expected));
}

cv::Mat random_mat(int rows, int cols, std::mt19937& rng, float low, float high) {
    cv::Mat out(rows, cols, CV_32F);
    std::uniform_real_distribution<float> dist(low, high);
    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < cols; ++x) {
            out.at<float>(y, x) = dist(rng);
        }
    }
    return out;
}

} // namespace

TEST_CASE("wzncc: 正/负相关、常量图与退化输入", "[measure][staff][wzncc]") {
    cv::Mat templ(5, 7, CV_32F);
    for (int y = 0; y < templ.rows; ++y) {
        for (int x = 0; x < templ.cols; ++x) {
            templ.at<float>(y, x) = ((x + 2 * y) % 3 == 0) ? 1.0f : 0.0f;
        }
    }
    const cv::Mat weight(5, 7, CV_32F, cv::Scalar(1.0f));

    CHECK(wzncc::weighted_zncc(templ, templ, weight) == Catch::Approx(1.0).margin(1e-12));

    cv::Mat inverted(5, 7, CV_32F);
    for (int y = 0; y < inverted.rows; ++y) {
        for (int x = 0; x < inverted.cols; ++x) {
            inverted.at<float>(y, x) = 1.0f - templ.at<float>(y, x);
        }
    }
    CHECK(wzncc::weighted_zncc(inverted, templ, weight) == Catch::Approx(-1.0).margin(1e-12));

    // 常量图两侧任一为零方差：分母 0 -> 0，不能返回 NaN。
    const cv::Mat constant_ink(5, 7, CV_32F, cv::Scalar(0.35f));
    CHECK(wzncc::weighted_zncc(constant_ink, templ, weight) == 0.0);
    const cv::Mat constant_templ(5, 7, CV_32F, cv::Scalar(0.60f));
    CHECK(wzncc::weighted_zncc(templ, constant_templ, weight) == 0.0);

    // 全权重 <= 1e-4 被跳过 -> Σw 为 0；只有一个像素有权重 -> 方差为 0。
    const cv::Mat tiny_weight(5, 7, CV_32F, cv::Scalar(1e-5f));
    CHECK(wzncc::weighted_zncc(templ, templ, tiny_weight) == 0.0);
    cv::Mat single_weight = cv::Mat::zeros(5, 7, CV_32F);
    single_weight.at<float>(2, 3) = 1.0f;
    CHECK(wzncc::weighted_zncc(templ, templ, single_weight) == 0.0);

    // 空图/尺寸不一致/掩码尺寸不一致都返回 0，不越界读取。
    CHECK(wzncc::weighted_zncc(cv::Mat(), templ, weight) == 0.0);
    CHECK(wzncc::weighted_zncc(templ, cv::Mat(4, 7, CV_32F), weight) == 0.0);
    CHECK(wzncc::weighted_zncc(templ, templ, cv::Mat(5, 6, CV_32F)) == 0.0);
    const cv::Mat wrong_mask(4, 7, CV_8U, cv::Scalar(0));
    CHECK(wzncc::weighted_zncc(templ, templ, weight, &wrong_mask, 0.25) == 0.0);

    // 掩码把全部像素权重乘 0 -> 与全零权重同判为 0；乘 1 不改变分数。
    const cv::Mat all_mask(5, 7, CV_8U, cv::Scalar(255));
    CHECK(wzncc::weighted_zncc(templ, templ, weight, &all_mask, 0.0) == 0.0);
    CHECK(wzncc::weighted_zncc(templ, templ, weight, &all_mask, 1.0) ==
          Catch::Approx(1.0).margin(1e-12));
}

TEST_CASE("wzncc: 谱线掩码降权抑制污染区且与旧公式一致", "[measure][staff][wzncc]") {
    // 9x9 模板：中心 5x5 墨块；权重覆盖 [1..7] 区域。
    cv::Mat templ = cv::Mat::zeros(9, 9, CV_32F);
    cv::Mat weight = cv::Mat::zeros(9, 9, CV_32F);
    for (int y = 1; y <= 7; ++y) {
        for (int x = 1; x <= 7; ++x) {
            weight.at<float>(y, x) = 1.0f;
        }
    }
    for (int y = 2; y <= 6; ++y) {
        for (int x = 2; x <= 6; ++x) {
            templ.at<float>(y, x) = 1.0f;
        }
    }
    // 左两列是附着墨（如横穿符头的谱线/符干），不降权会把有墨区误判成低相关。
    cv::Mat ink = templ.clone();
    cv::Mat mask = cv::Mat::zeros(9, 9, CV_8U);
    for (int y = 0; y < 9; ++y) {
        for (int x = 0; x <= 1; ++x) {
            ink.at<float>(y, x) = 1.0f;
            mask.at<uint8_t>(y, x) = 255;
        }
    }
    const double unmasked = wzncc::weighted_zncc(ink, templ, weight);
    const double masked = wzncc::weighted_zncc(ink, templ, weight, &mask, 0.25);
    CHECK(masked > unmasked);
    CHECK(masked > 0.9);
    check_same_score(masked, legacy_head_zncc(ink, templ, weight, &mask, 0.25));
}

TEST_CASE("wzncc: 权重/掩码组合与旧 head 实现等价（随机矩阵）", "[measure][staff][wzncc]") {
    std::mt19937 rng(20261214u);
    const int sizes[][2] = {{3, 4}, {7, 5}, {11, 29}, {24, 17}};
    int compared = 0;
    for (const auto& size : sizes) {
        const int rows = size[0];
        const int cols = size[1];
        const cv::Mat templ = random_mat(rows, cols, rng, 0.0f, 1.0f);
        const cv::Mat ink = random_mat(rows, cols, rng, 0.0f, 1.0f);
        cv::Mat weight = random_mat(rows, cols, rng, 0.0f, 1.0f);
        for (int y = 0; y < rows; ++y) {
            for (int x = 0; x < cols; ++x) {
                if (rng() % 5 == 0) {
                    weight.at<float>(y, x) = 0.0f; // 覆盖 w <= 1e-4 跳过分支
                }
            }
        }
        cv::Mat mask(rows, cols, CV_8U);
        for (int y = 0; y < rows; ++y) {
            for (int x = 0; x < cols; ++x) {
                mask.at<uint8_t>(y, x) = (rng() % 4 == 0) ? 255 : 0;
            }
        }
        check_same_score(wzncc::weighted_zncc(ink, templ, weight),
                         legacy_head_zncc(ink, templ, weight, nullptr, 1.0));
        check_same_score(wzncc::weighted_zncc(ink, templ, weight, &mask, 0.25),
                         legacy_head_zncc(ink, templ, weight, &mask, 0.25));
        compared += 2;
    }
    CHECK(compared == 8);
}

TEST_CASE("wzncc: 休止整行降权适配与旧公式等价", "[measure][staff][wzncc]") {
    constexpr int kTemplateH = 12;
    constexpr int kTemplateW = 9;
    std::vector<std::vector<uint8_t>> tmpl(kTemplateH, std::vector<uint8_t>(kTemplateW, 0));
    for (int y = 2; y <= 9; ++y) {
        for (int x = 2; x <= 6; ++x) {
            tmpl[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] = 1;
        }
    }
    const rest::RestTemplateMasks masks = rest::build_rest_masks(tmpl);
    REQUIRE(masks.templ.rows == kTemplateH);
    REQUIRE(masks.templ.cols == kTemplateW);
    REQUIRE(masks.weight.rows == kTemplateH);
    REQUIRE(masks.weight.cols == kTemplateW);
    // 权重语义：墨 1.0、1px 过渡 0.6、2–3px 外环 0.2（与旧实现相同）。
    CHECK(masks.templ.at<float>(5, 4) == 1.0f);
    CHECK(masks.weight.at<float>(5, 4) == 1.0f);
    CHECK(masks.weight.at<float>(1, 4) == 0.6f);
    CHECK(masks.weight.at<float>(0, 4) == 0.2f);

    constexpr int kBinaryH = 40;
    constexpr int kBinaryW = 48;
    cv::Mat binary = cv::Mat::zeros(kBinaryH, kBinaryW, CV_8U);
    std::mt19937 rng(424242u);
    for (int y = 0; y < kBinaryH; ++y) {
        for (int x = 0; x < kBinaryW; ++x) {
            binary.at<uint8_t>(y, x) = (rng() % 3 == 0) ? 255 : 0;
        }
    }
    // 几条整行全黑带：窗口覆盖到它们时触发 0.25 行降权（谱线/横梁横穿休止）。
    for (const int band_y : {7, 8, 9, 21, 30}) {
        for (int x = 0; x < kBinaryW; ++x) {
            binary.at<uint8_t>(band_y, x) = 255;
        }
    }

    int compared = 0;
    for (int y = 0; y + kTemplateH <= kBinaryH; y += 3) {
        for (int x = 0; x + kTemplateW <= kBinaryW; x += 4) {
            check_same_score(rest::rest_weighted_zncc(binary, masks, x, y),
                             legacy_rest_zncc(binary, masks, x, y));
            ++compared;
        }
    }
    CHECK(compared >= 80);

    // 越界与空模板返回 0（旧实现同边界）。
    CHECK(rest::rest_weighted_zncc(binary, masks, -1, 0) == 0.0);
    CHECK(rest::rest_weighted_zncc(binary, masks, 0, -1) == 0.0);
    CHECK(rest::rest_weighted_zncc(binary, masks, kBinaryW - kTemplateW + 1, 0) == 0.0);
    CHECK(rest::rest_weighted_zncc(binary, masks, 0, kBinaryH - kTemplateH + 1) == 0.0);
    const rest::RestTemplateMasks empty;
    CHECK(rest::rest_weighted_zncc(binary, empty, 0, 0) == 0.0);
}

TEST_CASE("wzncc: 符头 ±2px 局部对齐与旧实现等价", "[measure][staff][wzncc]") {
    cv::Mat templ(9, 11, CV_32F);
    for (int y = 0; y < templ.rows; ++y) {
        for (int x = 0; x < templ.cols; ++x) {
            templ.at<float>(y, x) = ((x * 3 + y * 5) % 7 < 3) ? 1.0f : 0.0f;
        }
    }
    const cv::Mat weight(9, 11, CV_32F, cv::Scalar(1.0f));
    cv::Mat ink = cv::Mat::zeros(25, 27, CV_32F);
    const int ox = 8;
    const int oy = 7;
    for (int y = 0; y < templ.rows; ++y) {
        for (int x = 0; x < templ.cols; ++x) {
            ink.at<float>(oy + y, ox + x) = templ.at<float>(y, x);
        }
    }
    cv::Mat line_mask = cv::Mat::zeros(25, 27, CV_8U);
    // 模板整体在 (ox,oy)，patch 起点故意偏 1px：±2px 对齐必须找到 1.0 的峰值。
    const double aligned = headscan::weighted_zncc_best(ink, templ, weight, line_mask,
                                                        cv::Rect(ox - 1, oy - 1, 11, 9), 0.25);
    CHECK(aligned == Catch::Approx(1.0).margin(1e-12));

    std::mt19937 rng(777u);
    const cv::Mat rand_ink = random_mat(25, 27, rng, 0.0f, 1.0f);
    const cv::Mat rand_weight = random_mat(9, 11, rng, 0.0f, 1.0f);
    cv::Mat rand_mask(25, 27, CV_8U);
    for (int y = 0; y < rand_mask.rows; ++y) {
        for (int x = 0; x < rand_mask.cols; ++x) {
            rand_mask.at<uint8_t>(y, x) = (rng() % 5 == 0) ? 255 : 0;
        }
    }
    // 含贴边 patch：部分 ±shift 越界被跳过，边界处理须与旧实现一致。
    const cv::Rect patches[] = {cv::Rect(0, 0, 11, 9), cv::Rect(8, 7, 11, 9),
                                cv::Rect(27 - 11, 25 - 9, 11, 9)};
    int compared = 0;
    for (const cv::Rect& patch : patches) {
        check_same_score(
            headscan::weighted_zncc_best(rand_ink, templ, rand_weight, rand_mask, patch, 0.25),
            legacy_head_best(rand_ink, templ, rand_weight, rand_mask, patch, 0.25));
        ++compared;
    }
    CHECK(compared == 3);
}

TEST_CASE("wzncc: 真实 staff 裁片新旧实现等价", "[measure][staff][wzncc][fixture]") {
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
    REQUIRE(binary.cols >= 40);
    REQUIRE(binary.rows >= 40);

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

    // 休止路径：真实裁片里取墨块当模板，按旧公式对拍行降权适配。
    constexpr int kTemplateW = 24;
    constexpr int kTemplateH = 32;
    const int x0 = std::clamp(anchor_x - kTemplateW / 2, 0, binary.cols - kTemplateW);
    const int y0 = std::clamp(anchor_y - kTemplateH / 2, 0, binary.rows - kTemplateH);
    std::vector<std::vector<uint8_t>> tmpl(kTemplateH, std::vector<uint8_t>(kTemplateW, 0));
    int ink = 0;
    for (int y = 0; y < kTemplateH; ++y) {
        for (int x = 0; x < kTemplateW; ++x) {
            const uint8_t value = binary.at<uint8_t>(y0 + y, x0 + x) != 0 ? 1 : 0;
            tmpl[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] = value;
            ink += value;
        }
    }
    REQUIRE(ink > 0);
    const rest::RestTemplateMasks masks = rest::build_rest_masks(tmpl);
    int rest_compared = 0;
    bool rest_done = false;
    for (int y = 0; y + kTemplateH <= binary.rows && !rest_done; y += 13) {
        for (int x = 0; x + kTemplateW <= binary.cols; x += 17) {
            check_same_score(rest::rest_weighted_zncc(binary, masks, x, y),
                             legacy_rest_zncc(binary, masks, x, y));
            ++rest_compared;
            if (rest_compared >= 120) {
                rest_done = true;
                break;
            }
        }
    }
    CHECK(rest_compared >= 100);

    // 符头路径：灰度真实裁片当墨强度，局部 patch 对拍 ±2px 对齐。
    cv::Mat ink_full;
    gray.convertTo(ink_full, CV_32F, 1.0 / 255.0);
    constexpr int kHeadW = 11;
    constexpr int kHeadH = 9;
    const int hx = std::clamp(anchor_x - kHeadW / 2, 0, binary.cols - kHeadW);
    const int hy = std::clamp(anchor_y - kHeadH / 2, 0, binary.rows - kHeadH);
    const cv::Rect head_patch(hx, hy, kHeadW, kHeadH);
    const cv::Mat head_templ = ink_full(head_patch).clone();
    const cv::Mat head_weight(kHeadH, kHeadW, CV_32F, cv::Scalar(1.0f));
    const cv::Mat line_mask = cv::Mat::zeros(binary.rows, binary.cols, CV_8U);
    const double head_actual = headscan::weighted_zncc_best(ink_full, head_templ, head_weight,
                                                            line_mask, head_patch, 0.25);
    const double head_expected =
        legacy_head_best(ink_full, head_templ, head_weight, line_mask, head_patch, 0.25);
    check_same_score(head_actual, head_expected);
    CHECK(head_actual == Catch::Approx(1.0).margin(1e-9));
}
