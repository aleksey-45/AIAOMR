// 紧邻叠置和弦的中间符头回收回归（task-13 实心 / task-15 实心+空心）：
// - 真实 fixture：tempruyuan M14 top（1 个实心三连 + 1 个空心三连，基线只检 top+bottom 5 头）、
//   M15 top（空心三连本来就全，不得多检）、M74 top（4 音叠置空心，两个中间头互相占环）；
// - 合成：实心/空心三连正例；无夹心两音负例（邻头白环豁免不得凭空造出中间头）。
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;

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

int stem_indices_at(const measure::StaffSymbols& symbols, double x, double tolerance = 3.0) {
    for (const measure::Stem& stem : symbols.stems) {
        if (std::abs(stem.x - x) <= tolerance) {
            return static_cast<int>(stem.notehead_indices.size());
        }
    }
    return -1;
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

void fill_ellipse(common::Image& image, double cx, double cy, double a, double b, double angle_deg,
                  bool ring_only, double inner_ratio) {
    const double theta = angle_deg * 3.14159265358979323846 / 180.0;
    const double cs = std::cos(theta);
    const double sn = std::sin(theta);
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const double dx = x - cx;
            const double dy = y - cy;
            const double lx = dx * cs + dy * sn;
            const double ly = -dx * sn + dy * cs;
            const double outer = (lx * lx) / (a * a) + (ly * ly) / (b * b);
            if (outer > 1.0) {
                continue;
            }
            if (ring_only && outer < inner_ratio * inner_ratio) {
                continue;
            }
            plot(image, x, y);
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

// 与真实叠置和弦一致的竖向符干（贴符头右侧）。
void draw_stem(common::Image& image, double cx, double from_y, double to_y) {
    for (int y = static_cast<int>(from_y); y <= static_cast<int>(to_y); ++y) {
        plot(image, static_cast<int>(cx) + 15, y);
        plot(image, static_cast<int>(cx) + 16, y);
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

TEST_CASE("tight chord: M14 实心三连与空心三连的中间头均检出（5→7）",
          "[measure][staff][head][chord]") {
    const skeleton::MeasureInput crop = load_crop("tempruyuan_m14_mixed_chords.staff.png", 14,
                                                  30.0f, {137.0f, 167.0f, 197.0f, 228.0f, 258.0f});
    const auto read = measure::read_staff_symbols(crop, measure::StaffSymbolOptions{});
    REQUIRE(read);
    const measure::StaffSymbols& symbols = read.value();
    // 多检/少检都失败：7 = 3 实心 + 3 空心 + 1 高音。
    REQUIRE(symbols.noteheads.size() == 7);
    // 第 1 个和弦（实心三连）：top/bottom 原本就有，中间头 (62,213) 曾被外圈白环拒。
    const measure::NoteHead* chord1_mid = head_near(symbols, 62.0, 213.0);
    REQUIRE(chord1_mid != nullptr);
    CHECK(chord1_mid->fill == measure::NoteHeadFill::kFilled);
    REQUIRE(head_near(symbols, 63.0, 182.5) != nullptr);
    REQUIRE(head_near(symbols, 61.0, 245.5) != nullptr);
    CHECK(head_near(symbols, 63.0, 182.5)->fill == measure::NoteHeadFill::kFilled);
    CHECK(head_near(symbols, 61.0, 245.5)->fill == measure::NoteHeadFill::kFilled);
    // 第 2 个和弦（空心三连）：中间头 (202,215) 曾被 ring 拒；hollow 族也需重核。
    const measure::NoteHead* chord2_mid = head_near(symbols, 202.0, 215.0);
    REQUIRE(chord2_mid != nullptr);
    CHECK(chord2_mid->fill == measure::NoteHeadFill::kHollow);
    REQUIRE(head_near(symbols, 202.0, 185.0) != nullptr);
    REQUIRE(head_near(symbols, 201.5, 245.5) != nullptr);
    CHECK(head_near(symbols, 202.0, 185.0)->fill == measure::NoteHeadFill::kHollow);
    CHECK(head_near(symbols, 201.5, 245.5)->fill == measure::NoteHeadFill::kHollow);
    // 高音加线头保留。
    REQUIRE(head_near(symbols, 454.0, 108.5) != nullptr);
    CHECK(head_near(symbols, 454.0, 108.5)->fill == measure::NoteHeadFill::kFilled);
    // 新中间头并进对应符干（3 头/3 头/1 头）。
    REQUIRE(symbols.stems.size() == 3);
    CHECK(stem_indices_at(symbols, 79.0) == 3);
    CHECK(stem_indices_at(symbols, 219.0) == 3);
    CHECK(stem_indices_at(symbols, 435.0) == 1);
}

TEST_CASE("tight chord: M15 空心三连本来完整，不得多检出中间头（保持 6）",
          "[measure][staff][head][chord]") {
    const skeleton::MeasureInput crop = load_crop("tempruyuan_m15_hollow_chords.staff.png", 15,
                                                  30.0f, {142.0f, 172.0f, 202.0f, 232.0f, 263.0f});
    const auto read = measure::read_staff_symbols(crop, measure::StaffSymbolOptions{});
    REQUIRE(read);
    const measure::StaffSymbols& symbols = read.value();
    REQUIRE(symbols.noteheads.size() == 6);
    for (const measure::NoteHead& head : symbols.noteheads) {
        CHECK(head.fill == measure::NoteHeadFill::kHollow);
    }
    REQUIRE(symbols.stems.size() == 2);
    CHECK(stem_indices_at(symbols, 65.5) == 3);
    CHECK(stem_indices_at(symbols, 411.0) == 3);
}

TEST_CASE("tight chord: M74 四音叠置空心和弦两个互相占环的中间头均检出（2→4）",
          "[measure][staff][head][chord]") {
    const skeleton::MeasureInput crop = load_crop("tempruyuan_m74_four_stack_hollow.staff.png", 74,
                                                  30.0f, {138.0f, 168.0f, 198.0f, 228.0f, 258.0f});
    const auto read = measure::read_staff_symbols(crop, measure::StaffSymbolOptions{});
    REQUIRE(read);
    const measure::StaffSymbols& symbols = read.value();
    REQUIRE(symbols.noteheads.size() == 4);
    for (const measure::NoteHead& head : symbols.noteheads) {
        CHECK(head.fill == measure::NoteHeadFill::kHollow);
    }
    for (const double cy : {18.0, 63.5, 93.5, 122.0}) {
        REQUIRE(head_near(symbols, 138.5, cy) != nullptr);
    }
    REQUIRE(symbols.stems.size() == 1);
    CHECK(stem_indices_at(symbols, 119.0) == 4);
}

TEST_CASE("tight chord: 合成实心三连中间头检出", "[measure][staff][head][chord]") {
    common::Image image = blank_image();
    draw_staff(image);
    const double cx = 90.0;
    // 三个实心符头占相邻三个“间”（一个谱距 20px，夹心间距 20px）。
    for (const double cy : {90.0, 110.0, 130.0}) {
        fill_ellipse(image, cx, cy, 0.66 * kDeg, 0.66 * kDeg * 0.6, -35.0, false, 0.0);
    }
    draw_stem(image, cx, 74.0, 136.0);
    const auto read = read_symbols(std::move(image));
    REQUIRE(read);
    REQUIRE(read.value().noteheads.size() == 3);
    for (const double cy : {90.0, 110.0, 130.0}) {
        const measure::NoteHead* head = head_near(read.value(), cx, cy, 5.0);
        REQUIRE(head != nullptr);
        CHECK(head->fill == measure::NoteHeadFill::kFilled);
    }
}

TEST_CASE("tight chord: 无夹心的实心两音紧邻和弦不凭空多检出中间头",
          "[measure][staff][head][chord]") {
    common::Image image = blank_image();
    draw_staff(image);
    const double cx = 90.0;
    // 上下两头隔两个谱距（中间无墨）、同列符干：不得因邻头豁免造出中间头。
    fill_ellipse(image, cx, 90.0, 0.66 * kDeg, 0.66 * kDeg * 0.6, -35.0, false, 0.0);
    fill_ellipse(image, cx, 130.0, 0.66 * kDeg, 0.66 * kDeg * 0.6, -35.0, false, 0.0);
    draw_stem(image, cx, 74.0, 138.0);
    const auto read = read_symbols(std::move(image));
    REQUIRE(read);
    CHECK(read.value().noteheads.size() == 2);
    CHECK(head_near(read.value(), cx, 110.0, 5.0) == nullptr);
}

TEST_CASE("tight chord: 无夹心的空心两音紧邻和弦不凭空多检出中间头",
          "[measure][staff][head][chord]") {
    common::Image image = blank_image();
    draw_staff(image);
    const double cx = 90.0;
    // 两个空心符头隔两个谱距；无中间墨迹，邻头豁免不得造出第三个空心/实心头。
    fill_ellipse(image, cx, 90.0, 0.70 * kDeg, 0.47 * kDeg, -25.0, true, 0.56);
    fill_ellipse(image, cx, 130.0, 0.70 * kDeg, 0.47 * kDeg, -25.0, true, 0.56);
    draw_stem(image, cx, 74.0, 138.0);
    const auto read = read_symbols(std::move(image));
    REQUIRE(read);
    CHECK(read.value().noteheads.size() == 2);
    CHECK(head_near(read.value(), cx, 110.0, 5.0) == nullptr);
}

// M21 top：错位二度三音和弦（(214,251)/(217,217)/(251,204) 围绕 stem≈231.5）。中间头
// masked raw .673、interior .980、shape ok、邻头豁免后 ring .684 已过，仅 solid_extended
// 横向侧白 max=.70 临界被拒；按和弦成员（被已接受邻头上下夹住、框错位≤一个头宽）放宽
// 侧白门后才回收 → 12→13 头；其它头不动。
TEST_CASE("tight chord: M21 错位二度三音和弦的中间头按和弦成员收回（12→13）",
          "[measure][staff][head][chord]") {
    const skeleton::MeasureInput crop = load_crop("tempruyuan_m21_staggered_chord.staff.png", 21,
                                                  30.0f, {113.0f, 143.0f, 174.0f, 204.0f, 234.0f});
    const auto read = measure::read_staff_symbols(crop, measure::StaffSymbolOptions{});
    REQUIRE(read);
    const measure::StaffSymbols& symbols = read.value();
    // 多检/少检都失败：13 = 基线 12 + 中间头 (217,219.5)（patch 中心 217,217，extended 用质心）。
    REQUIRE(symbols.noteheads.size() == 13);
    const measure::NoteHead* middle = head_near(symbols, 217.0, 219.5, 3.0);
    REQUIRE(middle != nullptr);
    CHECK(middle->fill == measure::NoteHeadFill::kFilled);
    REQUIRE(head_near(symbols, 214.0, 251.0) != nullptr);
    REQUIRE(head_near(symbols, 251.0, 204.0) != nullptr);
    // 其余已接受头保留（只多这一个）。
    REQUIRE(head_near(symbols, 62.0, 205.0) != nullptr);
    REQUIRE(head_near(symbols, 926.0, 100.0) != nullptr);
}
