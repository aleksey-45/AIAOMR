// 错位二度和弦分组 + 和弦级附点关联回归：
// - 真实 fixture：M21 错位三音和弦（3 头共享 stem 231.5，3 dots 全关联）、M29/M45/M56
//   （此前 stem 漏掉的错位二度头并入共享 stem；并组后小节时值恰满 3840，见 task-19 E2E）；
// - 合成：错位二度三音和弦并组；普通 16 分序列（各自 stem）不合组；同 x 上下双声部保持独立；
// - 和弦级 dots：同 stem 组以最右头为水平锚点按 y 匹配到各成员；stems 为空退化为逐头窗口。
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../../internal/dot_scan.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace staff = aiaomr::measure::detail::staff;

namespace {

std::filesystem::path fixture_dir() {
    return std::filesystem::path(__FILE__).parent_path().parent_path() / "fixtures";
}

skeleton::MeasureInput load_crop(const char* name, int index, float deg, std::vector<float> lines) {
    auto decoded = common::decode_image(fixture_dir() / name);
    REQUIRE(decoded.ok());
    skeleton::MeasureInput crop;
    crop.index = index;
    crop.deg = deg;
    crop.image = decoded.take();
    crop.staff_lines = std::move(lines);
    return crop;
}

const measure::NoteHead* head_near(const measure::StaffSymbols& symbols, double cx, double cy,
                                   double tolerance = 3.0) {
    const measure::NoteHead* best = nullptr;
    double best_dist = tolerance;
    for (const measure::NoteHead& head : symbols.noteheads) {
        const double dist = std::hypot(head.cx - cx, head.cy - cy);
        if (dist <= best_dist) {
            best_dist = dist;
            best = &head;
        }
    }
    return best;
}

const measure::Stem* stem_near(const measure::StaffSymbols& symbols, double x,
                               double tolerance = 3.0) {
    for (const measure::Stem& stem : symbols.stems) {
        if (std::abs(stem.x - x) <= tolerance) {
            return &stem;
        }
    }
    return nullptr;
}

std::vector<float> member_cys(const measure::StaffSymbols& symbols, const measure::Stem& stem) {
    std::vector<float> cys;
    for (const int index : stem.notehead_indices) {
        cys.push_back(symbols.noteheads[static_cast<std::size_t>(index)].cy);
    }
    std::sort(cys.begin(), cys.end());
    return cys;
}

constexpr double kDeg = 20.0;
constexpr int kWidth = 280;
constexpr int kHeight = 190;
constexpr int kStaffTop = 60;
constexpr uint8_t kPaper = 245;
constexpr uint8_t kInk = 30;

common::Image blank_image() {
    common::Image image;
    image.width = kWidth;
    image.height = kHeight;
    image.channels = 1;
    image.pixels.assign(static_cast<std::size_t>(kWidth) * kHeight, kPaper);
    return image;
}

void plot(common::Image& image, int x, int y) {
    if (x < 0 || y < 0 || x >= image.width || y >= image.height) {
        return;
    }
    image.row(y)[x] = kInk;
}

void fill_ellipse(common::Image& image, double cx, double cy, double a, double b,
                  double angle_deg) {
    const double theta = angle_deg * 3.14159265358979323846 / 180.0;
    const double cs = std::cos(theta);
    const double sn = std::sin(theta);
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const double dx = x - cx;
            const double dy = y - cy;
            const double lx = dx * cs + dy * sn;
            const double ly = -dx * sn + dy * cs;
            if ((lx * lx) / (a * a) + (ly * ly) / (b * b) <= 1.0) {
                plot(image, x, y);
            }
        }
    }
}

void draw_staff(common::Image& image) {
    for (int line = 0; line < 5; ++line) {
        const int y = kStaffTop + static_cast<int>(std::lround(line * kDeg));
        for (int x = 0; x < image.width; ++x) {
            plot(image, x, y);
            plot(image, x, y + 1);
        }
    }
}

// 实心符头：半宽 0.66deg、旋转 -35°，与真实符头/符干几何同量级。
void draw_filled_head(common::Image& image, double cx, double cy) {
    fill_ellipse(image, cx, cy, 0.66 * kDeg, 0.66 * kDeg * 0.6, -35.0);
}

