// 非 TAB（non_tab）宽口径训练候选导出测试：覆盖小节号、多小节计数、tempo、
// repeat/ending 文字带、tuplet 邻域五源，验证 schema、无预测标签、mask 尺寸与确定性。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/glyph_match/glyph_match.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../support.hpp"
#include "../../internal/printed.hpp"
#include "../../internal/structure_marks.hpp"
#include "../../internal/system_detect.hpp"

namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;
namespace common = aiaomr::common;
namespace fs = std::filesystem;

namespace {

constexpr uint8_t kPaper = 250;
constexpr uint8_t kStaffInk = 60;
constexpr uint8_t kInk = 100;
constexpr double kCut = 195.0;
constexpr double kDeg = 15.0;

void draw_scaled_digit(detail::Gray& gray, int digit, int x, int y, int height, int width,
                       uint8_t ink) {
    const auto& bits = common::glyph_match::digit_bitmap(digit);
    for (int py = 0; py < height; ++py) {
        for (int px = 0; px < width; ++px) {
            const int sy = (py * 24) / height;
            const int sx = (px * 16) / width;
            if (bits[static_cast<std::size_t>(sy) * 16 + static_cast<std::size_t>(sx)] != 0) {
                skeleton::test_support::plot(gray, x + px, y + py, ink);
            }
        }
    }
}

struct Fixture {
    detail::Gray gray;
    detail::SystemCore system;
    std::vector<common::Rect> boxes;
    std::vector<int> box_global{101, 202};
    detail::StructureMarks marks;
};

Fixture make_fixture() {
    Fixture f;
    f.gray = skeleton::test_support::blank_page(420, 320, kPaper);
    f.system.deg = kDeg;
    f.system.staff_lines = {140.0f, 155.0f, 170.0f, 185.0f, 200.0f};
    for (const float line : f.system.staff_lines) {
        skeleton::test_support::plot_row(f.gray, static_cast<int>(line), 1, kStaffInk);
    }
    f.boxes = {common::Rect{40, 130, 110, 80}, common::Rect{150, 130, 120, 80}};

    // 1. 印刷小节号候选：box0 上方小数字 5（高 12 = 0.8deg，宽 8）
    draw_scaled_digit(f.gray, 5, 60, 122, 12, 8, kInk);

    // 2. 多小节计数：box1 内粗条（y 143..151 连续）+ 上方宽体计数数字（宽 32、高 33，
    //    宽高比 0.97 超出 number_tokens 的 0.90 上限，因此不会被 pm 源先抢走）
    for (int y = 143; y <= 151; ++y) {
        for (int x = 153; x <= 267; ++x) {
            skeleton::test_support::plot(f.gray, x, y, kStaffInk);
        }
    }
    draw_scaled_digit(f.gray, 3, 190, 98, 33, 32, kInk);

    // 3. tempo 候选：TempoText.area 放在谱线上方远处（y 38..62，避开号带与文字带）
    f.marks.tempo_text.push_back(detail::TempoText{0, 120, common::Rect{60, 38, 60, 24}});
    draw_scaled_digit(f.gray, 1, 66, 44, 14, 8, kInk);
    draw_scaled_digit(f.gray, 2, 88, 44, 14, 8, kInk);

    // 4. repeat_ending 候选：放在末格右侧、number_tokens x 带之外、text_band 之内
    //    （boxes.back().x1()=270；number band x1=271，text band x1=270+45=315）
    draw_scaled_digit(f.gray, 4, 285, 108, 14, 8, kInk);

    // 5. tuplet 候选：谱线上方带（y 118..128，在谱线顶 140 之上）。画成宽形 18x10（aspect 1.8），
    //    才不会被 number/text 带的 aspect 上限先收走，能留在 tuplet 源里。
    draw_scaled_digit(f.gray, 3, 96, 118, 10, 10, kInk);
    draw_scaled_digit(f.gray, 3, 104, 118, 10, 10, kInk);
    for (int x = 98; x <= 112; ++x) {
        skeleton::test_support::plot(f.gray, x, 123, kInk);
    }

    // 6. 旧 tuplet「谱表内腔」样本（y 158..169，在谱线 155 与 170 之间）：五线内不再产出候选。
    draw_scaled_digit(f.gray, 3, 118, 158, 11, 8, kInk);
    return f;
}

std::map<std::string, std::string> snapshot_files(const fs::path& dir) {
    std::map<std::string, std::string> out;
    for (const auto& entry : fs::recursive_directory_iterator(dir)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        std::ifstream in(entry.path(), std::ios::binary);
        out[fs::relative(entry.path(), dir).generic_string()] =
            std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    return out;
}

int export_fixture(const Fixture& f, const fs::path& dir) {
    auto res =
        detail::export_system_nontab_candidates(f.gray, f.system, f.boxes, f.box_global, f.marks,
                                                kCut, skeleton::SkeletonThresholds{}, 0, 1, 0, dir);
    REQUIRE(res);
    return res.value();
}

} // namespace

TEST_CASE("skeleton training export: exports five non_tab sources without labels, deterministic",
          "[skeleton][dataset][non_tab]") {
    const fs::path root = fs::temp_directory_path() / "aiaomr_skeleton_training_export_unit_test";
    std::error_code ec;
    fs::remove_all(root, ec);
    const Fixture f = make_fixture();
    const fs::path exp1 = root / "exp1";
    const int count1 = export_fixture(f, exp1);
    REQUIRE(count1 >= 6);

    std::map<std::string, int> source_counts;
    std::vector<common::Rect> rects;
    for (const auto& entry : fs::directory_iterator(exp1 / "nontab_items")) {
        const auto parsed = common::parse_json_file(entry.path());
        REQUIRE(parsed);
        const common::Json& j = parsed.value();
        CHECK(j.at("schema_version") == 3);
        CHECK(j.at("kind") == "nontab_glyph_training_item");
        CHECK(j.at("source_group") == "non_tab");
        CHECK(j.at("coord_space") == "skeleton_virtual_page");
        CHECK(j.at("bbox_format") == "[x, y, x1, y1]");
        CHECK(j.at("page") == 0);
        CHECK(j.at("system_index") == 1);
        CHECK(j.at("mask_ink_value") == 255);
        CHECK(j.at("gray_polarity") == "ink_dark");
        CHECK_FALSE(j.contains("label"));
        CHECK_FALSE(j.contains("value"));
        CHECK_FALSE(j.contains("digits"));
        CHECK_FALSE(j.contains("bpm"));
        CHECK_FALSE(j.contains("count"));
        CHECK_FALSE(j.contains("pass"));
        const int cell_index = j.at("cell_index").get<int>();
        CHECK((cell_index == 101 || cell_index == 202 || cell_index == 0));

        const std::string source = j.at("source").get<std::string>();
        source_counts[source] += 1;

        const auto bbox = j.at("bbox");
        const int bx0 = bbox.at(0).get<int>();
        const int by0 = bbox.at(1).get<int>();
        const int bx1 = bbox.at(2).get<int>();
        const int by1 = bbox.at(3).get<int>();
        CHECK(j.at("width") == bx1 - bx0);
        CHECK(j.at("height") == by1 - by0);
        // 五线内样本（中心落在五线带内或与带重叠 >= 一半高度）不得进入候选。
        {
            constexpr int staff_top = 140;
            constexpr int staff_bottom = 200;
            const int center_y = (by0 + by1) / 2;
            CHECK((center_y < staff_top || center_y > staff_bottom));
            const int staff_overlap =
                std::max(0, std::min(by1, staff_bottom) - std::max(by0, staff_top));
            CHECK(staff_overlap * 2 < (by1 - by0));
        }
        rects.push_back(common::Rect{bx0, by0, bx1 - bx0, by1 - by0});
        const auto decoded = common::decode_image(exp1 / j.at("mask_path").get<std::string>());
        REQUIRE(decoded);
        CHECK(decoded.value().width == bx1 - bx0);
        CHECK(decoded.value().height == by1 - by0);
        bool any_ink = false;
        for (int y = 0; y < decoded.value().height; ++y) {
            for (int x = 0; x < decoded.value().width; ++x) {
                if (decoded.value().pixel(x, y)[0] == 255) {
                    any_ink = true;
                }
            }
        }
        CHECK(any_ink);

        // 上下文裁剪：包含候选 bbox、尺寸与页面边界自洽、保留候选区墨迹（灰度页而非二值 mask）
        const auto cbox = j.at("context_bbox");
        const int cx0 = cbox.at(0).get<int>();
        const int cy0 = cbox.at(1).get<int>();
        const int cx1 = cbox.at(2).get<int>();
        const int cy1 = cbox.at(3).get<int>();
        CHECK(cx0 >= 0);
        CHECK(cy0 >= 0);
        CHECK(cx1 <= 420);
        CHECK(cy1 <= 320);
        CHECK(cx0 <= bx0);
        CHECK(cy0 <= by0);
        CHECK(cx1 >= bx1);
        CHECK(cy1 >= by1);
        CHECK(j.at("context_width") == cx1 - cx0);
        CHECK(j.at("context_height") == cy1 - cy0);
        const auto context_decoded =
            common::decode_image(exp1 / j.at("context_path").get<std::string>());
        REQUIRE(context_decoded);
        const common::Image context_image = context_decoded.value();
        CHECK(context_image.width == cx1 - cx0);
        CHECK(context_image.height == cy1 - cy0);
        bool context_candidate_ink = false;
        for (int y = by0; y < by1; ++y) {
            for (int x = bx0; x < bx1; ++x) {
                if (context_image.pixel(x - cx0, y - cy0)[0] < 128) {
                    context_candidate_ink = true;
                }
            }
        }
        CHECK(context_candidate_ink);

        // 灰度字形：尺寸 = bbox，与上下文同源，像素逐点一致（ink 暗、纸亮）。
        const auto gray_decoded =
            common::decode_image(exp1 / j.at("gray_path").get<std::string>());
        REQUIRE(gray_decoded);
        const common::Image gray_image = gray_decoded.value();
        REQUIRE(gray_image.width == bx1 - bx0);
        REQUIRE(gray_image.height == by1 - by0);
        bool gray_matches_context = true;
        bool gray_ink = false;
        bool gray_paper = false;
        for (int y = 0; y < gray_image.height; ++y) {
            for (int x = 0; x < gray_image.width; ++x) {
                const uint8_t value = gray_image.pixel(x, y)[0];
                if (value != context_image.pixel(bx0 - cx0 + x, by0 - cy0 + y)[0]) {
                    gray_matches_context = false;
                }
                if (value < 128)
                    gray_ink = true;
                if (value > 200)
                    gray_paper = true;
            }
        }
        CHECK(gray_matches_context);
        CHECK(gray_ink);
        CHECK(gray_paper);
    }

    CHECK(source_counts["printed_measure"] >= 1);
    CHECK(source_counts["multi_rest_count"] >= 1);
    CHECK(source_counts["tempo"] >= 1);
    CHECK(source_counts["repeat_ending"] >= 1);
    CHECK(source_counts["tuplet"] >= 1);

    for (std::size_t i = 0; i < rects.size(); ++i) {
        for (std::size_t k = i + 1; k < rects.size(); ++k) {
            const common::Rect inter = common::intersect(rects[i], rects[k]);
            CHECK(inter.area() * 2 < std::min(rects[i].area(), rects[k].area()));
        }
    }

    SECTION("second run produces byte-identical file set") {
        const fs::path exp2 = root / "exp2";
        export_fixture(f, exp2);
        CHECK(snapshot_files(exp1) == snapshot_files(exp2));
    }
    fs::remove_all(root, ec);
}
