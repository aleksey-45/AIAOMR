// writers T19D：多轨/非吉他投影的错误与 lossy 边界（E_WRITE 不落盘、key_unknown、strict）。
#include <algorithm>
#include <filesystem>
#include <optional>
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
using aiaomr::test_support::ScratchDir;

TEST_CASE("writers T19D: 写谱 key 未知 -> key_unknown lossy + 占位；strict 拒绝",
          "[writers][t19d][key][lossy]") {
    ScratchDir dir("writers_t19d_key_unknown");
    // bass 写谱/实调 Bb(-2)；vocal 写谱 key 未知(nullopt)，transpose 0。
    assemble::ScoreDocument unknown = simple_document(-2);
    unknown.tracks.push_back(
        make_staff_track("vocal", "Vocal", common::Instrument::kVocal, 0, std::nullopt,
                         {present_measure(1, std::nullopt, quarter_notes({60, 62, 64, 65}))}));
    assemble::ScoreDocument known = unknown;
    known.tracks[1].staves[0].key = assemble::KeySignature{-2, true};
    known.tracks[1].measures[0].staves[0].key = assemble::KeySignature{-2, true};

    const fs::path unknown_path = dir / "unknown_both.gp5";
    const fs::path known_path = dir / "known_both.gp5";
    const auto unknown_result =
        writers::write_gp5(unknown, unknown_path, selecting({"bass", "vocal"}));
    const auto known_result = writers::write_gp5(known, known_path, selecting({"bass", "vocal"}));
    REQUIRE(unknown_result.ok());
    REQUIRE(known_result.ok());
    CHECK_FALSE(known_result.value().lossy);
    CHECK(unknown_result.value().lossy);
    CHECK(has_lossy_code(unknown_result.value(), "key_unknown"));
    REQUIRE(unknown_result.value().lossy_reasons.size() == 1);
    CHECK(unknown_result.value().lossy_reasons.front().code == "key_unknown");
    REQUIRE(unknown_result.value().warnings.size() == 1);
    CHECK(unknown_result.value().warnings.front().find("实调 key 有 1 处未知") !=
          std::string::npos);
    // 未知 key 的 vocal 按 bass 的实调 Bb(-2) 占位：字节与显式写谱 Bb 等价。
    CHECK(read_bytes(unknown_path) == read_bytes(known_path));

    SECTION("仅有未知 key 的所选轨：实调按 C 大调占位") {
        assemble::ScoreDocument concert_unknown = simple_document(0);
        concert_unknown.tracks.push_back(
            make_staff_track("vocal", "Vocal", common::Instrument::kVocal, 0, std::nullopt,
                             {present_measure(1, std::nullopt, quarter_notes({60, 62, 64, 65}))}));
        assemble::ScoreDocument concert_known = simple_document(0);
        concert_known.tracks.push_back(make_staff_track(
            "vocal", "Vocal", common::Instrument::kVocal, 0, assemble::KeySignature{0, true},
            {present_measure(1, assemble::KeySignature{0, true},
                             quarter_notes({60, 62, 64, 65}))}));
        const fs::path c_unknown_path = dir / "key_unknown_c.gp5";
        const fs::path c_known_path = dir / "key_known_c.gp5";
        const auto c_unknown =
            writers::write_gp5(concert_unknown, c_unknown_path, selecting({"vocal"}));
        const auto c_known = writers::write_gp5(concert_known, c_known_path, selecting({"vocal"}));
        REQUIRE(c_unknown.ok());
        REQUIRE(c_known.ok());
        CHECK(c_unknown.value().lossy);
        CHECK(has_lossy_code(c_unknown.value(), "key_unknown"));
        CHECK_FALSE(c_known.value().lossy);
        CHECK(read_bytes(c_unknown_path) == read_bytes(c_known_path));
    }
    SECTION("strict：key_unknown 被拒绝且不落盘") {
        const fs::path strict_path = dir / "key_unknown_strict.gp5";
        writers::WriteOptions options = selecting({"bass", "vocal"});
        options.strict = true;
        const auto strict = writers::write_gp5(unknown, strict_path, options);
        REQUIRE_FALSE(strict.ok());
        CHECK(strict.error().code == common::ErrorCode::kWriteFailed);
        CHECK(strict.error().message.find("strict") != std::string::npos);
        CHECK(strict.error().message.find("key_unknown") != std::string::npos);
        CHECK_FALSE(fs::exists(strict_path));
    }
}

