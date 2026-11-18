#include "catch_amalgamated.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"

#include "../../internal.hpp"
#include "../../system/printed_chain.hpp"

namespace common = aiaomr::common;
namespace detail = aiaomr::skeleton::detail;
namespace purify = aiaomr::purify;
namespace recognition = aiaomr::recognition;
namespace skeleton = aiaomr::skeleton;

namespace {

constexpr int kDeg = 24;        // 合成页谱线间距 px
constexpr int kStaffTop = 160;  // 合成页五线最上线 y
constexpr int kPageWidth = 420;
constexpr int kPageHeight = 300;
constexpr int kStaffX0 = 20;
constexpr int kCellWidth = 120;

detail::Gray make_page(int width = kPageWidth, int height = kPageHeight) {
    detail::Gray gray;
    gray.width = width;
    gray.height = height;
    gray.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 255);
    return gray;
}

void fill_ink(detail::Gray& gray, int x0, int y0, int x1, int y1) {
    for (int y = std::max(0, y0); y < std::min(gray.height, y1); ++y) {
        for (int x = std::max(0, x0); x < std::min(gray.width, x1); ++x) {
            gray.pixels[static_cast<std::size_t>(y) * gray.width + x] = 0;
        }
    }
}

// 合成系统：5 条等距谱线；TAB 线不参与印刷号判定，留空即可。
detail::SystemCore make_system(detail::Gray& gray, int staff_top = kStaffTop, int deg = kDeg) {
    detail::SystemCore system;
    system.page = 0;
    system.deg = static_cast<float>(deg);
    for (int line = 0; line < 5; ++line) {
        const int y = staff_top + line * deg;
        system.staff_lines.push_back(static_cast<float>(y));
        fill_ink(gray, kStaffX0, y, gray.width - kStaffX0, y + 1);
    }
    system.top = staff_top - deg;
    system.bottom = staff_top + 6 * deg;
    return system;
}

std::vector<common::Rect> make_boxes(int cells, int y = kStaffTop - 2 * kDeg,
                                     int height = 8 * kDeg) {
    std::vector<common::Rect> boxes;
    for (int index = 0; index < cells; ++index) {
        boxes.push_back(common::Rect{kStaffX0 + index * kCellWidth, y, kCellWidth, height});
    }
    return boxes;
}

// 按旧模板位图放大绘制数字（最近邻，保留孔洞）；返回字形宽度。
int draw_digit(detail::Gray& gray, int digit, int left, int top, int target_height) {
    const std::array<uint8_t, 16 * 24> bits = detail::text_digit_bitmap(digit);
    const int target_width = std::max(1, (16 * target_height + 12) / 24);
    for (int y = 0; y < target_height; ++y) {
        const int sy = y * 24 / target_height;
        for (int x = 0; x < target_width; ++x) {
            const int sx = x * 16 / target_width;
            if (bits[static_cast<std::size_t>(sy) * 16 + sx] != 0) {
                fill_ink(gray, left + x, top + y, left + x + 1, top + y + 1);
            }
        }
    }
    return target_width;
}

// 印刷号：底边在谱线上线以上 gap_deg，字高 h_deg；center_x 为字形中心。
void draw_number(detail::Gray& gray, int value, double center_x, double gap_deg = 0.45,
                 double h_deg = 0.85, int staff_top = kStaffTop, int deg = kDeg) {
    const int height = std::max(4, static_cast<int>(std::lround(h_deg * deg)));
    const int bottom = staff_top - static_cast<int>(std::lround(gap_deg * deg));
    const std::string text = std::to_string(value);
    std::vector<int> widths;
    int total = 0;
    for (const char ch : text) {
        widths.push_back(std::max(1, (16 * height + 12) / 24));
        total += widths.back();
    }
    int left = static_cast<int>(std::lround(center_x - total / 2.0));
    for (std::size_t index = 0; index < text.size(); ++index) {
        draw_digit(gray, text[index] - '0', left, bottom - height, height);
        left += widths[index] + 2;  // 多位数间隙 2px（< 0.6deg 合并闸）
    }
}

