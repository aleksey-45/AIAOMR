// writers 写层 validate：头部/小节/拍/音符规则与 warning/lossy 聚合顺序，全部经公开 write_gp5
// 路径。
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "catch_amalgamated.hpp"

namespace common = aiaomr::common;
namespace writers = aiaomr::writers;

namespace {

// 一个可严格写出的最小文档：1 小节 4/4、4 个四分音符。
writers::ScoreDocument valid_document() {
    writers::ScoreDocument document;
    document.header.title = "Validate";
    document.header.artist = "AIAOMR";
    document.header.string_count = 4;
    document.header.tuning = {28, 33, 38, 43};
    document.header.fret_count = 24;
    document.header.clef_transpose = -12;
    document.header.tempo = 120;
    writers::Measure measure;
    measure.index = 1;
    measure.time_beats = 4;
    measure.time_beat_type = 4;
    for (int beat = 0; beat < 4; ++beat) {
        writers::Beat note;
        note.duration = writers::DurationValue::kQuarter;
        note.notes.push_back(writers::Note{2, 3, writers::NoteKind::kNormal, false, {}});
        measure.beats.push_back(std::move(note));
    }
    document.measures.push_back(std::move(measure));
    return document;
}

writers::Beat quarter_note(int string, int fret,
                           writers::NoteKind kind = writers::NoteKind::kNormal) {
    writers::Beat beat;
    beat.duration = writers::DurationValue::kQuarter;
    beat.notes.push_back(writers::Note{string, fret, kind, false, {}});
    return beat;
}

writers::Beat quarter_rest() {
    writers::Beat beat;
    beat.duration = writers::DurationValue::kQuarter;
    beat.kind = writers::BeatKind::kRest;
    return beat;
}

std::filesystem::path probe_path(const std::string& name) {
    return std::filesystem::current_path() / ("writers_validate_" + name + ".gp5");
}

// 先清同名残留；失败路径断言不落盘，成功路径由调用方 remove_probe。
common::Result<writers::WriteResult> write_probe(const writers::ScoreDocument& document,
                                                 const std::string& name,
                                                 const writers::WriteOptions& options = {}) {
    const std::filesystem::path path = probe_path(name);
    std::error_code error;
    std::filesystem::remove(path, error);
    return writers::write_gp5(document, path, options);
}

void remove_probe(const std::string& name) {
    std::error_code error;
    std::filesystem::remove(probe_path(name), error);
}

using Mutate = void (*)(writers::ScoreDocument&);

struct ErrorCase {
    const char* name;
    Mutate mutate;
    std::string expected;
    bool prefix{false};
};

// 每个失败模式一个表项：同一合法文档只改目标字段，断言错误信息（或精确前缀）与顺序。
// name 同时用作临时 gp5 文件名（ASCII）与 INFO 标识。
template <std::size_t N> void expect_write_errors(const ErrorCase (&cases)[N]) {
    for (const ErrorCase& c : cases) {
        INFO(c.name);
        writers::ScoreDocument document = valid_document();
        c.mutate(document);
        const auto result = write_probe(document, c.name);
        REQUIRE_FALSE(result.ok());
        if (c.prefix) {
            CHECK(result.error().message.rfind(c.expected, 0) == 0);
        } else {
            CHECK(result.error().message == c.expected);
        }
    }
}

} // namespace

