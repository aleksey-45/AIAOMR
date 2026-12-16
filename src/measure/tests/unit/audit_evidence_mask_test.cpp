// P0-5/P0-14：audit mask 的 evidence accepted/rejected 语义与坐标帧回归。
// 这里只用小尺寸几何墨迹/框测 mask 规则（不构造页面样本）；真实裁片回归见 api/audit_test.cpp。
#include <initializer_list>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "opencv2/core.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../../internal/evidence_semantics.hpp"
#include "../../audit/internal.hpp"
#include "../../internal/row_frame.hpp"

namespace common = aiaomr::common;
namespace detail = aiaomr::measure::detail;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;

namespace {

bool mask_at(const cv::Mat& mask, int x, int y) {
    return x >= 0 && y >= 0 && x < mask.cols && y < mask.rows && mask.at<uint8_t>(y, x) != 0;
}

measure::Evidence evidence(const char* kind, common::Rect box) {
    measure::Evidence item;
    item.kind = kind;
    item.box = box;
    return item;
}

skeleton::MeasureInput tiny_crop() {
    skeleton::MeasureInput crop;
    crop.index = 1;
    crop.deg = 20.0f;
    return crop;
}

} // namespace

TEST_CASE("audit evidence: rejected 不进 symbol mask、accepted notehead_score 进",
          "[measure][audit][evidence]") {
    skeleton::MeasureInput crop = tiny_crop();
    // 单行 staff 偏移：accepted symbol evidence 在 staff 子图帧，需加 offset 一次。
    crop.staff_local_box = common::Rect{10, 6, 100, 60};
    measure::MeasureData data;
    measure::RestData rests;
    measure::StaffSymbols symbols;
    // 已接受救援符头分数证据：单行 staff 帧 {10,10,6,6} → crop.image 帧 {20,16,6,6}。
    symbols.evidence.push_back(evidence("notehead_score", common::Rect{10, 10, 6, 6}));
    // 被拒 notehead 证据（staff 帧）。
    symbols.evidence.push_back(evidence("notehead_top_edge_fragment", common::Rect{40, 10, 6, 6}));
    symbols.evidence.push_back(evidence("notehead_off_staff", common::Rect{70, 10, 6, 6}));
    symbols.evidence.push_back(evidence("notehead_flat_shape", common::Rect{100, 10, 6, 6}));
    // 被拒/诊断 rest 证据（rest 帧 = crop.image 帧）。
    rests.evidence.push_back(evidence("rest_near_note", common::Rect{10, 40, 6, 6}));
    rests.evidence.push_back(evidence("rest_shape_unknown", common::Rect{30, 40, 6, 6}));
    rests.evidence.push_back(evidence("rest_tab_overlap", common::Rect{50, 40, 6, 6}));
    rests.evidence.push_back(evidence("multi_rest_bar", common::Rect{70, 40, 6, 6}));
    rests.evidence.push_back(evidence("rest_timesig_glyph", common::Rect{90, 40, 6, 6}));
    rests.evidence.push_back(evidence("rest_ambiguous_whole_half", common::Rect{110, 40, 6, 6}));
    rests.evidence.push_back(evidence("full_bar_fallback_crop_center", common::Rect{10, 60, 6, 6}));
    rests.evidence.push_back(evidence("unknown_future_kind", common::Rect{30, 60, 6, 6}));

    const cv::Mat ink = cv::Mat::zeros(140, 140, CV_8U);
    const detail::CropFrame frame = detail::resolve_crop_frame(crop);
    REQUIRE_FALSE(frame.multi_staff_row);
    REQUIRE(frame.symbols_frame == detail::MeasureFrame::kStaffFrame);
    REQUIRE(frame.symbols_offset_x == 10);
    REQUIRE(frame.symbols_offset_y == 6);
    REQUIRE(frame.rests_frame == detail::MeasureFrame::kCropImage);
    REQUIRE(frame.rests_offset_x == 0);
    REQUIRE(frame.rests_offset_y == 0);

    const detail::AuditMasks masks =
        detail::build_audit_masks(crop, data, rests, symbols, frame, cv::Mat(), ink, crop.deg);
    const cv::Mat& symbol = masks.symbol_shape;

    // accepted notehead_score：加 offset 后覆盖 crop.image 帧 {20,16,6,6}。
    CHECK(mask_at(symbol, 23, 19));
    CHECK_FALSE(mask_at(symbol, 13, 13)); // 未加 offset 的位置不应被覆盖
    // 被拒 notehead 证据（加 offset 后的 crop.image 帧位置）均不得进 mask。
    CHECK_FALSE(mask_at(symbol, 53, 19));  // notehead_top_edge_fragment
    CHECK_FALSE(mask_at(symbol, 83, 19));  // notehead_off_staff
    CHECK_FALSE(mask_at(symbol, 113, 19)); // notehead_flat_shape
    // 未加 offset 的原始 staff 帧位置也不得被覆盖（防“拒绝证据绕过 offset 进 mask”）。
    CHECK_FALSE(mask_at(symbol, 43, 13));
    CHECK_FALSE(mask_at(symbol, 73, 13));
    CHECK_FALSE(mask_at(symbol, 103, 13));
    // 被拒/诊断 rest 证据（rest 帧就是 crop.image 帧）不得进 mask。
    CHECK_FALSE(mask_at(symbol, 13, 43));  // rest_near_note
    CHECK_FALSE(mask_at(symbol, 33, 43));  // rest_shape_unknown
    CHECK_FALSE(mask_at(symbol, 53, 43));  // rest_tab_overlap
    CHECK_FALSE(mask_at(symbol, 73, 43));  // multi_rest_bar
    CHECK_FALSE(mask_at(symbol, 93, 43));  // rest_timesig_glyph
    CHECK_FALSE(mask_at(symbol, 113, 43)); // rest_ambiguous_whole_half
    CHECK_FALSE(mask_at(symbol, 13, 63));  // full_bar_fallback_crop_center（diagnostic）
    CHECK_FALSE(mask_at(symbol, 33, 63));  // 未登记 kind 默认 rejected
}

