// A5：writers 统一入口 write_score —— 装配 lossy 合并、strict 拒绝、直接 write_gp7 字节一致，
// 以及 staff_symbols 缺省/空向量安全。
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "catch_amalgamated.hpp"
#include "io.hpp"
#include "writers.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace assemble = aiaomr::assemble;
namespace writers = aiaomr::writers;
namespace fs = std::filesystem;

using aiaomr::test_support::complete_document;
using aiaomr::test_support::has_lossy_code;
using aiaomr::test_support::make_crop;
using aiaomr::test_support::make_measures;
using aiaomr::test_support::make_metadata;
using aiaomr::test_support::make_skeleton;
using aiaomr::test_support::read_bytes;
using aiaomr::test_support::same_lossy_reasons;
using aiaomr::test_support::ScratchDir;
using aiaomr::test_support::sync_target_projection;

namespace {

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

TEST_CASE("writers write_score: 空 staff_symbols 时 TAB 列按默认四分兜底并标 lossy",
          "[writers][write_score][strict]") {
    ScratchDir dir("writers_write_score_tab_only");
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1)};
    const measure::MeasureResult measures = measures_with_columns(1, 4);
    const assemble::WriterMetadata metadata = make_metadata("TabOnly");

    const fs::path out = dir / "tab_only.gp";
    auto written = writers::write_score(skeleton, measures, metadata, out, {}, {});
    REQUIRE(written.ok());
    const writers::ScoreWriteResult& merged = written.value();
    REQUIRE(merged.layout.document.measures.size() == 1);
    CHECK(merged.layout.document.measures[0].beats.size() == 4);
    CHECK(has_lossy_code(merged.layout.lossy_reasons, "column_no_head"));
    CHECK(merged.write.lossy);
    CHECK(same_lossy_reasons(merged.write.lossy_reasons, merged.layout.lossy_reasons));
    CHECK_FALSE(has_lossy_code(merged.write.lossy_reasons, "empty_measure"));
    CHECK(fs::exists(out));

    const fs::path strict_out = dir / "tab_only_strict.gp";
    auto strict = writers::write_score(skeleton, measures, metadata, strict_out,
                                       writers::WriteOptions{true}, {});
    REQUIRE_FALSE(strict.ok());
    CHECK(strict.error().code == common::ErrorCode::kWriteFailed);
    CHECK(strict.error().message.find("装配有损") != std::string::npos);
    CHECK(strict.error().message.find("column_no_head") != std::string::npos);
    CHECK_FALSE(fs::exists(strict_out));

}

TEST_CASE("writers write_score: LayoutResult 重载的装配 lossy 与 strict 拒绝",
          "[writers][write_score]") {
    ScratchDir dir("writers_write_score_layout_overload");
    assemble::LayoutResult layout;
    layout.document = complete_document();
    layout.warnings.push_back("装配 warning");
    layout.lossy_reasons.push_back(
        assemble::LossyReason{"column_no_head", "TAB 数字没有符头时值证据"});

    const fs::path relaxed_out = dir / "relaxed.gp";
    const auto relaxed = writers::write_score(layout, relaxed_out, {});
    REQUIRE(relaxed.ok());
    CHECK(relaxed.value().lossy);
    CHECK(same_lossy_reasons(relaxed.value().lossy_reasons, layout.lossy_reasons));
    CHECK(relaxed.value().warnings == layout.warnings);
    // 文档本身完整：字节与直接 write_gp7 相同（合并只改诊断，不改编码）。
    const fs::path document_out = dir / "document.gp";
    const auto direct = writers::write_gp7(layout.document, document_out, {});
    REQUIRE(direct.ok());
    CHECK(relaxed.value().bytes == direct.value().bytes);
    CHECK(read_bytes(relaxed_out) == read_bytes(document_out));
    CHECK(fs::exists(relaxed_out));

    const fs::path strict_out = dir / "strict_assembly.gp";
    const auto strict = writers::write_score(layout, strict_out, writers::WriteOptions{true});
    REQUIRE_FALSE(strict.ok());
    CHECK(strict.error().code == common::ErrorCode::kWriteFailed);
    CHECK(strict.error().message.find("装配有损") != std::string::npos);
    CHECK(strict.error().message.find("column_no_head") != std::string::npos);
    CHECK_FALSE(fs::exists(strict_out));

    // 装配无 lossy 时 strict 仍要拦住写层 lossy（空小节），不落盘。
    assemble::LayoutResult empty_layout;
    empty_layout.document = complete_document();
    empty_layout.document.tracks[0].measures[0].staves[0].beats.clear();
    sync_target_projection(empty_layout.document);
    const fs::path write_strict_out = dir / "strict_write.gp";
    const auto write_strict =
        writers::write_score(empty_layout, write_strict_out, writers::WriteOptions{true});
    REQUIRE_FALSE(write_strict.ok());
    CHECK(write_strict.error().code == common::ErrorCode::kWriteFailed);
    CHECK(write_strict.error().message.find("文件有损") != std::string::npos);
    CHECK(write_strict.error().message.find("empty_measure") != std::string::npos);
    CHECK_FALSE(fs::exists(write_strict_out));

    // 装配与写层同时有损：装配原因排在前（对外顺序契约）。
    assemble::LayoutResult both = layout;
    both.document.tracks[0].measures[0].staves[0].beats.clear();
    sync_target_projection(both.document);
    const fs::path both_out = dir / "both.gp";
    const auto merged = writers::write_score(both, both_out, {});
    REQUIRE(merged.ok());
    REQUIRE(merged.value().lossy_reasons.size() == 2);
    CHECK(merged.value().lossy_reasons[0].code == "column_no_head");
    CHECK(merged.value().lossy_reasons[1].code == "empty_measure");
    CHECK_FALSE(merged.value().warnings.empty());
    CHECK(merged.value().warnings.front() == "装配 warning");
}
