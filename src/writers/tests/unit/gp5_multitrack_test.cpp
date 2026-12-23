// writers T19D：canonical track 容器的 GP5 多轨写出与非吉他（staff-only）投影（golden/正向）。
// golden 来自 PyGuitarPro 0.11 等价 song（dev oracle，见 build/tmp/t19d_verify/make_goldens.py）；
// 错误/不支持/lossy 边界在 gp5_multitrack_error_test.cpp。
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "catch_amalgamated.hpp"
#include "io.hpp"
#include "multitrack_fixtures.hpp"
#include "writers.hpp"

using namespace aiaomr::test_support::t19d;
using aiaomr::test_support::has_lossy_code;
using aiaomr::test_support::read_bytes;
using aiaomr::test_support::same_lossy_reasons;
using aiaomr::test_support::ScratchDir;

TEST_CASE("writers T19D: canonical target-only 与旧单轨 golden/诊断字节一致",
          "[writers][t19d][golden]") {
    ScratchDir dir("writers_t19d_parity");
    SECTION("最小两小节 golden c11f93c8…") {
        const assemble::ScoreDocument legacy = legacy_minimal_document();
        const assemble::ScoreDocument canonical = canonical_minimal_document();
        const fs::path legacy_path = dir / "minimal_legacy.gp5";
        const fs::path canonical_path = dir / "minimal_canonical.gp5";
        const auto legacy_result = writers::write_gp5(legacy, legacy_path);
        const auto canonical_result = writers::write_gp5(canonical, canonical_path);
        REQUIRE(legacy_result.ok());
        REQUIRE(canonical_result.ok());
        CHECK(canonical_result.value().tracks == 1);
        const std::vector<std::uint8_t> legacy_bytes = read_bytes(legacy_path);
        const std::vector<std::uint8_t> canonical_bytes = read_bytes(canonical_path);
        CHECK(canonical_bytes == legacy_bytes);
        CHECK(sha256(canonical_bytes) ==
              "c11f93c887c19a537f7719c46648c55d5545430eea0a38546c2662dde9c68153");
        CHECK(canonical_result.value().warnings == legacy_result.value().warnings);
        CHECK(same_lossy_reasons(canonical_result.value().lossy_reasons,
                                 legacy_result.value().lossy_reasons));
        CHECK(canonical_result.value().incomplete_beats == legacy_result.value().incomplete_beats);
    }
    SECTION("特性覆盖 golden a4f1acb8…") {
        const assemble::ScoreDocument legacy = legacy_features_document();
        const assemble::ScoreDocument canonical = canonical_features_document();
        const fs::path legacy_path = dir / "features_legacy.gp5";
        const fs::path canonical_path = dir / "features_canonical.gp5";
        const auto legacy_result = writers::write_gp5(legacy, legacy_path);
        const auto canonical_result = writers::write_gp5(canonical, canonical_path);
        REQUIRE(legacy_result.ok());
        REQUIRE(canonical_result.ok());
        const std::vector<std::uint8_t> canonical_bytes = read_bytes(canonical_path);
        CHECK(canonical_bytes == read_bytes(legacy_path));
        CHECK(sha256(canonical_bytes) ==
              "a4f1acb8134e2921f3dfe6c55939a7d03d577f3924d6f1a3d9ed48bf59b8df99");
        CHECK(canonical_result.value().warnings.empty());
        CHECK(canonical_result.value().lossy_reasons.empty());
        CHECK(legacy_result.value().warnings == canonical_result.value().warnings);
        CHECK(same_lossy_reasons(legacy_result.value().lossy_reasons,
                                 canonical_result.value().lossy_reasons));
    }
    SECTION("slur/pair-slide 投影与旧单轨等价") {
        for (const bool slide_pair : {false, true}) {
            const fs::path legacy_path =
                dir / (slide_pair ? "slur_slide_legacy.gp5" : "slur_legacy.gp5");
            const fs::path canonical_path =
                dir / (slide_pair ? "slur_slide_canonical.gp5" : "slur_canonical.gp5");
            REQUIRE(writers::write_gp5(legacy_slur_document(slide_pair, false), legacy_path).ok());
            REQUIRE(writers::write_gp5(canonical_slur_document(slide_pair, false), canonical_path)
                        .ok());
            CHECK(read_bytes(canonical_path) == read_bytes(legacy_path));
        }
        // pair-slide 起点不标 hammer 位：span [0,2) 与 [1,2) 字节相同（canonical 侧）。
        const fs::path covered = dir / "slur_covered.gp5";
        const fs::path shifted = dir / "slur_shifted.gp5";
        REQUIRE(writers::write_gp5(canonical_slur_document(true, false), covered).ok());
        REQUIRE(writers::write_gp5(canonical_slur_document(true, true), shifted).ok());
        CHECK(read_bytes(covered) == read_bytes(shifted));
    }
}