TEST_CASE("audit masks/count: slides/accidentals/dots 进 mask 且 detected 计数同源",
          "[measure][audit][evidence][frame]") {
    skeleton::MeasureInput crop = tiny_crop();
    measure::MeasureData data;
    measure::RestData rests;
    measure::StaffSymbols symbols;

    measure::NoteHead head;
    head.box = common::Rect{6, 6, 8, 8};
    head.cx = 10.0f;
    head.cy = 10.0f;
    symbols.noteheads.push_back(head);
    measure::Accidental accidental;
    accidental.box = common::Rect{30, 6, 6, 8};
    accidental.center_x = 33.0f;
    accidental.center_y = 10.0f;
    symbols.accidentals.push_back(accidental);
    measure::DotMark dot;
    dot.box = common::Rect{50, 8, 4, 4};
    dot.center_x = 52.0f;
    dot.center_y = 10.0f;
    symbols.dots.push_back(dot);
    measure::StaffSlide slide;
    slide.box = common::Rect{70, 10, 12, 6};
    slide.points = {common::PointF{70.0f, 16.0f}, common::PointF{82.0f, 10.0f}};
    symbols.slides.push_back(slide);
    measure::StaffRest rest;
    rest.box = common::Rect{30, 40, 8, 6};
    rests.rests.push_back(rest);

    // TAB 内容证据 = accepted；原因码 = rejected。
    data.evidence.push_back(evidence("tab_digit", common::Rect{6, 80, 8, 8}));
    data.evidence.push_back(evidence("tab_slide", common::Rect{50, 80, 6, 6}));
    data.evidence.push_back(evidence("glyph_unreadable", common::Rect{30, 80, 8, 8}));
    // staff/rest 的 accepted/rejected 证据。
    symbols.evidence.push_back(evidence("notehead_score", common::Rect{90, 80, 6, 6}));
    symbols.evidence.push_back(evidence("notehead_off_staff", common::Rect{70, 80, 6, 6}));
    rests.evidence.push_back(evidence("rest_near_note", common::Rect{110, 80, 6, 6}));

    const cv::Mat ink = cv::Mat::zeros(120, 160, CV_8U);
    const detail::CropFrame frame = detail::resolve_crop_frame(crop);
    const detail::AuditMasks masks =
        detail::build_audit_masks(crop, data, rests, symbols, frame, cv::Mat(), ink, crop.deg);
    const cv::Mat& symbol = masks.symbol_shape;

    CHECK(mask_at(symbol, 10, 10));        // notehead
    CHECK(mask_at(symbol, 33, 10));        // accidental
    CHECK(mask_at(symbol, 52, 10));        // dot
    CHECK(mask_at(symbol, 76, 13));        // staff slide 折线中点
    CHECK(mask_at(symbol, 34, 43));        // rest
    CHECK(mask_at(symbol, 10, 84));        // tab_digit
    CHECK(mask_at(symbol, 53, 83));        // tab_slide evidence 框
    CHECK(mask_at(symbol, 93, 83));        // accepted notehead_score
    CHECK_FALSE(mask_at(symbol, 34, 84));  // glyph_unreadable（拒绝原因码）
    CHECK_FALSE(mask_at(symbol, 73, 83));  // notehead_off_staff（拒绝）
    CHECK_FALSE(mask_at(symbol, 113, 83)); // rest_near_note（拒绝）

    measure::CoverageAudit audit;
    (void)detail::compute_coverage_metrics(ink, masks, frame, symbols, rests, data, crop.deg,
                                           audit);
    // detected = noteheads(1)+slides(1)+accidentals(1)+dots(1)+rests(1)+TAB 内容证据(2)
    // = 7；notehead_score 是已计数救援符头的佐证不重复计数；rejected 证据不计数。
    CHECK(audit.metrics.detected_symbol_count == 7);
}