TEST_CASE("writers validate: 头部字段范围与调弦契约", "[writers][validate][header]") {
    const ErrorCase cases[] = {
        {"measures_empty", [](writers::ScoreDocument& d) { d.measures.clear(); }, "measures 为空"},
        {"string_count_low",
         [](writers::ScoreDocument& d) {
             d.header.string_count = 3;
             d.header.tuning = {28, 33, 38};
         },
         "string_count 必须在 4..7（GP5 调弦只有 7 个槽位）"},
        {"string_count_high",
         [](writers::ScoreDocument& d) {
             d.header.string_count = 8;
             d.header.tuning = {23, 28, 33, 38, 43, 48, 53, 58};
         },
         "string_count 必须在 4..7（GP5 调弦只有 7 个槽位）"},
        {"tuning_length", [](writers::ScoreDocument& d) { d.header.tuning = {28, 33, 38}; },
         "tuning 长度与 string_count 不一致"},
        {"tuning_order", [](writers::ScoreDocument& d) { d.header.tuning = {28, 33, 33, 43}; },
         "tuning 必须严格递增（低音弦在前）"},
        {"tuning_midi_low", [](writers::ScoreDocument& d) { d.header.tuning = {-1, 33, 38, 43}; },
         "tuning 的 MIDI 值必须在 0..127"},
        {"tuning_midi_high", [](writers::ScoreDocument& d) { d.header.tuning = {28, 33, 38, 128}; },
         "tuning 的 MIDI 值必须在 0..127"},
        {"fret_count_high", [](writers::ScoreDocument& d) { d.header.fret_count = 37; },
         "fret_count 必须在 0..36"},
        // fret_count=-1 时任何非负品位都越界，所以这里只断言头部错误已按序出现。
        {"fret_count_low", [](writers::ScoreDocument& d) { d.header.fret_count = -1; },
         "fret_count 必须在 0..36", true},
        {"clef_transpose_low", [](writers::ScoreDocument& d) { d.header.clef_transpose = -25; },
         "clef_transpose 必须在 -24..24"},
        {"clef_transpose_high", [](writers::ScoreDocument& d) { d.header.clef_transpose = 25; },
         "clef_transpose 必须在 -24..24"},
        {"tempo_low", [](writers::ScoreDocument& d) { d.header.tempo = 29; },
         "tempo 必须在 30..320"},
        {"tempo_high", [](writers::ScoreDocument& d) { d.header.tempo = 321; },
         "tempo 必须在 30..320"},
        {"header_error_order",
         [](writers::ScoreDocument& d) {
             d.header.string_count = 8;
             d.header.tuning = {28, 33, 33, 128};
             d.header.fret_count = 37;
             d.header.clef_transpose = 25;
             d.header.tempo = 321;
         },
         "string_count 必须在 4..7（GP5 调弦只有 7 个槽位）; tuning 长度与 string_count 不一致; "
         "tuning 必须严格递增（低音弦在前）; tuning 的 MIDI 值必须在 0..127; "
         "fret_count 必须在 0..36; clef_transpose 必须在 -24..24; tempo 必须在 30..320"},
        {"too_many_measures",
         [](writers::ScoreDocument& d) {
             d.measures.clear();
             d.measures.reserve(10001);
             for (int index = 1; index <= 10001; ++index) {
                 writers::Measure measure;
                 measure.index = index;
                 measure.time_beats = 4;
                 measure.time_beat_type = 4;
                 d.measures.push_back(std::move(measure));
             }
         },
         "measures 超过 10000，疑似装配错误"},
    };
    expect_write_errors(cases);
}

TEST_CASE("writers validate: 小节结构字段与错误顺序", "[writers][validate][measure]") {
    const ErrorCase cases[] = {
        {"time_beats_low", [](writers::ScoreDocument& d) { d.measures[0].time_beats = 0; },
         "measure 1: time_beats 越界"},
        {"time_beats_high", [](writers::ScoreDocument& d) { d.measures[0].time_beats = 33; },
         "measure 1: time_beats 越界"},
        {"time_beat_type", [](writers::ScoreDocument& d) { d.measures[0].time_beat_type = 3; },
         "measure 1: time_beat_type 非法"},
        {"key_fifths_low", [](writers::ScoreDocument& d) { d.measures[0].key_fifths = -8; },
         "measure 1: key_fifths 越界"},
        {"key_fifths_high", [](writers::ScoreDocument& d) { d.measures[0].key_fifths = 8; },
         "measure 1: key_fifths 越界"},
        {"repeat_close_1", [](writers::ScoreDocument& d) { d.measures[0].repeat_close = 1; },
         "measure 1: repeat_close 必须是 -1 或 2..126"},
        {"repeat_close_127", [](writers::ScoreDocument& d) { d.measures[0].repeat_close = 127; },
         "measure 1: repeat_close 必须是 -1 或 2..126"},
        {"repeat_alternative_low",
         [](writers::ScoreDocument& d) { d.measures[0].repeat_alternative = -1; },
         "measure 1: repeat_alternative 必须在 0..255"},
        {"repeat_alternative_high",
         [](writers::ScoreDocument& d) { d.measures[0].repeat_alternative = 256; },
         "measure 1: repeat_alternative 必须在 0..255"},
        {"measure_error_order",
         [](writers::ScoreDocument& d) {
             d.measures[0].index = 2;
             d.measures[0].time_beats = 0;
             d.measures[0].time_beat_type = 3;
             d.measures[0].key_fifths = 8;
             d.measures[0].repeat_close = 1;
             d.measures[0].repeat_alternative = 256;
         },
         "measure 1: index 应为 1（实际 2），小节顺序不可信; measure 1: time_beats 越界; "
         "measure 1: time_beat_type 非法; measure 1: key_fifths 越界; "
         "measure 1: repeat_close 必须是 -1 或 2..126; "
         "measure 1: repeat_alternative 必须在 0..255"},
    };
    expect_write_errors(cases);
}