// 多小节休止格：五线带内画厚横条 + 格上方大字（count>9 时画两位）。
void draw_multirest(detail::Gray& gray, int count, const common::Rect& box,
                    int staff_top = kStaffTop, int deg = kDeg) {
    const int bar_top = staff_top + deg / 2 - 3;
    fill_ink(gray, box.x + 4, bar_top, box.x1() - 4, bar_top + 5);
    const int height = static_cast<int>(std::lround(2.4 * deg));
    const std::string text = std::to_string(count);
    std::vector<int> widths;
    int total = 0;
    for (std::size_t index = 0; index < text.size(); ++index) {
        widths.push_back(std::max(1, (16 * height + 12) / 24));
        total += widths.back();
    }
    const int bottom = staff_top - static_cast<int>(std::lround(0.7 * deg));
    int left = box.x + box.width / 2 - total / 2;
    for (std::size_t index = 0; index < text.size(); ++index) {
        draw_digit(gray, text[index] - '0', left, bottom - height, height);
        left += widths[index] + 1;  // 两位计数间隙 1px（V 合并闸 0.8deg≈13px）
    }
}

bool has_warning(const detail::PrintedChain& chain, const std::string& code) {
    for (const auto& warning : chain.warnings) {
        if (warning.code == code) {
            return true;
        }
    }
    return false;
}

std::optional<std::filesystem::path> env_path(const char* name) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') {
        return std::nullopt;
    }
    return std::filesystem::path(value);
}

// 与 CLI pipeline 的 P 类一致：8192 长边、关 median denoise、deskew 只处理 >2°。
purify::PurifyOptions p_options() {
    purify::PurifyOptions options;
    options.max_side_px = 8192;
    options.enable_denoise = false;
    options.min_deskew_deg = 2.0;
    return options;
}

