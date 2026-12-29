// review 标签布局：占用矩形避让（上/下/右/左/偏移）、超长截断为前缀+...、正常输出确定。
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "catch_amalgamated.hpp"
#include "image.hpp"
#include "io.hpp"

namespace common = aiaomr::common;
namespace fs = std::filesystem;

using aiaomr::test_support::read_bytes;
using aiaomr::test_support::ScratchDir;
using aiaomr::test_support::white_image;

namespace {

struct LabelSpec {
    common::Rect bbox;
    std::string label;
    std::string color;
};

// row_label 只画标签、不画几何，便于在纯白底上按连通域观察标签矩形。
common::ReviewDoc label_only_doc(int width, int height, const std::vector<LabelSpec>& labels) {
    common::ReviewDoc doc;
    doc.layer = "measure";
    common::ReviewPage page;
    page.file = "page_001.measure.review.png";
    page.image = white_image(width, height);
    page.draw_legend = false;
    for (const LabelSpec& spec : labels) {
        page.items.push_back(common::ReviewItem{"row_label", spec.bbox, spec.color, spec.label,
                                                std::nullopt, std::nullopt});
    }
    doc.pages.push_back(std::move(page));
    return doc;
}

// 白底上非白像素的 4 邻域连通域（标签背景/文字/下划线）；返回每个连通域的 bbox。
std::vector<common::Rect> ink_components(const common::Image& image) {
    const int width = image.width;
    const int height = image.height;
    std::vector<std::uint8_t> seen(static_cast<std::size_t>(width) * height, 0);
    const auto is_ink = [&image](int x, int y) {
        const std::uint8_t* pixel = image.pixel(x, y);
        for (int channel = 0; channel < image.channels; ++channel) {
            if (pixel[channel] < 250) {
                return true;
            }
        }
        return false;
    };
    std::vector<common::Rect> components;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::size_t start = static_cast<std::size_t>(y) * width + x;
            if (seen[start] != 0 || !is_ink(x, y)) {
                continue;
            }
            int min_x = x;
            int max_x = x;
            int min_y = y;
            int max_y = y;
            std::vector<std::pair<int, int>> stack{{x, y}};
            seen[start] = 1;
            while (!stack.empty()) {
                const auto [cx, cy] = stack.back();
                stack.pop_back();
                min_x = std::min(min_x, cx);
                max_x = std::max(max_x, cx);
                min_y = std::min(min_y, cy);
                max_y = std::max(max_y, cy);
                const int dx[4] = {1, -1, 0, 0};
                const int dy[4] = {0, 0, 1, -1};
                for (int dir = 0; dir < 4; ++dir) {
                    const int nx = cx + dx[dir];
                    const int ny = cy + dy[dir];
                    if (nx < 0 || ny < 0 || nx >= width || ny >= height) {
                        continue;
                    }
                    const std::size_t index = static_cast<std::size_t>(ny) * width + nx;
                    if (seen[index] != 0 || !is_ink(nx, ny)) {
                        continue;
                    }
                    seen[index] = 1;
                    stack.emplace_back(nx, ny);
                }
            }
            components.push_back(common::Rect{min_x, min_y, max_x - min_x + 1, max_y - min_y + 1});
        }
    }
    return components;
}

bool rects_overlap(const common::Rect& a, const common::Rect& b) {
    return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height &&
           b.y < a.y + a.height;
}

common::Image render_label_page(const common::ReviewDoc& doc, const fs::path& dir) {
    REQUIRE(common::write_review(doc, dir).ok());
    const auto decoded = common::decode_image(dir / "page_001.measure.review.png");
    REQUIRE(decoded.ok());
    return decoded.value();
}

} // namespace

TEST_CASE("review 标签避让：冲突 bbox 的标签矩形互不重叠，依次尝试上/下/右/左",
          "[common][review][label]") {
    ScratchDir dir("aiaomr_common_review_write_tmp/label_avoid");
    const common::Rect anchor{100, 80, 40, 20};
    const common::ReviewDoc doc = label_only_doc(420, 200,
                                                 {{anchor, "A:12", "#F28C28"},
                                                  {anchor, "E:6", "#F28C28"},
                                                  {anchor, "G:3", "#F28C28"},
                                                  {anchor, "D:5", "#F28C28"}});
    const common::Image image = render_label_page(doc, dir);
    const std::vector<common::Rect> boxes = ink_components(image);
    REQUIRE(boxes.size() == 4);
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        for (std::size_t j = i + 1; j < boxes.size(); ++j) {
            CHECK_FALSE(rects_overlap(boxes[i], boxes[j]));
        }
    }
    int above = 0;
    int below = 0;
    int right = 0;
    int left = 0;
    for (const common::Rect& box : boxes) {
        if (box.x == anchor.x - 3 && box.y + box.height <= anchor.y) {
            ++above;
        }
        if (box.y >= anchor.y + anchor.height) {
            ++below;
        }
        if (box.x >= anchor.x + anchor.width) {
            ++right;
        }
        if (box.x + box.width <= anchor.x) {
            ++left;
        }
    }
    CHECK(above == 1);
    CHECK(below == 1);
    CHECK(right == 1);
    CHECK(left == 1);
}

