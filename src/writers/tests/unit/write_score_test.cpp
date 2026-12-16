// A5：writers 统一入口 write_score —— 装配 lossy 合并、strict 拒绝、旧分步路径字节一致，
// 以及 staff_symbols 缺省/空向量安全。
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "catch_amalgamated.hpp"
#include "writers.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace writers = aiaomr::writers;
namespace fs = std::filesystem;

using aiaomr::test_support::make_crop;
using aiaomr::test_support::make_measures;
using aiaomr::test_support::make_metadata;
using aiaomr::test_support::make_skeleton;

namespace {

fs::path scratch_dir(const std::string& name) {
    const fs::path dir = fs::current_path() / ("writers_write_score_" + name);
    std::error_code error;
    fs::remove_all(dir, error);
    fs::create_directories(dir, error);
    return dir;
}

std::vector<std::uint8_t> read_bytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file),
                                     std::istreambuf_iterator<char>());
}

bool has_code(const std::vector<writers::LossyReason>& reasons, const std::string& code) {
    for (const writers::LossyReason& reason : reasons) {
        if (reason.code == code) {
            return true;
        }
    }
    return false;
}

void check_reasons_equal(const std::vector<writers::LossyReason>& actual,
                         const std::vector<writers::LossyReason>& expected) {
    REQUIRE(actual.size() == expected.size());
    for (std::size_t index = 0; index < expected.size(); ++index) {
        INFO("lossy reason index " << index);
        CHECK(actual[index].code == expected[index].code);
        CHECK(actual[index].message == expected[index].message);
    }
}

std::vector<writers::LossyReason> concat(const std::vector<writers::LossyReason>& first,
                                         const std::vector<writers::LossyReason>& second) {
    std::vector<writers::LossyReason> merged = first;
    merged.insert(merged.end(), second.begin(), second.end());
    return merged;
}

std::vector<std::string> concat(const std::vector<std::string>& first,
                                const std::vector<std::string>& second) {
    std::vector<std::string> merged = first;
    merged.insert(merged.end(), second.begin(), second.end());
    return merged;
}

// 4 个四分音符填满 4/4：写层严格写出不应有损。
writers::ScoreDocument complete_document() {
    writers::ScoreDocument document;
    document.header.title = "Complete";
    document.header.string_count = 4;
    document.header.tuning = {28, 33, 38, 43};
    document.header.tempo = 120;
    writers::Measure measure;
    measure.index = 1;
    measure.time_beats = 4;
    measure.time_beat_type = 4;
    for (int beat = 0; beat < 4; ++beat) {
        writers::Beat note;
        note.duration = writers::DurationValue::kQuarter;
        note.notes.push_back(
            writers::Note{1, static_cast<int>(beat), writers::NoteKind::kNormal, false, {}});
        measure.beats.push_back(std::move(note));
    }
    document.measures.push_back(std::move(measure));
    return document;
}

measure::MeasureResult measures_with_columns(int index, int column_count) {
    measure::MeasureResult result = make_measures({index});
    measure::MeasureData& data = *result.cells[0].measure;
    for (int column = 0; column < column_count; ++column) {
        measure::TabColumn tab_column;
        tab_column.x_ratio = 0.1f + 0.2f * static_cast<float>(column);
        measure::TabNote note;
        note.string = 1;
        note.fret = column + 3;
        tab_column.notes.push_back(note);
        data.columns.push_back(std::move(tab_column));
    }
    return result;
}

} // namespace