void draw_stem(common::Image& image, int x, int from_y, int to_y) {
    for (int y = from_y; y <= to_y; ++y) {
        plot(image, x, y);
        plot(image, x + 1, y);
    }
}

skeleton::MeasureInput make_crop(common::Image image) {
    skeleton::MeasureInput crop;
    crop.index = 1;
    crop.deg = static_cast<float>(kDeg);
    crop.image = std::move(image);
    for (int line = 0; line < 5; ++line) {
        crop.staff_lines.push_back(static_cast<float>(kStaffTop) + line * static_cast<float>(kDeg));
    }
    return crop;
}

measure::Result<measure::StaffSymbols> read_symbols(common::Image image) {
    return measure::read_staff_symbols(make_crop(std::move(image)), measure::StaffSymbolOptions{});
}

} // namespace

TEST_CASE("chord group: M21 错位三音和弦共享 stem，3 dots 按 y 关联到各成员",
          "[measure][staff][chord][dots]") {
    const skeleton::MeasureInput crop = load_crop("tempruyuan_m21_staggered_chord.staff.png", 21,
                                                  30.0f, {113.0f, 143.0f, 174.0f, 204.0f, 234.0f});
    const auto read = measure::read_staff_symbols(crop, measure::StaffSymbolOptions{});
    REQUIRE(read);
    const measure::StaffSymbols& symbols = read.value();
    REQUIRE(symbols.noteheads.size() == 13);

    // 三个头共干：stem≈231.5 up，成员按 y 升序 = (251,204) top、(217,219.5) middle、(214,251)
    // lower。
    const measure::Stem* chord = stem_near(symbols, 231.5, 1.5);
    REQUIRE(chord != nullptr);
    CHECK(chord->up);
    REQUIRE(chord->notehead_indices.size() == 3);
    const std::vector<float> expected_cy{204.0f, 219.5f, 251.0f};
    const std::vector<float> expected_cx{251.0f, 217.0f, 214.0f};
    for (std::size_t k = 0; k < expected_cy.size(); ++k) {
        const measure::NoteHead& head =
            symbols.noteheads[static_cast<std::size_t>(chord->notehead_indices[k])];
        CHECK(head.cy == Catch::Approx(expected_cy[k]).margin(1.5));
        CHECK(head.cx == Catch::Approx(expected_cx[k]).margin(1.5));
        CHECK(head.fill == measure::NoteHeadFill::kFilled);
        CHECK(head.dot_count == 1);
        CHECK(head.dotted);
    }
    CHECK(head_near(symbols, 217.0, 219.5, 3.0) != nullptr);

    // 和弦级 dot 列：x≈290.4 的 3 个点分别按 y 匹配 top/middle/lower 三头（旧逐头窗口漏
    // lower/middle）。
    std::vector<int> dotted_members;
    for (const measure::DotMark& dot : symbols.dots) {
        if (std::abs(dot.center_x - 290.4f) > 2.0f) {
            continue;
        }
        REQUIRE(dot.notehead_index >= 0);
        const measure::NoteHead& head =
            symbols.noteheads[static_cast<std::size_t>(dot.notehead_index)];
        const float target_y =
            head.position == measure::NoteHeadPosition::kOnLine ? head.cy - 0.5f * 30.0f : head.cy;
        CHECK(std::abs(dot.center_y - target_y) <= 0.4f * 30.0f);
        dotted_members.push_back(dot.notehead_index);
    }
    REQUIRE(dotted_members.size() == 3);
    std::sort(dotted_members.begin(), dotted_members.end());
    std::vector<int> chord_members = chord->notehead_indices;
    std::sort(chord_members.begin(), chord_members.end());
    CHECK(dotted_members == chord_members);
    // 其余 5 个点（首和弦 3 个 + 第 4 组 2 个）保持关联，不串。
    CHECK(symbols.dots.size() == 8);
}