TEST_CASE("writers T19D: 不支持的写出显式 E_WRITE 且不落盘", "[writers][t19d][error]") {
    ScratchDir dir("writers_t19d_errors");
    SECTION("未知 TrackId") {
        const fs::path path = dir / "unknown_track.gp5";
        const auto result = writers::write_gp5(simple_document(), path, selecting({"nope"}));
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message == "write_tracks: 未知 track 'nope'");
        CHECK_FALSE(fs::exists(path));
    }
    SECTION("旧单轨文档不接受显式选择") {
        const fs::path path = dir / "legacy_selection.gp5";
        const auto result =
            writers::write_gp5(legacy_minimal_document(), path, selecting({"bass"}));
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find("旧单轨文档（tracks 为空）不支持选择写出轨") !=
              std::string::npos);
        CHECK_FALSE(fs::exists(path));
    }
    SECTION("双谱表谱号非 treble 上/bass 下 → E_WRITE（T25 只支持大谱表 0/12）") {
        assemble::ScoreDocument document = simple_document();
        assemble::Track piano;
        piano.header = make_header("piano", "Piano", common::Instrument::kPiano, 0, 0, {}, 24, 0,
                                   std::nullopt);
        for (int staff = 0; staff < 2; ++staff) {
            assemble::Staff entry;
            entry.index = staff;
            entry.clef = kBassClef;
            entry.key = assemble::KeySignature{0, true};
            piano.staves.push_back(entry);
        }
        assemble::TrackMeasure measure;
        measure.measure_index = 1;
        measure.present = true;
        for (int staff = 0; staff < 2; ++staff) {
            measure.staves.push_back(
                staff_measure(kBassClef, assemble::KeySignature{0, true}, {rest_beat(kWhole)}));
        }
        piano.measures.push_back(std::move(measure));
        document.tracks.push_back(std::move(piano));
        const fs::path path = dir / "multistaff.gp5";
        const auto result = writers::write_gp5(document, path, selecting({"piano"}));
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find(
                  "track 'piano': 双谱表轨仅支持上谱表 treble + 下谱表 bass") != std::string::npos);
        CHECK_FALSE(fs::exists(path));
        // 默认 target-only 不受非目标多谱表轨影响（Piano 占位仍只写 Bass）。
        const fs::path target_path = dir / "multistaff_target.gp5";
        const auto target = writers::write_gp5(document, target_path);
        REQUIRE(target.ok());
        CHECK(target.value().tracks == 1);
    }
    SECTION("写出轨数 >7 → E_WRITE；7 轨允许") {
        assemble::ScoreDocument document = simple_document();
        for (int index = 0; index < 7; ++index) {
            document.tracks.push_back(
                make_staff_track("v" + std::to_string(index), "V" + std::to_string(index),
                                 common::Instrument::kVocal, 0, assemble::KeySignature{0, true},
                                 {present_measure(1, assemble::KeySignature{0, true},
                                                  quarter_notes({60, 62, 64, 65}))}));
        }
        std::vector<common::TrackId> eight{"bass"};
        std::vector<common::TrackId> seven{"bass"};
        for (int index = 0; index < 7; ++index) {
            const std::string id = "v" + std::to_string(index);
            eight.push_back(id);
            if (index < 6) {
                seven.push_back(id);
            }
        }
        const fs::path too_many_path = dir / "too_many.gp5";
        const auto too_many = writers::write_gp5(document, too_many_path, selecting(eight));
        REQUIRE_FALSE(too_many.ok());
        CHECK(too_many.error().message.find("超过 GP5 多轨上限 7") != std::string::npos);
        CHECK_FALSE(fs::exists(too_many_path));
        const fs::path seven_path = dir / "seven.gp5";
        const auto seven_result = writers::write_gp5(document, seven_path, selecting(seven));
        REQUIRE(seven_result.ok());
        CHECK(seven_result.value().tracks == 7);
    }
    SECTION("一轨 3 个 staff → E_WRITE（GP5 仅单谱表或双谱表轨，不拆轨）") {
        assemble::ScoreDocument document = simple_document();
        assemble::Track organ;
        organ.header = make_header("organ", "Organ", common::Instrument::kOrgan, 0, 0, {}, 24, 0,
                                   std::nullopt);
        for (int staff = 0; staff < 3; ++staff) {
            assemble::Staff entry;
            entry.index = staff;
            entry.clef = kBassClef;
            entry.key = assemble::KeySignature{0, true};
            organ.staves.push_back(entry);
        }
        assemble::TrackMeasure measure;
        measure.measure_index = 1;
        measure.present = true;
        for (int staff = 0; staff < 3; ++staff) {
            measure.staves.push_back(
                staff_measure(kBassClef, assemble::KeySignature{0, true}, {rest_beat(kWhole)}));
        }
        organ.measures.push_back(std::move(measure));
        document.tracks.push_back(std::move(organ));
        const fs::path path = dir / "three_staff.gp5";
        const auto result = writers::write_gp5(document, path, selecting({"organ"}));
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message.find(
                  "track 'organ': 多谱表（3 staff）GP5 写出仅支持单谱表或双谱表轨") !=
              std::string::npos);
        CHECK_FALSE(fs::exists(path));
    }
    SECTION("跨轨实调 key 冲突 → E_WRITE（不挑一轨覆盖）") {
        assemble::ScoreDocument document = simple_document();
        // 写谱 C 的 Bb 小号(transpose -2) → 实调 Bb(-2) != bass 实调 C(0)。
        document.tracks.push_back(make_staff_track(
            "trumpet", "Trumpet", common::Instrument::kTrumpet, -2, assemble::KeySignature{0, true},
            {present_measure(1, assemble::KeySignature{0, true},
                             quarter_notes({64, 68, 71, 76}))}));
        const fs::path path = dir / "key_conflict.gp5";
        const auto result = writers::write_gp5(document, path, selecting({"bass", "trumpet"}));
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find("实调 key 冲突") != std::string::npos);
        CHECK(result.error().message.find("track 'bass'") != std::string::npos);
        CHECK(result.error().message.find("track 'trumpet'") != std::string::npos);
        CHECK(result.error().message.find("fifths=0") != std::string::npos);
        CHECK(result.error().message.find("fifths=-2") != std::string::npos);
        CHECK_FALSE(fs::exists(path));
        // 只选 trumpet 则无冲突（实调 Bb，写谱 C - 2）。
        const fs::path single_path = dir / "key_conflict_single.gp5";
        const auto single = writers::write_gp5(document, single_path, selecting({"trumpet"}));
        REQUIRE(single.ok());
        CHECK_FALSE(single.value().lossy);
    }
    SECTION("实调 fifths 超出 GP5 -7..7 → E_WRITE") {
        assemble::ScoreDocument document = simple_document();
        document.tracks.push_back(make_staff_track(
            "other", "Other", common::Instrument::kOther, 2, assemble::KeySignature{7, true},
            {present_measure(1, assemble::KeySignature{7, true},
                             quarter_notes({60, 62, 64, 65}, 7))}));
        const fs::path path = dir / "key_out_of_range.gp5";
        const auto result = writers::write_gp5(document, path, selecting({"bass", "other"}));
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find("track 'other': measure 1: 实调 fifths=9") !=
              std::string::npos);
        CHECK(result.error().message.find("超出 GP5 的 -7..7") != std::string::npos);
        CHECK_FALSE(fs::exists(path));
    }
}