std::vector<std::filesystem::path> list_images(const std::filesystem::path& dir) {
    std::vector<std::filesystem::path> files;
    if (!std::filesystem::is_directory(dir)) {
        return files;
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.is_regular_file()) {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

common::Json rect_json(const common::Rect& rect) {
    return common::Json::array({rect.x, rect.y, rect.x1(), rect.y1()});
}

}  // namespace

TEST_CASE("printed_chain: 合成 1-9 单字号按小节线锚定读出", "[skeleton][printed]") {
    for (int digit = 1; digit <= 9; ++digit) {
        detail::Gray gray = make_page();
        const detail::SystemCore system = make_system(gray);
        const std::vector<common::Rect> boxes = make_boxes(3);
        draw_number(gray, digit, boxes[1].x);
        const double cut = detail::adaptive_cut(gray);
        const detail::PrintedChain chain =
            detail::detect_printed_chain(gray, system, boxes, cut, false);
        REQUIRE(chain.boxes.size() == boxes.size());
        CHECK(chain.boxes[1].printed == digit);
        CHECK(chain.boxes[1].confidence >= 0.75f);
        CHECK(chain.boxes[0].printed == 0);
        CHECK(chain.boxes[2].printed == 0);
        CHECK(chain.boxes[1].reason.empty());
    }
}

TEST_CASE("printed_chain: 两位数按相邻字高标准合并", "[skeleton][printed]") {
    detail::Gray gray = make_page();
    const detail::SystemCore system = make_system(gray);
    const std::vector<common::Rect> boxes = make_boxes(3);
    draw_number(gray, 12, boxes[1].x);
    const double cut = detail::adaptive_cut(gray);
    const detail::PrintedChain chain = detail::detect_printed_chain(gray, system, boxes, cut, false);
    CHECK(chain.boxes[1].printed == 12);
}

TEST_CASE("printed_chain: 位置带外的小号不采纳且给原因", "[skeleton][printed]") {
    detail::Gray gray = make_page();
    const detail::SystemCore system = make_system(gray);
    const std::vector<common::Rect> boxes = make_boxes(3);
    // gap≈3.05deg 在宽搜带（0.2–3.6）内、位置带（0.35–3.0）外；字号 0.5deg 只用于让
    // 字形整体留在宽搜带内（否则会被搜索带上界裁成碎片）。
    draw_number(gray, 5, boxes[1].x, 3.05, 0.5);
    const double cut = detail::adaptive_cut(gray);
    const detail::PrintedChain chain = detail::detect_printed_chain(gray, system, boxes, cut, false);
    CHECK(chain.boxes[1].printed == 0);
    CHECK(chain.boxes[1].reason == "number_off_staff");
}

TEST_CASE("printed_chain: 号链倒序只丢错号，不级联丢整段", "[skeleton][printed]") {
    detail::Gray gray = make_page();
    const detail::SystemCore system = make_system(gray);
    const std::vector<common::Rect> boxes = make_boxes(3);
    draw_number(gray, 5, boxes[0].x + 3 * kDeg);
    draw_number(gray, 4, boxes[1].x);
    draw_number(gray, 7, boxes[2].x);
    const double cut = detail::adaptive_cut(gray);
    const detail::PrintedChain chain = detail::detect_printed_chain(gray, system, boxes, cut, false);
    CHECK(chain.boxes[0].printed == 5);
    CHECK(chain.boxes[1].printed == 0);
    CHECK(chain.boxes[1].reason == "number_chain_broken");
    CHECK(chain.boxes[2].printed == 7);
    CHECK(has_warning(chain, "printed_chain_broken"));
}

TEST_CASE("printed_chain: 多小节休止计数大字与号差自洽", "[skeleton][printed][countcase]") {
    detail::Gray gray = make_page();
    const detail::SystemCore system = make_system(gray);
    const std::vector<common::Rect> boxes = make_boxes(3);
    draw_number(gray, 14, boxes[1].x);
    draw_number(gray, 22, boxes[2].x);
    draw_multirest(gray, 8, boxes[1]);
    const double cut = detail::adaptive_cut(gray);
    const detail::PrintedChain chain = detail::detect_printed_chain(gray, system, boxes, cut, false);
    CHECK(chain.boxes[1].printed == 14);
    CHECK(chain.boxes[2].printed == 22);
    CHECK(chain.boxes[1].count_digit == 8);
    CHECK(chain.boxes[1].reason.empty());
    CHECK(chain.boxes[2].count_digit == 0);
}

TEST_CASE("printed_chain: 没有休止粗条时不读计数大字", "[skeleton][printed]") {
    detail::Gray gray = make_page();
    const detail::SystemCore system = make_system(gray);
    const std::vector<common::Rect> boxes = make_boxes(3);
    const int height = static_cast<int>(std::lround(2.4 * kDeg));
    const int width = std::max(1, (16 * height + 12) / 24);
    const int bottom = kStaffTop - static_cast<int>(std::lround(0.7 * kDeg));
    draw_digit(gray, 8, boxes[1].x + boxes[1].width / 2 - width / 2, bottom - height, height);
    const double cut = detail::adaptive_cut(gray);
    const detail::PrintedChain chain = detail::detect_printed_chain(gray, system, boxes, cut, false);
    CHECK(chain.boxes[1].count_digit == 0);
}

TEST_CASE("printed_chain: 计数与号差冲突只记原因", "[skeleton][printed]") {
    detail::Gray gray = make_page();
    const detail::SystemCore system = make_system(gray);
    const std::vector<common::Rect> boxes = make_boxes(3);
    draw_number(gray, 14, boxes[1].x);
    draw_number(gray, 17, boxes[2].x);
    draw_multirest(gray, 8, boxes[1]);
    const double cut = detail::adaptive_cut(gray);
    const detail::PrintedChain chain = detail::detect_printed_chain(gray, system, boxes, cut, false);
    CHECK(chain.boxes[1].printed == 14);
    CHECK(chain.boxes[2].printed == 17);
    CHECK(chain.boxes[1].count_digit == 8);
    CHECK(chain.boxes[1].reason == "number_vs_count_mismatch");
    CHECK(has_warning(chain, "printed_count_mismatch"));
}

TEST_CASE("printed_chain: 空页/空框安全返回零读数", "[skeleton][printed]") {
    detail::Gray gray = make_page();
    const detail::SystemCore system = make_system(gray);
    const std::vector<common::Rect> boxes = make_boxes(2);
    const double cut = detail::adaptive_cut(gray);
    const detail::PrintedChain chain = detail::detect_printed_chain(gray, system, boxes, cut, false);
    REQUIRE(chain.boxes.size() == 2);
    for (const auto& box : chain.boxes) {
        CHECK(box.printed == 0);
        CHECK(box.count_digit == 0);
        CHECK(box.reason.empty());
    }
    detail::Gray empty;
    const detail::PrintedChain empty_chain =
        detail::detect_printed_chain(empty, system, boxes, cut, false);
    REQUIRE(empty_chain.boxes.size() == 2);
    CHECK(empty_chain.boxes[0].printed == 0);
}

TEST_CASE("printed_chain: V 尺度印刷号与两位数计数", "[skeleton][printed]") {
    constexpr int kVideoDeg = 17;
    detail::Gray gray = make_page();
    const detail::SystemCore system = make_system(gray, kStaffTop, kVideoDeg);
    std::vector<common::Rect> boxes;
    for (int index = 0; index < 3; ++index) {
        boxes.push_back(common::Rect{kStaffX0 + index * kCellWidth, kStaffTop - 3 * kVideoDeg,
                                     kCellWidth, 9 * kVideoDeg});
    }
    // 印刷号：V 字形相对 deg 更大（1.2deg），位置带下界放宽到 0.30。
    draw_number(gray, 17, boxes[1].x, 0.45, 1.20, kStaffTop, kVideoDeg);
    draw_number(gray, 29, boxes[2].x, 0.45, 1.20, kStaffTop, kVideoDeg);
    // 多小节休止：第一格 16（两位数），下一格号 17 由格 2 的号差印证。
    draw_number(gray, 1, boxes[0].x + 1.0 * kVideoDeg, 0.45, 1.20, kStaffTop, kVideoDeg);
    draw_multirest(gray, 16, boxes[0], kStaffTop, kVideoDeg);
    const double cut = detail::adaptive_cut(gray);
    const detail::PrintedChain chain =
        detail::detect_printed_chain(gray, system, boxes, cut, true);
    CHECK(chain.boxes[0].printed == 1);
    CHECK(chain.boxes[1].printed == 17);
    CHECK(chain.boxes[2].printed == 29);
    CHECK(chain.boxes[0].count_digit == 16);
    CHECK(chain.boxes[0].reason.empty());
}

TEST_CASE("printed_chain: V 计数只读个位时用印刷号差补全", "[skeleton][printed]") {
    constexpr int kVideoDeg = 17;
    detail::Gray gray = make_page();
    const detail::SystemCore system = make_system(gray, kStaffTop, kVideoDeg);
    std::vector<common::Rect> boxes;
    for (int index = 0; index < 3; ++index) {
        boxes.push_back(common::Rect{kStaffX0 + index * kCellWidth, kStaffTop - 3 * kVideoDeg,
                                     kCellWidth, 9 * kVideoDeg});
    }
    draw_number(gray, 1, boxes[0].x + 1.0 * kVideoDeg, 0.45, 1.20, kStaffTop, kVideoDeg);
    draw_number(gray, 17, boxes[1].x, 0.45, 1.20, kStaffTop, kVideoDeg);
    // 只画个位 6（模拟前导 1 被播放头/高亮破坏），号差 16 应把它补全成 16。
    const int height = static_cast<int>(std::lround(2.4 * kVideoDeg));
    const int width = std::max(1, (16 * height + 12) / 24);
    const int bottom = kStaffTop - static_cast<int>(std::lround(0.7 * kVideoDeg));
    fill_ink(gray, boxes[0].x + 4, kStaffTop + kVideoDeg / 2 - 3, boxes[0].x1() - 4,
             kStaffTop + kVideoDeg / 2 + 2);
    draw_digit(gray, 6, boxes[0].x + boxes[0].width / 2 - width / 2, bottom - height, height);
    const double cut = detail::adaptive_cut(gray);
    const detail::PrintedChain chain =
        detail::detect_printed_chain(gray, system, boxes, cut, true);
    CHECK(chain.boxes[0].printed == 1);
    CHECK(chain.boxes[1].printed == 17);
    CHECK(chain.boxes[0].count_digit == 16);
}

TEST_CASE("printed_chain: V 窄薄休止条用放宽的 V 粗条闸", "[skeleton][printed]") {
    constexpr int kVideoDeg = 17;
    detail::Gray gray = make_page();
    const detail::SystemCore system = make_system(gray, kStaffTop, kVideoDeg);
    std::vector<common::Rect> boxes;
    for (int index = 0; index < 3; ++index) {
        boxes.push_back(common::Rect{kStaffX0 + index * kCellWidth, kStaffTop - 3 * kVideoDeg,
                                     kCellWidth, 9 * kVideoDeg});
    }
    // 视频里休止条常被 header/播放头遮住一段：覆盖率 ~0.45（低于 P 的 0.50 闸）、
    // 厚 3px≈0.18deg（低于 P 的 0.20deg 闸），但应过 V 闸（0.40 / 0.15deg）。
    const int bar_top = kStaffTop + kVideoDeg / 2 - 1;
    fill_ink(gray, boxes[0].x + 4, bar_top, boxes[0].x + 4 + (boxes[0].width - 8) * 45 / 100,
             bar_top + 3);
    draw_number(gray, 1, boxes[0].x + 1.0 * kVideoDeg, 0.45, 1.20, kStaffTop, kVideoDeg);
    draw_number(gray, 9, boxes[1].x, 0.45, 1.20, kStaffTop, kVideoDeg);
    const int height = static_cast<int>(std::lround(2.4 * kVideoDeg));
    const int width = std::max(1, (16 * height + 12) / 24);
    const int bottom = kStaffTop - static_cast<int>(std::lround(0.7 * kVideoDeg));
    draw_digit(gray, 8, boxes[0].x + boxes[0].width / 2 - width / 2, bottom - height, height);
    const double cut = detail::adaptive_cut(gray);
    const detail::PrintedChain video_chain =
        detail::detect_printed_chain(gray, system, boxes, cut, true);
    CHECK(video_chain.boxes[0].count_digit == 8);
    // 同一张图按 P 尺度解释：字高 2.4deg 超出 P 计数/印刷号带，不应读出计数。
    const detail::PrintedChain p_chain =
        detail::detect_printed_chain(gray, system, boxes, cut, false);
    CHECK(p_chain.boxes[0].count_digit == 0);
}

// 真实页诊断：默认跳过（env 未设），只在显式给 assessment / 输出目录时跑。
// 写出的 JSON/PNG 只进 build/team/printed/out，供 overlay 人眼核对。
TEST_CASE("printed_chain: assessment 真实页诊断导出", "[skeleton][printed][diagnostic]") {
    const auto assessment = env_path("AIAOMR_ASSESSMENT_DIR");
    const auto output = env_path("AIAOMR_DIAG_OUT");
    if (!assessment || !output) {
        SUCCEED("AIAOMR_ASSESSMENT_DIR / AIAOMR_DIAG_OUT 未设置，跳过真实页诊断");
        return;
    }
    recognition::ImageProfile profile;
    profile.cls = recognition::InputClass::kP;
    for (const std::string unit : {"kletka", "night_dancer", "old_man_and_sea"}) {
        const std::vector<std::filesystem::path> files =
            list_images(*assessment / "P" / unit / "images");
        if (files.empty()) {
            continue;
        }
        std::vector<common::Image> images;
        for (const auto& file : files) {
            auto decoded = common::decode_image(file);
            REQUIRE(decoded.ok());
            images.push_back(decoded.take());
        }
        purify::PurifyOptions options = p_options();
        options.source_ids.clear();
        for (const auto& file : files) {
            options.source_ids.push_back(file.filename().string());
        }
        auto purified = purify::purify(
            std::span<const common::Image>(images.data(), images.size()), profile, options);
        REQUIRE(purified.ok());
        const purify::PurifiedSet& set = purified.value();
        const std::filesystem::path unit_dir = *output / unit;
        std::filesystem::create_directories(unit_dir);

        common::Json report;
        report["unit"] = unit;
        report["schema_version"] = 1;
        common::Json pages_json = common::Json::array();
        for (std::size_t page_index = 0; page_index < set.pages.size(); ++page_index) {
            const purify::PurifiedPage& page = set.pages[page_index];
            const std::string png_name = "page_" + std::to_string(page_index + 1) + ".purified.png";
            REQUIRE(common::encode_png(page.image, unit_dir / png_name).ok());
            const detail::Gray gray = detail::to_gray(page.image);
            const double cut = detail::adaptive_cut(gray);
            const common::Rect content =
                common::intersect(page.content, common::Rect{0, 0, gray.width, gray.height});
            std::vector<skeleton::SkeletonWarning> warnings;
            const std::vector<detail::SystemCore> systems =
                detail::find_systems(gray, static_cast<int>(page_index), warnings);
            common::Json page_json;
            page_json["file"] = png_name;
            page_json["width"] = page.image.width;
            page_json["height"] = page.image.height;
            page_json["cut"] = cut;
            page_json["content"] = rect_json(content);
            common::Json systems_json = common::Json::array();
            for (const detail::SystemCore& system : systems) {
                std::vector<skeleton::SkeletonWarning> box_warnings;
                const std::vector<common::Rect> boxes =
                    detail::find_measure_boxes(gray, system, content, cut, box_warnings);
                const detail::PrintedChain chain =
                    detail::detect_printed_chain(gray, system, boxes, cut, false);
                const std::vector<detail::PrintedGlyphEvidence> evidence =
                    detail::printed_glyph_evidence(gray, system, boxes, cut, false);
                common::Json system_json;
                system_json["page"] = system.page;
                system_json["top"] = system.top;
                system_json["bottom"] = system.bottom;
                system_json["deg"] = system.deg;
                system_json["staff_lines"] = system.staff_lines;
                system_json["tab_lines"] = system.tab_lines;
                common::Json boxes_json = common::Json::array();
                for (const common::Rect& box : boxes) {
                    boxes_json.push_back(rect_json(box));
                }
                system_json["boxes"] = std::move(boxes_json);
                common::Json printed_json = common::Json::array();
                for (const detail::BoxPrinted& printed : chain.boxes) {
                    common::Json item;
                    item["printed"] = printed.printed;
                    item["count_digit"] = printed.count_digit;
                    item["confidence"] = printed.confidence;
                    item["reason"] = printed.reason;
                    printed_json.push_back(std::move(item));
                }
                system_json["boxes_printed"] = std::move(printed_json);
                common::Json warnings_json = common::Json::array();
                for (const skeleton::SkeletonWarning& warning : chain.warnings) {
                    common::Json item;
                    item["code"] = warning.code;
                    item["message"] = warning.message;
                    warnings_json.push_back(std::move(item));
                }
                system_json["warnings"] = std::move(warnings_json);
                common::Json evidence_json = common::Json::array();
                for (const detail::PrintedGlyphEvidence& item : evidence) {
                    common::Json glyph;
                    glyph["rect"] = rect_json(item.rect);
                    glyph["digit"] = item.digit;
                    glyph["score"] = item.score;
                    glyph["gap_deg"] = item.gap_deg;
                    glyph["count"] = item.count_candidate;
                    glyph["accepted"] = item.accepted;
                    evidence_json.push_back(std::move(glyph));
                }
                system_json["evidence"] = std::move(evidence_json);
                systems_json.push_back(std::move(system_json));
            }
            page_json["systems"] = std::move(systems_json);
            pages_json.push_back(std::move(page_json));
        }
        report["pages"] = std::move(pages_json);
        std::ofstream stream(unit_dir / "printed_chain.json", std::ios::binary);
        REQUIRE(stream.good());
        stream << common::write_json_string(report) << "\n";
    }
    SUCCEED("真实页诊断导出完成");
}