TEST_CASE("chord group: M29 错位二度头并入共享 stem（20 头/16 干，1 个 3 头组）",
          "[measure][staff][chord]") {
    const skeleton::MeasureInput crop = load_crop("tempruyuan_m29_staggered_chord.staff.png", 29,
                                                  30.0f, {98.0f, 128.0f, 158.0f, 189.0f, 219.0f});
    const auto read = measure::read_staff_symbols(crop, measure::StaffSymbolOptions{});
    REQUIRE(read);
    const measure::StaffSymbols& symbols = read.value();
    REQUIRE(symbols.noteheads.size() == 20);
    REQUIRE(symbols.stems.size() == 16);
    const measure::Stem* chord = stem_near(symbols, 607.0, 1.5);
    REQUIRE(chord != nullptr);
    CHECK(chord->up);
    REQUIRE(chord->notehead_indices.size() == 3);
    const std::vector<float> expected_cy{143.5f, 160.0f, 189.5f};
    const std::vector<float> cys = member_cys(symbols, *chord);
    REQUIRE(cys.size() == expected_cy.size());
    for (std::size_t k = 0; k < expected_cy.size(); ++k) {
        CHECK(cys[k] == Catch::Approx(expected_cy[k]).margin(1.5));
    }
    // 新并入的是错位二度头 (627,143.5)；原两头 (589,160)/(589.5,189.5) 保留。
    CHECK(head_near(symbols, 627.0, 143.5, 3.0) != nullptr);
    CHECK(head_near(symbols, 589.0, 160.0, 3.0) != nullptr);
    CHECK(head_near(symbols, 589.5, 189.5, 3.0) != nullptr);
    int three_member_stems = 0;
    for (const measure::Stem& stem : symbols.stems) {
        if (stem.notehead_indices.size() == 3) {
            ++three_member_stems;
        }
    }
    CHECK(three_member_stems == 1);
}

TEST_CASE("chord group: M45 错位二度头并入共享 stem（20 头/9 干，1 个 3 头组）",
          "[measure][staff][chord]") {
    const skeleton::MeasureInput crop = load_crop("tempruyuan_m45_staggered_chord.staff.png", 45,
                                                  30.0f, {95.0f, 125.0f, 156.0f, 186.0f, 216.0f});
    const auto read = measure::read_staff_symbols(crop, measure::StaffSymbolOptions{});
    REQUIRE(read);
    const measure::StaffSymbols& symbols = read.value();
    REQUIRE(symbols.noteheads.size() == 20);
    REQUIRE(symbols.stems.size() == 9);
    const measure::Stem* chord = stem_near(symbols, 181.0, 1.5);
    REQUIRE(chord != nullptr);
    CHECK(chord->up);
    REQUIRE(chord->notehead_indices.size() == 3);
    const std::vector<float> expected_cy{217.0f, 232.5f, 262.0f};
    const std::vector<float> cys = member_cys(symbols, *chord);
    REQUIRE(cys.size() == expected_cy.size());
    for (std::size_t k = 0; k < expected_cy.size(); ++k) {
        CHECK(cys[k] == Catch::Approx(expected_cy[k]).margin(1.5));
    }
    // 新并入的是错位二度头 (200,217)；原两头 (164,262)/(166,232.5) 保留。
    CHECK(head_near(symbols, 200.0, 217.0, 3.0) != nullptr);
    CHECK(head_near(symbols, 164.0, 262.0, 3.0) != nullptr);
    CHECK(head_near(symbols, 166.0, 232.5, 3.0) != nullptr);
}

TEST_CASE("chord group: M56 六个错位二度头分别并入共享 stem（58 头/15 干，6 个 4 头组）",
          "[measure][staff][chord]") {
    const skeleton::MeasureInput crop = load_crop("tempruyuan_m56_staggered_chords.staff.png", 56,
                                                  30.0f, {129.0f, 159.0f, 189.0f, 220.0f, 250.0f});
    const auto read = measure::read_staff_symbols(crop, measure::StaffSymbolOptions{});
    REQUIRE(read);
    const measure::StaffSymbols& symbols = read.value();
    REQUIRE(symbols.noteheads.size() == 58);
    REQUIRE(symbols.stems.size() == 15);
    const std::vector<double> chord_xs{243.0, 334.0, 425.0, 516.5, 607.5, 699.0};
    for (const double x : chord_xs) {
        const measure::Stem* chord = stem_near(symbols, x, 1.5);
        REQUIRE(chord != nullptr);
        REQUIRE(chord->notehead_indices.size() == 4);
        // 错位头在共享 stem 右侧（cx 比 stem x 大 ~19px、cy≈220 的线上音），是第 4 个成员。
        const measure::NoteHead* staggered = nullptr;
        for (const int index : chord->notehead_indices) {
            const measure::NoteHead& head = symbols.noteheads[static_cast<std::size_t>(index)];
            if (head.cx > chord->x + 12.0f && std::abs(head.cy - 220.0f) <= 3.0f) {
                staggered = &head;
            }
        }
        REQUIRE(staggered != nullptr);
    }
}