TEST_CASE("writers T19D: 3 轨多轨 golden（Bass + Vocal + Trumpet）与写轨选择",
          "[writers][t19d][multitrack][golden]") {
    ScratchDir dir("writers_t19d_multitrack3");
    const assemble::ScoreDocument document = multi_document();
    const std::vector<common::TrackId> all{"bass", "vocal", "trumpet"};
    const fs::path multi_path = dir / "multitrack.gp5";
    const auto result = writers::write_gp5(document, multi_path, selecting(all));
    REQUIRE(result.ok());
    CHECK(result.value().tracks == 3);
    CHECK(result.value().measures == 2);
    CHECK_FALSE(result.value().lossy);
    CHECK(result.value().warnings.empty());
    const std::vector<std::uint8_t> bytes = read_bytes(multi_path);
    CHECK(bytes.size() == 1962);
    CHECK(sha256(bytes) == "4c41574d3b04e313c8eefb39a643c9947724e8a2d4fc1947bffbd2a4dcd074cb");

    SECTION("默认空选择 = target-only；显式只列 target 字节相同") {
        const fs::path target_path = dir / "target_only.gp5";
        const fs::path explicit_target_path = dir / "target_explicit.gp5";
        const auto target = writers::write_gp5(document, target_path);
        REQUIRE(target.ok());
        CHECK(target.value().tracks == 1);
        CHECK_FALSE(target.value().lossy);
        const auto explicit_target =
            writers::write_gp5(document, explicit_target_path, selecting({"bass"}));
        REQUIRE(explicit_target.ok());
        CHECK(explicit_target.value().tracks == 1);
        CHECK(read_bytes(explicit_target_path) == read_bytes(target_path));
        CHECK(read_bytes(target_path) != bytes);
        CHECK(target.value().bytes < result.value().bytes);
    }
    SECTION("重复 id 去重保序") {
        const fs::path dup_path = dir / "duplicate_ids.gp5";
        const auto dup = writers::write_gp5(document, dup_path, selecting({"bass", "bass"}));
        REQUIRE(dup.ok());
        CHECK(dup.value().tracks == 1);
        const fs::path target_path = dir / "dedupe_target.gp5";
        REQUIRE(writers::write_gp5(document, target_path).ok());
        CHECK(read_bytes(dup_path) == read_bytes(target_path));
    }
    SECTION("显式顺序决定轨道顺序/通道（非目标可单独写）") {
        const fs::path vocal_first = dir / "vocal_first.gp5";
        const auto reordered =
            writers::write_gp5(document, vocal_first, selecting({"vocal", "bass"}));
        REQUIRE(reordered.ok());
        CHECK(reordered.value().tracks == 2);
        CHECK_FALSE(reordered.value().lossy);
        CHECK(read_bytes(vocal_first) != bytes);
        const fs::path vocal_only = dir / "vocal_only.gp5";
        const auto single = writers::write_gp5(document, vocal_only, selecting({"vocal"}));
        REQUIRE(single.ok());
        CHECK(single.value().tracks == 1);
        CHECK_FALSE(single.value().lossy);
    }
}