TEST_CASE("writers T19D: staff-only 和弦/滑音/名称与 canonical 格式边界",
          "[writers][t19d][virtual][error]") {
    ScratchDir dir("writers_t19d_virtual_errors");
    SECTION("虚拟网格上无可用弦的和弦（{60,62,64} 同拍）→ E_WRITE") {
        assemble::ScoreDocument document = simple_document();
        document.tracks.push_back(make_staff_track(
            "vocal", "Vocal", common::Instrument::kVocal, 0, assemble::KeySignature{0, true},
            {present_measure(1, assemble::KeySignature{0, true},
                             {note_beat(kQuarter, {staff_note(60), staff_note(62), staff_note(64)}),
                              rest_beat(), rest_beat(), rest_beat()})}));
        const fs::path path = dir / "virtual_chord_unrepresentable.gp5";
        const auto result = writers::write_gp5(document, path, selecting({"vocal"}));
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find("虚拟 7 弦网格上无可用弦") != std::string::npos);
        CHECK(result.error().message.find("T05 未验证和弦映射") != std::string::npos);
        CHECK_FALSE(fs::exists(path));
    }
    SECTION("可表示的三音和弦（{48,52,55}）→ 写出成功") {
        assemble::ScoreDocument document = simple_document();
        document.tracks.push_back(make_staff_track(
            "vocal", "Vocal", common::Instrument::kVocal, 0, assemble::KeySignature{0, true},
            {present_measure(1, assemble::KeySignature{0, true},
                             {note_beat(kQuarter, {staff_note(48), staff_note(52), staff_note(55)}),
                              rest_beat(), rest_beat(), rest_beat()})}));
        const fs::path path = dir / "virtual_chord_ok.gp5";
        const auto result = writers::write_gp5(document, path, selecting({"vocal"}));
        REQUIRE(result.ok());
        CHECK(result.value().tracks == 1);
        CHECK_FALSE(result.value().lossy);
        CHECK(fs::exists(path));
    }
    SECTION("staff-only 滑音（虚拟网格无确定弦位映射）→ E_WRITE") {
        assemble::ScoreDocument document = simple_document();
        assemble::Note slide = staff_note(60);
        slide.slides = {assemble::SlideKind::kShiftSlideTo};
        document.tracks.push_back(make_staff_track(
            "vocal", "Vocal", common::Instrument::kVocal, 0, assemble::KeySignature{0, true},
            {present_measure(1, assemble::KeySignature{0, true},
                             {note_beat(kQuarter, {slide}), note_beat(kQuarter, {staff_note(60)}),
                              rest_beat(), rest_beat()})}));
        const fs::path path = dir / "virtual_slide.gp5";
        const auto result = writers::write_gp5(document, path, selecting({"vocal"}));
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find("staff-only 轨滑音在虚拟 7 弦网格上无确定弦位映射") !=
              std::string::npos);
        CHECK(result.error().message.find("T05") != std::string::npos);
        CHECK_FALSE(fs::exists(path));
    }
    SECTION("track name 超过 40 字节 → E_WRITE；40 字节允许") {
        assemble::ScoreDocument too_long = simple_document();
        too_long.tracks[0].header.name = std::string(41, 'x');
        const fs::path long_path = dir / "name_too_long.gp5";
        const auto long_result = writers::write_gp5(too_long, long_path);
        REQUIRE_FALSE(long_result.ok());
        CHECK(long_result.error().message == "track 'bass' 名称超过 GP5 的 40 字节上限");
        CHECK_FALSE(fs::exists(long_path));
        assemble::ScoreDocument fits = simple_document();
        fits.tracks[0].header.name = std::string(40, 'x');
        const fs::path fits_path = dir / "name_fits.gp5";
        REQUIRE(writers::write_gp5(fits, fits_path).ok());
    }
    SECTION("canonical TAB 轨 GP5 可表示范围（文案带 track 前缀）") {
        struct Case {
            const char* name;
            void (*mutate)(assemble::ScoreDocument&);
            const char* expected;
        };
        const std::vector<Case> cases = {
            {"string_count 8",
             [](assemble::ScoreDocument& document) {
                 document.tracks[0].header.string_count = 8;
                 document.tracks[0].header.tuning = {23, 28, 33, 38, 43, 48, 53, 58};
                 document.tracks[0].measures[0].staves[0].beats = {rest_beat(), rest_beat(),
                                                                   rest_beat(), rest_beat()};
             },
             "track 'bass': string_count 必须在 4..7（GP5 调弦只有 7 个槽位）"},
            {"tuning 不严格递增",
             [](assemble::ScoreDocument& document) {
                 document.tracks[0].header.tuning = {28, 33, 38, 38};
             },
             "track 'bass': tuning 必须严格递增（低音弦在前）"},
            {"fret_count 37",
             [](assemble::ScoreDocument& document) { document.tracks[0].header.fret_count = 37; },
             "track 'bass': fret_count 必须在 0..36"},
            {"clef_transpose 25",
             [](assemble::ScoreDocument& document) {
                 document.tracks[0].header.clef_transpose = 25;
             },
             "track 'bass': clef_transpose 必须在 -24..24"},
            {"program 128",
             [](assemble::ScoreDocument& document) { document.tracks[0].header.program = 128; },
             "track 'bass': program 必须在 0..127"},
        };
        for (const Case& item : cases) {
            assemble::ScoreDocument document = simple_document();
            item.mutate(document);
            const fs::path path = dir / (std::string("format_") + item.name + ".gp5");
            const auto result = writers::write_gp5(document, path);
            INFO(item.name);
            REQUIRE_FALSE(result.ok());
            CHECK(result.error().message == item.expected);
            CHECK_FALSE(fs::exists(path));
        }
    }
    SECTION("共享 tempo/repeat 边界与旧文案一致") {
        assemble::ScoreDocument tempo = simple_document();
        tempo.header.tempo = 0;
        const auto tempo_result = writers::write_gp5(tempo, dir / "tempo_zero.gp5");
        REQUIRE_FALSE(tempo_result.ok());
        CHECK(tempo_result.error().message == "tempo 必须在 30..320");
        assemble::ScoreDocument repeat = simple_document();
        repeat.measures[0].repeat_close = 1;
        const auto repeat_result = writers::write_gp5(repeat, dir / "repeat_one.gp5");
        REQUIRE_FALSE(repeat_result.ok());
        CHECK(repeat_result.error().message == "measure 1: repeat_close 必须是 -1 或 2..126");
    }
}