TEST_CASE("writers validate: 拍与音符规则", "[writers][validate][beat]") {
    const ErrorCase cases[] = {
        {"bad_duration",
         [](writers::ScoreDocument& d) {
             d.measures[0].beats[0].duration = static_cast<writers::DurationValue>(3);
         },
         "measure 1 beat 1: 不认识的时值"},
        {"bad_duration_tie_chain",
         [](writers::ScoreDocument& d) {
             writers::Beat bad;
             bad.duration = static_cast<writers::DurationValue>(3);
             bad.notes.push_back(writers::Note{2, 3, writers::NoteKind::kNormal, false, {}});
             d.measures[0].beats[1] = std::move(bad);
             d.measures[0].beats[2] = quarter_note(2, 3, writers::NoteKind::kTie);
         },
         // tie 仍在非法时值之后接上 beat 1 的同弦同品音：错误里只有时值，不应有 tie 错误。
         "measure 1 beat 2: 不认识的时值"},
        {"rest_with_notes",
         [](writers::ScoreDocument& d) {
             d.measures[0].beats[0] = quarter_rest();
             d.measures[0].beats[0].notes.push_back(
                 writers::Note{2, 3, writers::NoteKind::kNormal, false, {}});
         },
         "measure 1 beat 1: rest beat 不应带音符"},
        {"empty_with_notes",
         [](writers::ScoreDocument& d) {
             writers::Beat beat;
             beat.duration = writers::DurationValue::kQuarter;
             beat.kind = writers::BeatKind::kEmpty;
             beat.notes.push_back(writers::Note{2, 3, writers::NoteKind::kNormal, false, {}});
             d.measures[0].beats[0] = std::move(beat);
         },
         "measure 1 beat 1: empty beat 不应带音符"},
        {"normal_no_notes", [](writers::ScoreDocument& d) { d.measures[0].beats[0].notes.clear(); },
         "measure 1 beat 1: normal beat 没有音符"},
        {"string_range_0",
         [](writers::ScoreDocument& d) { d.measures[0].beats[0] = quarter_note(0, 3); },
         "measure 1 beat 1: 弦号 0 越界"},
        {"string_range_5",
         [](writers::ScoreDocument& d) { d.measures[0].beats[0] = quarter_note(5, 3); },
         "measure 1 beat 1: 弦号 5 越界"},
        {"fret_range_low",
         [](writers::ScoreDocument& d) { d.measures[0].beats[0] = quarter_note(2, -1); },
         "measure 1 beat 1: 品位 -1 越界"},
        {"fret_range_high",
         [](writers::ScoreDocument& d) { d.measures[0].beats[0] = quarter_note(2, 25); },
         "measure 1 beat 1: 品位 25 越界"},
        {"duplicate_string",
         [](writers::ScoreDocument& d) {
             d.measures[0].beats[0].notes.push_back(
                 writers::Note{2, 4, writers::NoteKind::kNormal, false, {}});
         },
         "measure 1 beat 1: 同拍同弦重复（GP5 不允许）"},
        {"tie_attributes",
         [](writers::ScoreDocument& d) {
             writers::Beat tied;
             tied.duration = writers::DurationValue::kQuarter;
             tied.notes.push_back(writers::Note{
                 2, 3, writers::NoteKind::kTie, true, {writers::SlideKind::kShiftSlideTo}});
             d.measures[0].beats[0] = std::move(tied);
         },
         "measure 1 beat 1: tie 不能同时是 ghost; measure 1 beat 1: tie 不能带滑音; "
         "measure 1 beat 1: tie 找不到同弦前一个音"},
    };
    expect_write_errors(cases);
}

