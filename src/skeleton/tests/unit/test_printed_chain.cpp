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

#include "test_printed_chain_utils.hpp"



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
