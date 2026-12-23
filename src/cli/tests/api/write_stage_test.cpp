// CLI write 阶段（产品路径）端到端：stub measure -> assemble_layout -> native GP5。
// 同时覆盖 strict 失败非 0、write.done 暴露 lossy、顺序/有损原因。
#include <filesystem>
#include <string>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "catch_amalgamated.hpp"
#include "cli.hpp"
#include "io.hpp"
#include "writers.hpp"
#include "core/events.hpp"
#include "core/options.hpp"
#include "pipeline/write_stage.hpp"

namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace assemble = aiaomr::assemble;
namespace writers = aiaomr::writers;
namespace common = aiaomr::common;
namespace fs = std::filesystem;

using aiaomr::cli::WriteTrackSelection;
using aiaomr::cli::WriteTracksMode;
using aiaomr::test_support::complete_document;
using aiaomr::test_support::has_lossy_code;
using aiaomr::test_support::make_crop;
using aiaomr::test_support::make_measures;
using aiaomr::test_support::make_metadata;
using aiaomr::test_support::make_skeleton;
using aiaomr::test_support::read_bytes;
using aiaomr::test_support::ScratchDir;
using aiaomr::test_support::StreamCapture;
using aiaomr::test_support::write_score_document;

namespace {

assemble::ScoreDocument lossy_document() {
    // 空小节 + 时值不足：非严格可写，严格必须失败。
    assemble::ScoreDocument document = complete_document();
    document.measures.front().beats.clear();
    return document;
}

} // namespace

TEST_CASE("cli write stage: stub measure -> assemble -> 真实 gp5", "[cli][write_stage]") {
    ScratchDir dir("cli_write_stage_tmp");
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1), make_crop(2)};
    const measure::MeasureResult measures = make_measures({1, 2});
    const fs::path out = dir / "stub.gp5";

    const auto staged =
        aiaomr::cli::write_score(skeleton, measures, make_metadata("stub"), out, false);
    REQUIRE(staged.ok());
    const writers::WriteResult& written = staged.value().write;
    CHECK(written.measures == 2);
    CHECK(written.bytes > 0);
    REQUIRE(fs::exists(out));
    const std::vector<std::uint8_t> bytes = read_bytes(out);
    REQUIRE(bytes.size() == written.bytes);
    REQUIRE(bytes.size() > 32);
    CHECK(bytes[0] == 0x18);
    CHECK(std::string(bytes.begin() + 1, bytes.begin() + 25) == "FICHIER GUITAR PRO v5.10");

    // 没有真实节奏数据时 beats 留空，写层必须标 empty_measure（不猜休止）。
    CHECK(written.lossy);
    CHECK(has_lossy_code(written.lossy_reasons, "empty_measure"));
}

TEST_CASE("cli write: 非严格写有损文档 exit 0 且 write.done 暴露 lossy",
          "[cli][write_command][lossy]") {
    ScratchDir dir("cli_write_stage_lossy_tmp");
    const fs::path score_doc = dir / "score_doc.json";
    const fs::path out = dir / "lossy.gp5";
    REQUIRE(write_score_document(score_doc, lossy_document()));
    StreamCapture capture;
    const int exit_code = aiaomr::cli::write_command(score_doc.string(), out, {}, 1, true, false);
    CHECK(exit_code == 0);
    CHECK(fs::exists(out));
    const std::string stdout_text = capture.out.str();
    CHECK(stdout_text.find("\"lossy\":true") != std::string::npos);
    CHECK(stdout_text.find("\"lossy_reasons\"") != std::string::npos);
    CHECK(stdout_text.find("empty_measure") != std::string::npos);
}

TEST_CASE("cli write: strict 有损文档 exit 非 0 且不落盘", "[cli][write_command][strict]") {
    ScratchDir dir("cli_write_stage_strict_doc_tmp");
    const fs::path score_doc = dir / "score_doc.json";
    const fs::path out = dir / "strict.gp5";
    REQUIRE(write_score_document(score_doc, lossy_document()));
    const int exit_code = aiaomr::cli::write_command(score_doc.string(), out, {}, 1, false, true);
    CHECK(exit_code == aiaomr::cli::kExitCodeWriteOrTool);
    CHECK_FALSE(fs::exists(out));
}