TEST_CASE("writers validate: warning 文案、incomplete_beats 与 lossy 聚合",
          "[writers][validate][lossy]") {
    SECTION("空小节/kEmpty/beat text 的 warning 与计数") {
        writers::ScoreDocument document = valid_document();
        document.measures.clear();
        writers::Measure empty_measure;
        empty_measure.index = 1;
        empty_measure.time_beats = 4;
        empty_measure.time_beat_type = 4;
        document.measures.push_back(empty_measure);

        writers::Measure mixed;
        mixed.index = 2;
        mixed.time_beats = 4;
        mixed.time_beat_type = 4;
        writers::Beat no_text;
        no_text.duration = writers::DurationValue::kQuarter;
        no_text.kind = writers::BeatKind::kEmpty;
        writers::Beat with_text = no_text;
        with_text.text = "UNREADABLE";
        writers::Beat texted = quarter_note(2, 3);
        texted.text = "let ring";
        mixed.beats = {no_text, with_text, texted, quarter_note(2, 3)};
        document.measures.push_back(std::move(mixed));

        const auto result = write_probe(document, "warnings");
        REQUIRE(result.ok());
        const writers::WriteResult& written = result.value();
        CHECK(written.incomplete_beats == 2);
        CHECK(written.lossy);
        const std::vector<std::string> expected_warnings = {
            "measure 1: 没有 beat（空小节）",
            "measure 2 beat 1: 空占位 beat 没有 text 标记",
            "measure 2 beat 2: 空占位 beat（UNREADABLE）",
            "measure 2 beat 3: beat text 标记（let ring）",
        };
        CHECK(written.warnings == expected_warnings);
        REQUIRE(written.lossy_reasons.size() == 2);
        CHECK(written.lossy_reasons[0].code == "empty_measure");
        CHECK(written.lossy_reasons[0].message ==
              "1 个小节没有 beat（空小节），文件可打开但需人工补");
        CHECK(written.lossy_reasons[1].code == "incomplete_beat");
        CHECK(written.lossy_reasons[1].message == "2 个 beat 未读出（kEmpty 占位），未猜音符/休止");
        remove_probe("warnings");
    }
    SECTION("五类 lossy 按固定顺序聚合（strict 拒绝，不落盘）") {
        writers::ScoreDocument document = valid_document();
        document.measures.clear();
        writers::Measure empty;
        empty.index = 1;
        empty.time_beats = 4;
        empty.time_beat_type = 4;
        document.measures.push_back(empty);

        writers::Measure gap;
        gap.index = 2;
        gap.time_beats = 4;
        gap.time_beat_type = 4;
        writers::Beat unknown;
        unknown.duration = writers::DurationValue::kQuarter;
        unknown.kind = writers::BeatKind::kEmpty;
        unknown.text = "?";
        gap.beats.push_back(unknown);
        document.measures.push_back(gap);

        writers::Measure overflow;
        overflow.index = 3;
        overflow.time_beats = 4;
        overflow.time_beat_type = 4;
        for (int beat = 0; beat < 5; ++beat) {
            overflow.beats.push_back(quarter_note(2, 3));
        }
        document.measures.push_back(overflow);

        const auto result = write_probe(document, "lossy_order", writers::WriteOptions{true});
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message ==
              "strict 写出被拒绝，文件有损: empty_measure: 1 个小节没有 beat（空小节），"
              "文件可打开但需人工补; incomplete_beat: 1 个 beat 未读出（kEmpty 占位），"
              "未猜音符/休止; duration_sum_mismatch: 2 个小节的时值合计与拍号不符; "
              "duration_gap: 1 个小节的 beat 合计少于拍号，末尾缺时值（未补猜）; "
              "duration_overflow: 1 个小节的 beat 合计超过拍号（未截断，优先查检测重复）");
        CHECK_FALSE(std::filesystem::exists(probe_path("lossy_order")));
    }
}