TEST_CASE("chord group: 合成错位二度三音和弦并入共享 stem（3 头），不拆成多拍",
          "[measure][staff][chord]") {
    common::Image image = blank_image();
    draw_staff(image);
    draw_filled_head(image, 70.0, 150.0); // lower：间 4
    draw_filled_head(image, 74.0, 130.0); // middle：间 3（与 lower 同 x 簇）
    draw_filled_head(image, 95.0, 120.0); // upper：线 3，错位到共享 stem 右侧（与 middle 二度）
    draw_stem(image, 81, 40, 142);
    const auto read = read_symbols(std::move(image));
    REQUIRE(read);
    REQUIRE(read.value().noteheads.size() == 3);
    REQUIRE(read.value().stems.size() == 1);
    const measure::Stem& stem = read.value().stems[0];
    CHECK(stem.up);
    CHECK(stem.x == Catch::Approx(81.5).margin(2.0));
    REQUIRE(stem.notehead_indices.size() == 3);
    // 成员按 y 升序：upper(120) → middle(130) → lower(150)。
    const std::vector<float> expected_cy{120.0f, 130.0f, 150.0f};
    for (std::size_t k = 0; k < expected_cy.size(); ++k) {
        const measure::NoteHead& head =
            read.value().noteheads[static_cast<std::size_t>(stem.notehead_indices[k])];
        CHECK(head.cy == Catch::Approx(expected_cy[k]).margin(2.0));
    }
}

TEST_CASE("chord group: 普通 16 分序列（相邻音级、各自符干）不得并成和弦",
          "[measure][staff][chord]") {
    common::Image image = blank_image();
    draw_staff(image);
    // 两头二度相邻、cx 差 23px ≤ 一个头宽（几何上满足错位候选），但各自有独立 stem。
    draw_filled_head(image, 69.0, 110.0); // 间 2
    draw_filled_head(image, 92.0, 100.0); // 线 2
    draw_stem(image, 80, 40, 102);
    draw_stem(image, 103, 40, 92);
    const auto read = read_symbols(std::move(image));
    REQUIRE(read);
    REQUIRE(read.value().noteheads.size() == 2);
    REQUIRE(read.value().stems.size() == 2);
    for (const measure::Stem& stem : read.value().stems) {
        CHECK(stem.notehead_indices.size() == 1);
    }
}

TEST_CASE("chord group: 同 x 上下双声部（up/down 共 x）保持两根独立 stem",
          "[measure][staff][chord]") {
    common::Image image = blank_image();
    draw_staff(image);
    // 上声部 up 干 (x≈93.5) 挂左侧头 A；下声部 down 干（同 x）挂右侧错位二度头 B。
    // 几何满足错位候选，但两簇各自找到方向不同的 stem → 不得合并（M32 类）。
    draw_filled_head(image, 82.0, 110.0);  // 间 2
    draw_filled_head(image, 104.0, 100.0); // 线 2
    draw_stem(image, 93, 40, 102);
    draw_stem(image, 93, 108, 180);
    const auto read = read_symbols(std::move(image));
    REQUIRE(read);
    REQUIRE(read.value().noteheads.size() == 2);
    REQUIRE(read.value().stems.size() == 2);
    const measure::Stem* up = nullptr;
    const measure::Stem* down = nullptr;
    for (const measure::Stem& stem : read.value().stems) {
        if (stem.up) {
            up = &stem;
        } else {
            down = &stem;
        }
    }
    REQUIRE(up != nullptr);
    REQUIRE(down != nullptr);
    CHECK(up->x == Catch::Approx(93.5).margin(2.0));
    CHECK(down->x == Catch::Approx(93.5).margin(2.0));
    REQUIRE(up->notehead_indices.size() == 1);
    REQUIRE(down->notehead_indices.size() == 1);
    CHECK(read.value().noteheads[static_cast<std::size_t>(up->notehead_indices[0])].cx ==
          Catch::Approx(82.0).margin(3.0));
    CHECK(read.value().noteheads[static_cast<std::size_t>(down->notehead_indices[0])].cx ==
          Catch::Approx(104.0).margin(3.0));
}