TEST_CASE("writers T19D: 7 轨上限 golden（通道对跳过打击乐通道 9，用 10..15）",
          "[writers][t19d][multitrack][golden][channel]") {
    ScratchDir dir("writers_t19d_multitrack7");
    const assemble::ScoreDocument document = multitrack7_document();
    std::vector<common::TrackId> all{"bass"};
    for (int index = 1; index <= 6; ++index) {
        all.push_back("v" + std::to_string(index));
    }
    const fs::path path = dir / "multitrack7.gp5";
    const auto result = writers::write_gp5(document, path, selecting(all));
    REQUIRE(result.ok());
    CHECK(result.value().tracks == 7);
    CHECK_FALSE(result.value().lossy);
    const std::vector<std::uint8_t> bytes = read_bytes(path);
    CHECK(bytes.size() == 2692);
    CHECK(sha256(bytes) == "456272eb829c25334fdae5a5bd380a34aa6638de6eb4d2222b3a9dbb5f909bf8");
}

TEST_CASE("writers T25: 双谱表 keys 轨（voice1=staff0/voice2=staff1）与 bass 双轨 golden",
          "[writers][t25][twostaff][golden]") {
    ScratchDir dir("writers_t25_twostaff");
    const assemble::ScoreDocument document = two_staff_document();
    const fs::path path = dir / "twostaff.gp5";
    const auto result = writers::write_gp5(document, path, selecting({"keys", "bass"}));
    if (!result.ok()) {
        UNSCOPED_INFO(result.error().message);
    }
    REQUIRE(result.ok());
    CHECK(result.value().tracks == 2);
    CHECK(result.value().measures == 2);
    CHECK_FALSE(result.value().lossy);
    CHECK(result.value().warnings.empty());
    const std::vector<std::uint8_t> bytes = read_bytes(path);
    CHECK(bytes.size() == 1732);
    CHECK(sha256(bytes) == "08c32b7fb7bda4bb8c37cc4648361b351831ef6160cc129fdfd11439d62b1585");

    // 双谱表 selection 的默认 target-only 仍只写 bass；显式 keys 单轨仍带两谱表/两 voice。
    const fs::path target_path = dir / "target_only.gp5";
    REQUIRE(writers::write_gp5(document, target_path).ok());
    CHECK(read_bytes(target_path) != bytes);
    const fs::path keys_only = dir / "keys_only.gp5";
    const auto keys_result = writers::write_gp5(document, keys_only, selecting({"keys"}));
    REQUIRE(keys_result.ok());
    CHECK(keys_result.value().tracks == 1);
}

TEST_CASE("writers T19D: 非目标 staff-only 单轨虚拟 7 弦网格覆盖 MIDI 0..127 golden",
          "[writers][t19d][virtual][golden]") {
    ScratchDir dir("writers_t19d_virtual128");
    const assemble::ScoreDocument document = virtual128_document();
    const fs::path path = dir / "virtual128.gp5";
    const auto result = writers::write_gp5(document, path, selecting({"vocal"}));
    REQUIRE(result.ok());
    CHECK(result.value().tracks == 1);
    CHECK(result.value().measures == 32);
    CHECK_FALSE(result.value().lossy);
    CHECK(result.value().warnings.empty());
    const std::vector<std::uint8_t> bytes = read_bytes(path);
    CHECK(bytes.size() == 3000);
    CHECK(sha256(bytes) == "825bbffdbba764713d713547713ae684944ede50cdcd5ea8bb949ac66e4bb097");

    // 默认 target-only 仍只写目标 bass（32 小节全休止），不写非目标轨。
    const fs::path target_path = dir / "virtual128_target.gp5";
    const auto target = writers::write_gp5(document, target_path);
    REQUIRE(target.ok());
    CHECK(target.value().tracks == 1);
    CHECK(read_bytes(target_path) != bytes);
}