TEST_CASE("audit frame: 单行 staff 只加一次 offset，rests/TAB 按各自帧",
          "[measure][audit][frame]") {
    skeleton::MeasureInput crop = tiny_crop();
    crop.staff_local_box = common::Rect{10, 7, 120, 70};
    crop.tab_local_box = common::Rect{5, 40, 110, 40};
    crop.staff_lines = {20.0f, 30.0f, 40.0f, 50.0f, 60.0f};
    measure::MeasureData data;
    measure::RestData rests;
    measure::StaffSymbols symbols;
    measure::NoteHead head;
    head.box = common::Rect{20, 10, 6, 6};
    head.cx = 23.0f;
    head.cy = 13.0f;
    symbols.noteheads.push_back(head);
    measure::StaffRest rest;
    rest.box = common::Rect{70, 20, 6, 6};
    rests.rests.push_back(rest);
    data.evidence.push_back(evidence("tab_digit", common::Rect{10, 80, 6, 6}));

    const detail::CropFrame frame = detail::resolve_crop_frame(crop);
    CHECK_FALSE(frame.multi_staff_row);
    CHECK(frame.symbols_frame == detail::MeasureFrame::kStaffFrame);
    CHECK(frame.symbols_offset_x == 10);
    CHECK(frame.symbols_offset_y == 7);
    CHECK(frame.rests_frame == detail::MeasureFrame::kCropImage);
    CHECK(frame.rests_offset_x == 0);
    CHECK(frame.rests_offset_y == 0);
    CHECK(frame.tab_offset_x == 5);
    CHECK(frame.tab_offset_y == 40);
    // 无 rows 时行线 fallback 到 crop.staff_lines，并按 staff_local_box.y 平移到 crop.image 帧。
    REQUIRE(frame.staff_lines.size() == 5);
    CHECK(frame.staff_lines[0] == 27.0f);
    CHECK(frame.staff_lines[4] == 67.0f);

    const cv::Mat ink = cv::Mat::zeros(140, 160, CV_8U);
    const detail::AuditMasks masks =
        detail::build_audit_masks(crop, data, rests, symbols, frame, cv::Mat(), ink, crop.deg);
    const cv::Mat& symbol = masks.symbol_shape;
    // staff 符号：staff 帧 {20,10,6,6} + (10,7) → crop.image 帧 {30,17,6,6}。
    CHECK(mask_at(symbol, 33, 20));
    CHECK_FALSE(mask_at(symbol, 23, 13));
    // rests：crop.image 帧 {70,20,6,6}，不得再加 staff offset（否则会到 {80,27}）。
    CHECK(mask_at(symbol, 73, 23));
    CHECK_FALSE(mask_at(symbol, 83, 30));
    // TAB evidence：tab 帧 {10,80,6,6} + (5,40) → crop.image 帧 {15,120,6,6}。
    CHECK(mask_at(symbol, 18, 123));
    CHECK_FALSE(mask_at(symbol, 13, 113));
}