TEST_CASE("writers write_score: staff_symbols 省略等同空向量且不越界", "[writers][write_score]") {
    const fs::path dir = scratch_dir("default_staff_symbols");
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1), make_crop(2)};
    const measure::MeasureResult measures = make_measures({1, 2});
    const writers::WriterMetadata metadata = make_metadata("Score");

    const auto omitted = writers::assemble_layout(skeleton, measures, metadata);
    const auto explicit_empty = writers::assemble_layout(skeleton, measures, metadata, {});
    REQUIRE(omitted.ok());
    REQUIRE(explicit_empty.ok());
    CHECK(common::write_json_string(writers::to_json(omitted.value().document), true) ==
          common::write_json_string(writers::to_json(explicit_empty.value().document), true));

    const fs::path out = dir / "default_staff.gp5";
    auto written = writers::write_score(skeleton, measures, metadata, out);
    REQUIRE(written.ok());
    const writers::ScoreWriteResult& merged = written.value();
    // 无 staff 证据且无 TAB 数字：不猜休止，写层按空小节记 lossy。
    CHECK(merged.write.lossy);
    // 空小节不参与 duration_* 统计（validate 只对非空 beat 校验时值合计）。
    check_reasons_equal(merged.write.lossy_reasons,
                        {writers::LossyReason{
                            "empty_measure", "2 个小节没有 beat（空小节），文件可打开但需人工补"}});
    // 装配 warning 在前、写层 warning 在后，且与旧分步顺序一致。
    REQUIRE(merged.write.warnings.size() == 4);
    CHECK(merged.write.warnings[0].find("调弦未提供") != std::string::npos);
    CHECK(merged.write.warnings[1].find("tempo 未提供") != std::string::npos);
    CHECK(merged.write.warnings[2].find("measure 1: 没有 beat") != std::string::npos);
    CHECK(merged.write.warnings[3].find("measure 2: 没有 beat") != std::string::npos);
    REQUIRE(fs::exists(out));
    CHECK(read_bytes(out).size() == merged.write.bytes);

    std::error_code error;
    fs::remove_all(dir, error);
}

TEST_CASE("writers write_score: 空 staff_symbols 时 TAB 列按默认四分兜底并标 lossy",
          "[writers][write_score][strict]") {
    const fs::path dir = scratch_dir("tab_only");
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1)};
    const measure::MeasureResult measures = measures_with_columns(1, 4);
    const writers::WriterMetadata metadata = make_metadata("TabOnly");

    const fs::path out = dir / "tab_only.gp5";
    auto written = writers::write_score(skeleton, measures, metadata, out, {}, {});
    REQUIRE(written.ok());
    const writers::ScoreWriteResult& merged = written.value();
    REQUIRE(merged.layout.document.measures.size() == 1);
    CHECK(merged.layout.document.measures[0].beats.size() == 4);
    CHECK(has_code(merged.layout.lossy_reasons, "column_no_head"));
    CHECK(merged.write.lossy);
    check_reasons_equal(merged.write.lossy_reasons, merged.layout.lossy_reasons);
    CHECK(has_code(merged.write.lossy_reasons, "column_no_head"));
    CHECK_FALSE(has_code(merged.write.lossy_reasons, "empty_measure"));
    CHECK(fs::exists(out));

    const fs::path strict_out = dir / "tab_only_strict.gp5";
    auto strict = writers::write_score(skeleton, measures, metadata, strict_out,
                                       writers::WriteOptions{true}, {});
    REQUIRE_FALSE(strict.ok());
    CHECK(strict.error().code == common::ErrorCode::kWriteFailed);
    CHECK(strict.error().message.find("装配有损") != std::string::npos);
    CHECK(strict.error().message.find("column_no_head") != std::string::npos);
    CHECK_FALSE(fs::exists(strict_out));

    std::error_code error;
    fs::remove_all(dir, error);
}

