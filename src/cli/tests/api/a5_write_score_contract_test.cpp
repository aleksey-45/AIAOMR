// A5：直接 writers::write_score 与 CLI write_score 的 strict 拒绝/合并 lossy 同源一致。
// CLI 只映射选项；装配 lossy/warning 与写层校验顺序由 writers 统一决定。
#include <algorithm>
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
#include "pipeline/write_stage.hpp"
#include "writers.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace assemble = aiaomr::assemble;
namespace writers = aiaomr::writers;
namespace fs = std::filesystem;

using aiaomr::test_support::has_lossy_code;
using aiaomr::test_support::make_crop;
using aiaomr::test_support::make_measures;
using aiaomr::test_support::make_metadata;
using aiaomr::test_support::make_skeleton;
using aiaomr::test_support::read_bytes;
using aiaomr::test_support::same_lossy_reasons;
using aiaomr::test_support::ScratchDir;

namespace {

skeleton::SkeletonResult navigation_skeleton() {
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1), make_crop(2)};
    skeleton.meta.navigations.push_back(
        skeleton::NavigationMark{1, skeleton::NavigationKind::kSegno});
    return skeleton;
}

} // namespace

TEST_CASE("A5: CLI 与直接 API 的合并 lossy/strict 一致（装配 + 写层双侧有损）",
          "[cli][write_stage][a5]") {
    ScratchDir dir("cli_a5_write_score_both_sides");
    const skeleton::SkeletonResult skeleton = navigation_skeleton();
    const measure::MeasureResult measures = make_measures({1, 2});
    const assemble::WriterMetadata metadata = make_metadata("stub");
    const fs::path cli_out = dir / "cli.gp5";
    const fs::path api_out = dir / "api.gp5";

    // 非 strict：CLI 包装与 writers 统一入口的结果、顺序、字节完全一致。
    auto cli_staged = aiaomr::cli::write_score(skeleton, measures, metadata, cli_out, false);
    REQUIRE(cli_staged.ok());
    auto direct = writers::write_score(skeleton, measures, metadata, api_out, {}, {});
    REQUIRE(direct.ok());
    const writers::WriteResult& cli_written = cli_staged.value().write;
    const writers::WriteResult& api_written = direct.value().write;
    CHECK(cli_written.lossy);
    CHECK(api_written.lossy);
    CHECK(same_lossy_reasons(cli_written.lossy_reasons, api_written.lossy_reasons));
    CHECK(cli_written.warnings == api_written.warnings);
    CHECK(cli_written.bytes == api_written.bytes);
    CHECK(cli_written.measures == api_written.measures);
    CHECK(cli_written.incomplete_beats == api_written.incomplete_beats);
    CHECK(read_bytes(cli_out) == read_bytes(api_out));
    // 装配保留导航（模型字段），navigation_dropped 由 GP5 写层产出；它排在校验 lossy
    // 之前，所以合并后的 code 顺序与改前一致。
    CHECK(cli_staged.value().layout.document.navigations.size() == 1);
    CHECK(cli_staged.value().layout.lossy_reasons.empty());
    REQUIRE(cli_written.lossy_reasons.size() >= 2);
    CHECK(cli_written.lossy_reasons.front().code == "navigation_dropped");
    CHECK(cli_written.lossy_reasons.front().message == "导航记号未写出（1 处）");
    CHECK(has_lossy_code(cli_written.lossy_reasons, "empty_measure"));
    const auto nav_warning = std::find(cli_written.warnings.begin(), cli_written.warnings.end(),
                                       "导航记号未写出（1 处）");
    const auto empty_warning = std::find_if(
        cli_written.warnings.begin(), cli_written.warnings.end(),
        [](const std::string& warning) { return warning.find("空小节") != std::string::npos; });
    REQUIRE(nav_warning != cli_written.warnings.end());
    REQUIRE(empty_warning != cli_written.warnings.end());
    CHECK(nav_warning < empty_warning);
    CHECK(common::write_json_string(assemble::to_json(cli_staged.value().layout.document), true) ==
          common::write_json_string(assemble::to_json(direct.value().layout.document), true));

    // strict：两侧都在落盘前以同一错误码/消息拒绝，产物不存在。
    fs::remove(cli_out);
    fs::remove(api_out);
    auto cli_strict = aiaomr::cli::write_score(skeleton, measures, metadata, cli_out, true);
    auto api_strict = writers::write_score(skeleton, measures, metadata, api_out,
                                           writers::WriteOptions{true}, {});
    REQUIRE_FALSE(cli_strict.ok());
    REQUIRE_FALSE(api_strict.ok());
    CHECK(cli_strict.error().code == api_strict.error().code);
    CHECK(cli_strict.error().code == common::ErrorCode::kWriteFailed);
    CHECK(cli_strict.error().message == api_strict.error().message);
    CHECK(cli_strict.error().message.find("文件有损") != std::string::npos);
    CHECK(cli_strict.error().message.find("装配有损") == std::string::npos);
    CHECK(cli_strict.error().message.find("navigation_dropped") != std::string::npos);
    CHECK_FALSE(fs::exists(cli_out));
    CHECK_FALSE(fs::exists(api_out));

}

TEST_CASE("A5: CLI 与直接 API 的写层 lossy/strict 一致（abstain 空小节）",
          "[cli][write_stage][a5][strict]") {
    ScratchDir dir("cli_a5_write_score_write_layer");
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1)};
    measure::MeasureResult measures = make_measures({1});
    // TAB 弃权 → 不猜拍/休止；装配无 lossy，写层按空小节记 lossy。
    measures.cells[0].measure->abstain = measure::Abstain{"unreadable"};
    const assemble::WriterMetadata metadata = make_metadata("stub");
    const fs::path cli_out = dir / "cli.gp5";
    const fs::path api_out = dir / "api.gp5";

    auto cli_staged = aiaomr::cli::write_score(skeleton, measures, metadata, cli_out, false);
    REQUIRE(cli_staged.ok());
    auto direct = writers::write_score(skeleton, measures, metadata, api_out, {}, {});
    REQUIRE(direct.ok());
    const writers::WriteResult& cli_written = cli_staged.value().write;
    const writers::WriteResult& api_written = direct.value().write;
    CHECK(cli_staged.value().layout.lossy_reasons.empty());
    CHECK(cli_written.lossy);
    CHECK(same_lossy_reasons(cli_written.lossy_reasons, api_written.lossy_reasons));
    CHECK(cli_written.warnings == api_written.warnings);
    CHECK(cli_written.bytes == api_written.bytes);
    CHECK(read_bytes(cli_out) == read_bytes(api_out));
    CHECK(has_lossy_code(cli_written.lossy_reasons, "empty_measure"));

    fs::remove(cli_out);
    fs::remove(api_out);
    auto cli_strict = aiaomr::cli::write_score(skeleton, measures, metadata, cli_out, true);
    auto api_strict = writers::write_score(skeleton, measures, metadata, api_out,
                                           writers::WriteOptions{true}, {});
    REQUIRE_FALSE(cli_strict.ok());
    REQUIRE_FALSE(api_strict.ok());
    CHECK(cli_strict.error().code == common::ErrorCode::kWriteFailed);
    CHECK(cli_strict.error().code == api_strict.error().code);
    CHECK(cli_strict.error().message == api_strict.error().message);
    CHECK(cli_strict.error().message.find("文件有损") != std::string::npos);
    CHECK(cli_strict.error().message.find("empty_measure") != std::string::npos);
    CHECK_FALSE(fs::exists(cli_out));
    CHECK_FALSE(fs::exists(api_out));

}