TEST_CASE("audit frame: 多行合并 symbols/rests 已在 crop.image 帧，不应再加 offset",
          "[measure][audit][frame]") {
    skeleton::MeasureInput crop = tiny_crop();
    crop.staff_local_box = common::Rect{10, 7, 120, 70};
    skeleton::MeasureRow row0;
    row0.kind = skeleton::RowKind::kStaff;
    row0.local_box = common::Rect{10, 7, 120, 50};
    row0.lines = {5.0f, 10.0f, 15.0f, 20.0f, 25.0f};
    skeleton::MeasureRow row1;
    row1.kind = skeleton::RowKind::kStaff;
    row1.local_box = common::Rect{10, 70, 120, 40};
    row1.lines = {5.0f, 10.0f, 15.0f, 20.0f, 25.0f};
    crop.rows = {row0, row1};
    crop.staff_lines = {5.0f, 10.0f, 15.0f, 20.0f, 25.0f};
    // 仅 1 个可读 staff 行（单行 rows）仍走 staff 帧；>1 才合并到 crop.frame。
    skeleton::MeasureInput single_rows = tiny_crop();
    single_rows.staff_local_box = row0.local_box;
    single_rows.rows = {row0};
    const detail::CropFrame single_frame = detail::resolve_crop_frame(single_rows);
    CHECK_FALSE(single_frame.multi_staff_row);
    CHECK(single_frame.symbols_frame == detail::MeasureFrame::kStaffFrame);
    CHECK(single_frame.symbols_offset_x == 10);
    CHECK(single_frame.symbols_offset_y == 7);
    REQUIRE(single_frame.staff_lines.size() == 5);
    CHECK(single_frame.staff_lines[0] == 12.0f);

    measure::MeasureData data;
    measure::RestData rests;
    measure::StaffSymbols symbols;
    measure::NoteHead head;
    head.box = common::Rect{20, 10, 6, 6};
    head.cx = 23.0f;
    head.cy = 13.0f;
    symbols.noteheads.push_back(head);
    measure::StaffRest rest;
    rest.box = common::Rect{70, 20, 6, 6};
    rests.rests.push_back(rest);

    const detail::CropFrame frame = detail::resolve_crop_frame(crop);
    CHECK(frame.multi_staff_row);
    CHECK(frame.symbols_frame == detail::MeasureFrame::kCropImage);
    CHECK(frame.symbols_offset_x == 0);
    CHECK(frame.symbols_offset_y == 0);
    CHECK(frame.rests_frame == detail::MeasureFrame::kCropImage);
    CHECK(frame.rests_offset_x == 0);
    CHECK(frame.rests_offset_y == 0);
    // 两行 staff 线都并入 crop.image 帧：row0 +7 → 12..32，row1 +70 → 75..95。
    REQUIRE(frame.staff_lines.size() == 10);
    CHECK(frame.staff_lines ==
          std::vector<float>{12.0f, 17.0f, 22.0f, 27.0f, 32.0f, 75.0f, 80.0f, 85.0f, 90.0f, 95.0f});

    const cv::Mat ink = cv::Mat::zeros(140, 160, CV_8U);
    const detail::AuditMasks masks =
        detail::build_audit_masks(crop, data, rests, symbols, frame, cv::Mat(), ink, crop.deg);
    const cv::Mat& symbol = masks.symbol_shape;
    // symbols 已在 crop.image 帧 {20,10,6,6}，不应再加 staff offset（否则到 {30,17}）。
    CHECK(mask_at(symbol, 23, 13));
    CHECK_FALSE(mask_at(symbol, 33, 20));
    // rests 已在 crop.image 帧 {70,20,6,6}。
    CHECK(mask_at(symbol, 73, 23));
    CHECK_FALSE(mask_at(symbol, 83, 30));
    // hard mask 覆盖第二行 staff 线（若只收首行会漏掉 y=80）。
    CHECK(mask_at(masks.hard_structure, 80, 22));
    CHECK(mask_at(masks.hard_structure, 80, 80));
}