TEST_CASE("writers write_score: 与 assemble+write_gp5 旧分步路径字节/诊断一致",
          "[writers][write_score]") {
    const fs::path dir = scratch_dir("legacy_parity");
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1), make_crop(2)};
    skeleton.meta.navigations.push_back(
        skeleton::NavigationMark{1, skeleton::NavigationKind::kSegno});
    const measure::MeasureResult measures = make_measures({1, 2});
    const writers::WriterMetadata metadata = make_metadata("Parity", "Artist");

    const fs::path legacy_out = dir / "legacy.gp5";
    const auto layout = writers::assemble_layout(skeleton, measures, metadata, {});
    REQUIRE(layout.ok());
    const auto legacy = writers::write_gp5(layout.value().document, legacy_out, {});
    REQUIRE(legacy.ok());

    const fs::path unified_out = dir / "unified.gp5";
    auto unified = writers::write_score(skeleton, measures, metadata, unified_out, {}, {});
    REQUIRE(unified.ok());
    CHECK(common::write_json_string(writers::to_json(unified.value().layout.document), true) ==
          common::write_json_string(writers::to_json(layout.value().document), true));
    CHECK(unified.value().layout.lossy_reasons.size() == layout.value().lossy_reasons.size());
    for (std::size_t index = 0; index < layout.value().lossy_reasons.size(); ++index) {
        CHECK(unified.value().layout.lossy_reasons[index].code ==
              layout.value().lossy_reasons[index].code);
        CHECK(unified.value().layout.lossy_reasons[index].message ==
              layout.value().lossy_reasons[index].message);
    }
    check_reasons_equal(unified.value().write.lossy_reasons,
                        concat(layout.value().lossy_reasons, legacy.value().lossy_reasons));
    CHECK(unified.value().write.warnings ==
          concat(layout.value().warnings, legacy.value().warnings));
    CHECK(unified.value().write.lossy == true);
    CHECK(has_code(unified.value().write.lossy_reasons, "navigation_dropped"));
    CHECK(has_code(unified.value().write.lossy_reasons, "empty_measure"));
    CHECK(unified.value().write.bytes == legacy.value().bytes);
    CHECK(unified.value().write.measures == legacy.value().measures);
    CHECK(unified.value().write.incomplete_beats == legacy.value().incomplete_beats);
    CHECK(read_bytes(unified_out) == read_bytes(legacy_out));

    // LayoutResult 重载与装配入口合并结果一致（只差输出路径）。
    const fs::path from_layout_out = dir / "from_layout.gp5";
    const auto from_layout = writers::write_score(layout.value(), from_layout_out, {});
    REQUIRE(from_layout.ok());
    check_reasons_equal(from_layout.value().lossy_reasons, unified.value().write.lossy_reasons);
    CHECK(from_layout.value().warnings == unified.value().write.warnings);
    CHECK(from_layout.value().lossy == unified.value().write.lossy);
    CHECK(from_layout.value().bytes == unified.value().write.bytes);
    CHECK(read_bytes(from_layout_out) == read_bytes(unified_out));

    std::error_code error;
    fs::remove_all(dir, error);
}

TEST_CASE("writers write_score: LayoutResult 重载的装配 lossy 与 strict 拒绝",
          "[writers][write_score]") {
    const fs::path dir = scratch_dir("layout_overload");
    writers::LayoutResult layout;
    layout.document = complete_document();
    layout.warnings.push_back("装配 warning");
    layout.lossy_reasons.push_back(writers::LossyReason{"navigation_dropped", "导航记号未写出"});

    const fs::path relaxed_out = dir / "relaxed.gp5";
    const auto relaxed = writers::write_score(layout, relaxed_out, {});
    REQUIRE(relaxed.ok());
    CHECK(relaxed.value().lossy);
    check_reasons_equal(relaxed.value().lossy_reasons, layout.lossy_reasons);
    CHECK(relaxed.value().warnings == layout.warnings);
    // 文档本身完整：字节与直接 write_gp5 相同（合并只改诊断，不改编码）。
    const fs::path document_out = dir / "document.gp5";
    const auto direct = writers::write_gp5(layout.document, document_out, {});
    REQUIRE(direct.ok());
    CHECK(relaxed.value().bytes == direct.value().bytes);
    CHECK(read_bytes(relaxed_out) == read_bytes(document_out));
    CHECK(fs::exists(relaxed_out));

    const fs::path strict_out = dir / "strict_assembly.gp5";
    const auto strict = writers::write_score(layout, strict_out, writers::WriteOptions{true});
    REQUIRE_FALSE(strict.ok());
    CHECK(strict.error().code == common::ErrorCode::kWriteFailed);
    CHECK(strict.error().message ==
          "strict 写出被拒绝，装配有损: navigation_dropped: 导航记号未写出");
    CHECK_FALSE(fs::exists(strict_out));

    // 装配无 lossy 时 strict 仍要拦住写层 lossy（空小节），不落盘。
    writers::LayoutResult empty_layout;
    empty_layout.document = complete_document();
    empty_layout.document.measures.front().beats.clear();
    const fs::path write_strict_out = dir / "strict_write.gp5";
    const auto write_strict =
        writers::write_score(empty_layout, write_strict_out, writers::WriteOptions{true});
    REQUIRE_FALSE(write_strict.ok());
    CHECK(write_strict.error().code == common::ErrorCode::kWriteFailed);
    CHECK(write_strict.error().message.find("文件有损") != std::string::npos);
    CHECK(write_strict.error().message.find("empty_measure") != std::string::npos);
    CHECK_FALSE(fs::exists(write_strict_out));

    std::error_code error;
    fs::remove_all(dir, error);
}