TEST_CASE("review 标签避让：TAB 数字与 slide 标签同 bbox 时下方避让", "[common][review][label]") {
    ScratchDir dir("aiaomr_common_review_write_tmp/label_avoid_slide");
    const common::Rect anchor{100, 80, 40, 20};
    const common::ReviewDoc doc = label_only_doc(
        420, 200, {{anchor, "A:12", "#F28C28"}, {anchor, "slide up A:12", "#FFD400"}});
    const common::Image image = render_label_page(doc, dir);
    const std::vector<common::Rect> boxes = ink_components(image);
    REQUIRE(boxes.size() == 2);
    CHECK_FALSE(rects_overlap(boxes[0], boxes[1]));
    const auto above = std::any_of(boxes.begin(), boxes.end(), [&anchor](const common::Rect& box) {
        return box.x == anchor.x - 3 && box.y + box.height <= anchor.y;
    });
    const auto below = std::any_of(boxes.begin(), boxes.end(), [&anchor](const common::Rect& box) {
        return box.y >= anchor.y + anchor.height;
    });
    CHECK(above);
    CHECK(below);
}

TEST_CASE("review 超长标签截断为最长前缀+...，JSON 保留完整 label 与 bbox",
          "[common][review][label]") {
    ScratchDir dir("aiaomr_common_review_write_tmp/label_truncate");
    const common::Rect anchor{4, 30, 20, 10};
    const std::string full_label = "slide up A:12";
    const common::Image image =
        render_label_page(label_only_doc(100, 80, {{anchor, full_label, "#FFD400"}}), dir);
    const auto parsed = common::parse_json_file(dir / "annotations.json");
    REQUIRE(parsed.ok());
    REQUIRE(parsed.value()["items"].size() == 1);
    CHECK(parsed.value()["items"][0]["label"] == full_label);
    CHECK(parsed.value()["items"][0]["bbox"] == common::Json::array({4, 30, 24, 40}));
    const std::vector<common::Rect> boxes = ink_components(image);
    REQUIRE(boxes.size() == 1);
    CHECK(boxes[0].x >= 0);
    CHECK(boxes[0].x + boxes[0].width <= image.width);
    // 找出实际绘制的“前缀+...”：同画布同 anchor 逐像素比对候选；首个匹配即最长可放前缀。
    int matched_prefix = -1;
    for (std::size_t prefix = 0; prefix < full_label.size(); ++prefix) {
        const std::string candidate = full_label.substr(0, prefix) + "...";
        const common::Image candidate_image =
            render_label_page(label_only_doc(100, 80, {{anchor, candidate, "#FFD400"}}), dir);
        if (candidate_image.pixels == image.pixels) {
            matched_prefix = static_cast<int>(prefix);
            break;
        }
    }
    REQUIRE(matched_prefix > 0);
    CHECK(matched_prefix < static_cast<int>(full_label.size()));
    // 再多保留一个字符就不该还能原样放下：渲染“前缀+1+...”会回退到同一截断结果。
    const std::string longer = full_label.substr(0, matched_prefix + 1) + "...";
    const common::Image longer_image =
        render_label_page(label_only_doc(100, 80, {{anchor, longer, "#FFD400"}}), dir);
    CHECK(longer_image.pixels == image.pixels);
}

TEST_CASE("review 正常标签仍在 bbox 上方左对齐，输出逐字节确定", "[common][review][label]") {
    ScratchDir first_dir("aiaomr_common_review_write_tmp/label_normal_a");
    ScratchDir second_dir("aiaomr_common_review_write_tmp/label_normal_b");
    const common::Rect first{40, 60, 20, 10};
    const common::Rect second{220, 140, 20, 10};
    const common::ReviewDoc doc =
        label_only_doc(400, 220, {{first, "M1", "#FF4D4F"}, {second, "r8", "#00FFFF"}});
    const common::Image image = render_label_page(doc, first_dir);
    render_label_page(doc, second_dir);
    CHECK(read_bytes(first_dir / "page_001.measure.review.png") ==
          read_bytes(second_dir / "page_001.measure.review.png"));
    const std::vector<common::Rect> boxes = ink_components(image);
    REQUIRE(boxes.size() == 2);
    const auto has_above_left = [&boxes](const common::Rect& anchor) {
        return std::any_of(boxes.begin(), boxes.end(), [&anchor](const common::Rect& box) {
            return box.x == anchor.x - 3 && box.y + box.height <= anchor.y;
        });
    };
    CHECK(has_above_left(first));
    CHECK(has_above_left(second));
}