TEST_CASE("T19B: --write-tracks 选择映射（target/all/ids/未知 id/空列表）",
          "[cli][write_stage][tracks]") {
    assemble::ScoreDocument document;
    for (const char* id : {"bass", "vocal", "keys"}) {
        assemble::Track track;
        track.header.id = id;
        document.tracks.push_back(std::move(track));
    }
    {
        const WriteTrackSelection selection; // 默认 target
        const auto selected = aiaomr::cli::resolve_write_tracks(selection, document);
        REQUIRE(selected.ok());
        CHECK(selected.value().empty());
    }
    {
        WriteTrackSelection selection;
        selection.mode = WriteTracksMode::kAll;
        const auto selected = aiaomr::cli::resolve_write_tracks(selection, document);
        REQUIRE(selected.ok());
        CHECK(selected.value() == std::vector<common::TrackId>{"bass", "vocal", "keys"});
    }
    {
        WriteTrackSelection selection;
        selection.mode = WriteTracksMode::kIds;
        selection.track_ids = {"vocal", "bass"};
        const auto selected = aiaomr::cli::resolve_write_tracks(selection, document);
        REQUIRE(selected.ok());
        CHECK(selected.value() == std::vector<common::TrackId>{"vocal", "bass"});
    }
    {
        WriteTrackSelection selection;
        selection.mode = WriteTracksMode::kIds;
        selection.track_ids = {"missing"};
        const auto selected = aiaomr::cli::resolve_write_tracks(selection, document);
        REQUIRE_FALSE(selected.ok());
        CHECK(selected.error().code == common::ErrorCode::kWriteFailed);
        CHECK(selected.error().message.find("missing") != std::string::npos);
        CHECK(selected.error().message.find("available: bass,vocal,keys") != std::string::npos);
    }
    {
        WriteTrackSelection selection;
        selection.mode = WriteTracksMode::kIds;
        const auto selected = aiaomr::cli::resolve_write_tracks(selection, document);
        REQUIRE_FALSE(selected.ok());
        CHECK(selected.error().code == common::ErrorCode::kWriteFailed);
    }
}

TEST_CASE("T19B: CLI write_score all/ids 走多轨选择写出；未知 id 拒绝不落盘",
          "[cli][write_stage][tracks]") {
    ScratchDir dir("cli_t19b_write_tracks");
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1), make_crop(2)};
    const measure::MeasureResult measures = make_measures({1, 2});
    const assemble::WriterMetadata metadata = make_metadata("stub");

    WriteTrackSelection all;
    all.mode = WriteTracksMode::kAll;
    const fs::path all_out = dir / "all.gp5";
    auto staged =
        aiaomr::cli::write_score(skeleton, measures, metadata, all_out, false, {}, {}, all);
    REQUIRE(staged.ok());
    CHECK(staged.value().write.tracks == 1);
    CHECK(fs::exists(all_out));
    REQUIRE(staged.value().layout.document.tracks.size() == 1);
    const std::string track_id = staged.value().layout.document.tracks.front().header.id;
    CHECK(track_id == "bass");

    WriteTrackSelection ids;
    ids.mode = WriteTracksMode::kIds;
    ids.track_ids = {track_id};
    const fs::path ids_out = dir / "ids.gp5";
    const auto ids_staged =
        aiaomr::cli::write_score(skeleton, measures, metadata, ids_out, false, {}, {}, ids);
    REQUIRE(ids_staged.ok());
    CHECK(ids_staged.value().write.tracks == 1);
    CHECK(fs::exists(ids_out));

    WriteTrackSelection unknown;
    unknown.mode = WriteTracksMode::kIds;
    unknown.track_ids = {"missing"};
    const fs::path unknown_out = dir / "unknown.gp5";
    const auto rejected =
        aiaomr::cli::write_score(skeleton, measures, metadata, unknown_out, false, {}, {}, unknown);
    REQUIRE_FALSE(rejected.ok());
    CHECK(rejected.error().code == common::ErrorCode::kWriteFailed);
    CHECK(rejected.error().message.find("unknown track id 'missing'") != std::string::npos);
    CHECK_FALSE(fs::exists(unknown_out));
}
