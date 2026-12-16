// A5：直接 writers::write_score 与 CLI write_score 的 strict 拒绝/合并 lossy 同源一致。
// CLI 只映射选项；装配 lossy/warning 与写层校验顺序由 writers 统一决定。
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
#include "pipeline/write_stage.hpp"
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
    const fs::path dir = fs::current_path() / ("cli_a5_write_score_" + name);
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
    const fs::path dir = scratch_dir("both_sides");
    const skeleton::SkeletonResult skeleton = navigation_skeleton();
    const measure::MeasureResult measures = make_measures({1, 2});
    const writers::WriterMetadata metadata = make_metadata("stub");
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
    check_reasons_equal(cli_written.lossy_reasons, api_written.lossy_reasons);
    CHECK(cli_written.warnings == api_written.warnings);
    CHECK(cli_written.bytes == api_written.bytes);
    CHECK(cli_written.measures == api_written.measures);
    CHECK(cli_written.incomplete_beats == api_written.incomplete_beats);
    CHECK(read_bytes(cli_out) == read_bytes(api_out));
    // 装配 lossy 必须排在写层 lossy 之前（与改前 CLI 合并顺序一致）。
    REQUIRE(cli_written.lossy_reasons.size() >= 2);
    CHECK(cli_written.lossy_reasons.front().code == "navigation_dropped");
    CHECK(has_code(cli_written.lossy_reasons, "empty_measure"));
    CHECK(common::write_json_string(writers::to_json(cli_staged.value().layout.document), true) ==
          common::write_json_string(writers::to_json(direct.value().layout.document), true));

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
    CHECK(cli_strict.error().message.find("装配有损") != std::string::npos);
    CHECK(cli_strict.error().message.find("navigation_dropped") != std::string::npos);
    CHECK_FALSE(fs::exists(cli_out));
    CHECK_FALSE(fs::exists(api_out));

    std::error_code error;
    fs::remove_all(dir, error);
}

TEST_CASE("A5: CLI 与直接 API 的写层 lossy/strict 一致（abstain 空小节）",
          "[cli][write_stage][a5][strict]") {
    const fs::path dir = scratch_dir("write_layer");
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1)};
    measure::MeasureResult measures = make_measures({1});
    // TAB 弃权 → 不猜拍/休止；装配无 lossy，写层按空小节记 lossy。
    measures.cells[0].measure->abstain = measure::Abstain{"unreadable"};
    const writers::WriterMetadata metadata = make_metadata("stub");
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
    check_reasons_equal(cli_written.lossy_reasons, api_written.lossy_reasons);
    CHECK(cli_written.warnings == api_written.warnings);
    CHECK(cli_written.bytes == api_written.bytes);
    CHECK(read_bytes(cli_out) == read_bytes(api_out));
    CHECK(has_code(cli_written.lossy_reasons, "empty_measure"));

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

    std::error_code error;
    fs::remove_all(dir, error);
}