TEST_CASE("audit evidence: kind 分类表显式区分 accepted/rejected/diagnostic",
          "[measure][audit][evidence]") {
    using detail::EvidenceDisposition;
    CHECK(detail::evidence_disposition("notehead_score") == EvidenceDisposition::kAccepted);
    CHECK(detail::evidence_disposition("tab_digit") == EvidenceDisposition::kAccepted);
    CHECK(detail::evidence_disposition("tab_tie") == EvidenceDisposition::kAccepted);
    CHECK(detail::evidence_disposition("tab_mute") == EvidenceDisposition::kAccepted);
    CHECK(detail::evidence_disposition("tab_slide") == EvidenceDisposition::kAccepted);
    CHECK(detail::evidence_disposition("notehead_top_edge_fragment") ==
          EvidenceDisposition::kRejected);
    CHECK(detail::evidence_disposition("notehead_off_staff") == EvidenceDisposition::kRejected);
    CHECK(detail::evidence_disposition("notehead_flat_shape") == EvidenceDisposition::kRejected);
    for (const char* kind :
         {"rest_near_note", "rest_timesig_glyph", "multi_rest_bar", "rest_shape_unknown",
          "rest_tab_overlap", "rest_ambiguous_whole_half"}) {
        CHECK(detail::evidence_disposition(kind) == EvidenceDisposition::kRejected);
        CHECK_FALSE(detail::evidence_explains_ink(kind));
    }
    CHECK(detail::evidence_disposition("full_bar_fallback_crop_center") ==
          EvidenceDisposition::kDiagnostic);
    CHECK_FALSE(detail::evidence_explains_ink("full_bar_fallback_crop_center"));
    CHECK(detail::evidence_disposition("unknown_future_kind") == EvidenceDisposition::kRejected);
    CHECK_FALSE(detail::evidence_explains_ink("unknown_future_kind"));
}

TEST_CASE("row frame: shift_symbols_to_crop 只平移 rests 模板/重叠用到的符号几何",
          "[measure][audit][frame]") {
    measure::StaffSymbols symbols;
    measure::NoteHead head;
    head.box = common::Rect{1, 2, 3, 4};
    head.cx = 2.5f;
    head.cy = 4.0f;
    symbols.noteheads.push_back(head);
    measure::Stem stem;
    stem.box = common::Rect{5, 6, 7, 8};
    stem.x = 8.0f;
    stem.y_top = 6.0f;
    stem.y_bottom = 14.0f;
    symbols.stems.push_back(stem);
    measure::BeamMark beam;
    beam.quad = {common::PointF{10.0f, 11.0f}, common::PointF{12.0f, 11.0f},
                 common::PointF{12.0f, 13.0f}, common::PointF{10.0f, 13.0f}};
    symbols.beams.push_back(beam);

    detail::shift_symbols_to_crop(symbols, 7, 9);

    CHECK(symbols.noteheads[0].box.x == 8);
    CHECK(symbols.noteheads[0].box.y == 11);
    CHECK(symbols.noteheads[0].cx == Catch::Approx(9.5f));
    CHECK(symbols.noteheads[0].cy == Catch::Approx(13.0f));
    CHECK(symbols.stems[0].box.x == 12);
    CHECK(symbols.stems[0].box.y == 15);
    CHECK(symbols.stems[0].x == Catch::Approx(15.0f));
    CHECK(symbols.stems[0].y_top == Catch::Approx(15.0f));
    CHECK(symbols.stems[0].y_bottom == Catch::Approx(23.0f));
    CHECK(symbols.beams[0].quad[0].x == Catch::Approx(17.0f));
    CHECK(symbols.beams[0].quad[0].y == Catch::Approx(20.0f));
    CHECK(symbols.beams[0].quad[2].x == Catch::Approx(19.0f));
    CHECK(symbols.beams[0].quad[2].y == Catch::Approx(22.0f));
}