TEST_CASE("writers T19D: 实调 key 投影（alto_sax -9：写谱 A→实调 C）与移调音高",
          "[writers][t19d][key][transpose]") {
    ScratchDir dir("writers_t19d_concert_key");
    // 写谱 A 大调(fifths=3) + transpose -9 → 实调 C(0)；写谱 MIDI 72 → 实音 63。
    assemble::ScoreDocument written = simple_document();
    written.tracks.push_back(make_staff_track(
        "alto", "Alto", common::Instrument::kAltoSax, -9, assemble::KeySignature{3, true},
        {present_measure(
            1, assemble::KeySignature{3, true},
            {note_beat(kQuarter, {staff_note(72, 3)}), rest_beat(), rest_beat(), rest_beat()})}));
    // 直接写实调 C + 实音 63（transpose 0）的等价轨：字节应与上面完全相同。
    assemble::ScoreDocument concert = simple_document();
    concert.tracks.push_back(make_staff_track(
        "alto", "Alto", common::Instrument::kAltoSax, 0, assemble::KeySignature{0, true},
        {present_measure(
            1, assemble::KeySignature{0, true},
            {note_beat(kQuarter, {staff_note(63, 0)}), rest_beat(), rest_beat(), rest_beat()})}));
    const fs::path written_path = dir / "alto_written.gp5";
    const fs::path concert_path = dir / "alto_concert.gp5";
    const auto written_result = writers::write_gp5(written, written_path, selecting({"alto"}));
    const auto concert_result = writers::write_gp5(concert, concert_path, selecting({"alto"}));
    REQUIRE(written_result.ok());
    REQUIRE(concert_result.ok());
    CHECK_FALSE(written_result.value().lossy);
    CHECK_FALSE(concert_result.value().lossy);
    CHECK(read_bytes(written_path) == read_bytes(concert_path));
}

TEST_CASE("writers T19D: 缺席小节写 0-beat 占位（不补休止、不计 lossy）；无 key 证据计未知",
          "[writers][t19d][absent][key]") {
    ScratchDir dir("writers_t19d_absent");
    assemble::ScoreDocument absent = simple_document();
    assemble::Measure second = shared_measure(2);
    absent.measures.push_back(second);
    assemble::Track& bass = absent.tracks[0];
    bass.measures.push_back(
        present_measure(2, assemble::KeySignature{0, true}, {rest_beat(kWhole)}));
    assemble::Track vocal = make_staff_track(
        "vocal", "Vocal", common::Instrument::kVocal, 0, assemble::KeySignature{0, true},
        {present_measure(1, assemble::KeySignature{0, true}, quarter_notes({60, 62, 64, 65})),
         absent_measure(2)});
    absent.tracks.push_back(std::move(vocal));
    // 参考文档：vocal 第 2 小节 present 但 0 beat（assemble lossy empty_measure），字节应相同。
    assemble::ScoreDocument empty = absent;
    empty.tracks[1].measures[1] = present_measure(2, assemble::KeySignature{0, true}, {});

    const fs::path absent_path = dir / "absent.gp5";
    const fs::path empty_path = dir / "empty.gp5";
    const auto absent_result =
        writers::write_gp5(absent, absent_path, selecting({"bass", "vocal"}));
    const auto empty_result = writers::write_gp5(empty, empty_path, selecting({"bass", "vocal"}));
    REQUIRE(absent_result.ok());
    REQUIRE(empty_result.ok());
    CHECK(absent_result.value().tracks == 2);
    CHECK_FALSE(absent_result.value().lossy);
    CHECK(absent_result.value().warnings.empty());
    CHECK(empty_result.value().lossy);
    CHECK(has_lossy_code(empty_result.value(), "empty_measure"));
    CHECK(read_bytes(absent_path) == read_bytes(empty_path));

    // 只选 vocal：第 2 小节缺席 = 没有 key 证据 → 沿用上一小节 + key_unknown。
    const fs::path vocal_only_path = dir / "vocal_only.gp5";
    const auto vocal_only = writers::write_gp5(absent, vocal_only_path, selecting({"vocal"}));
    REQUIRE(vocal_only.ok());
    CHECK(vocal_only.value().lossy);
    CHECK(has_lossy_code(vocal_only.value(), "key_unknown"));
}