TEST_CASE("chord dots: 同 stem 组以最右头为水平锚点按 y 匹配到各成员；无 stems 退化逐头窗口",
          "[measure][staff][dots][chord]") {
    constexpr double deg = 20.0;
    std::vector<measure::NoteHead> heads(3);
    heads[0].box = common::Rect{25, 88, 30, 24};
    heads[0].cx = 40.0f;
    heads[0].cy = 100.0f;
    heads[0].position = measure::NoteHeadPosition::kInSpace;
    heads[1].box = common::Rect{28, 58, 30, 24};
    heads[1].cx = 43.0f;
    heads[1].cy = 70.0f;
    heads[1].position = measure::NoteHeadPosition::kInSpace;
    heads[2].box = common::Rect{55, 48, 30, 24};
    heads[2].cx = 70.0f;
    heads[2].cy = 60.0f;
    heads[2].position = measure::NoteHeadPosition::kOnLine;
    std::vector<measure::Stem> stems(1);
    stems[0].x = 82.0f;
    stems[0].up = true;
    stems[0].notehead_indices = {0, 1, 2};

    const auto add_dot = [](std::vector<staff::DotCandidate>& candidates, double x, double y) {
        staff::DotCandidate dot;
        dot.box = common::Rect{static_cast<int>(std::lround(x)) - 6,
                               static_cast<int>(std::lround(y)) - 6, 12, 12};
        dot.ink_area = 115;
        dot.fill_ratio = 115.0 / 144.0;
        dot.center_x = x;
        dot.center_y = y;
        candidates.push_back(dot);
    };
    std::vector<staff::DotCandidate> candidates;
    add_dot(candidates, 100.0, 100.0); // lower：距自身 cx 60px=3deg > 2.5，只有和弦锚点能匹配
    add_dot(candidates, 100.0, 70.0);  // middle：距自身 cx 57px=2.85deg > 2.5
    add_dot(candidates, 100.0, 50.0);  // upper（线上）：target_y = 60-10 = 50
    add_dot(candidates, 100.0, 85.0);  // 两目标之间的空档点：y 不匹配任何成员
    add_dot(candidates, 140.0, 50.0);  // x 超锚点 2.5deg 窗口：不匹配

    std::vector<measure::DotMark> dots;
    staff::detect_dots(candidates, deg, heads, stems, measure::StaffSymbolOptions::Dots{}, dots);
    REQUIRE(dots.size() == 3);
    for (std::size_t k = 0; k < heads.size(); ++k) {
        CHECK(heads[k].dot_count == 1);
        CHECK(heads[k].dotted);
    }
    const std::vector<float> targets{100.0f, 70.0f, 50.0f};
    for (const measure::DotMark& dot : dots) {
        REQUIRE(dot.notehead_index >= 0);
        REQUIRE(dot.notehead_index < 3);
        CHECK(dot.center_y ==
              Catch::Approx(targets[static_cast<std::size_t>(dot.notehead_index)]).margin(0.5));
        CHECK(dot.center_x == Catch::Approx(100.0).margin(0.5));
    }

    // stems 为空（单音/无组信息）：退化为逐头窗口，只有最右头 (cx=70, dx=30px=1.5deg) 匹配。
    std::vector<measure::NoteHead> bare = heads;
    for (measure::NoteHead& head : bare) {
        head.dot_count = 0;
        head.dotted = false;
    }
    std::vector<measure::DotMark> bare_dots;
    staff::detect_dots(candidates, deg, bare, {}, measure::StaffSymbolOptions::Dots{}, bare_dots);
    REQUIRE(bare_dots.size() == 1);
    CHECK(bare[2].dot_count == 1);
    CHECK(bare[0].dot_count == 0);
    CHECK(bare[1].dot_count == 0);
}
