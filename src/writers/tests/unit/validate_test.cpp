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

// 替换第 1 小节第 1 拍；其余 3 拍合法四分音符，保证时值合计仍是 4/4、不混入时长 lossy。
writers::ScoreDocument with_first_beat(writers::Beat beat) {
    writers::ScoreDocument document = valid_document();
    document.measures[0].beats[0] = std::move(beat);
    return document;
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

} // namespace

TEST_CASE("writers validate: 头部字段范围与调弦契约", "[writers][validate][header]") {
    SECTION("measures 为空") {
        writers::ScoreDocument document = valid_document();
        document.measures.clear();
        const auto result = write_probe(document, "empty_measures");
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message == "measures 为空");
    }
    SECTION("弦数低于 4") {
        writers::ScoreDocument document = valid_document();
        document.header.string_count = 3;
        document.header.tuning = {28, 33, 38};
        const auto result = write_probe(document, "string_count_low");
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message == "string_count 必须在 4..7（GP5 调弦只有 7 个槽位）");
    }
    SECTION("弦数高于 7") {
        writers::ScoreDocument document = valid_document();
        document.header.string_count = 8;
        document.header.tuning = {23, 28, 33, 38, 43, 48, 53, 58};
        const auto result = write_probe(document, "string_count_high");
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message == "string_count 必须在 4..7（GP5 调弦只有 7 个槽位）");
    }
    SECTION("tuning 长度与 string_count 不一致") {
        writers::ScoreDocument document = valid_document();
        document.header.tuning = {28, 33, 38};
        const auto result = write_probe(document, "tuning_length");
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message == "tuning 长度与 string_count 不一致");
    }
    SECTION("tuning 非严格递增") {
        writers::ScoreDocument document = valid_document();
        document.header.tuning = {28, 33, 33, 43};
        const auto result = write_probe(document, "tuning_order");
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message == "tuning 必须严格递增（低音弦在前）");
    }
    SECTION("tuning 的 MIDI 越界（低/高）") {
        writers::ScoreDocument low = valid_document();
        low.header.tuning = {-1, 33, 38, 43};
        const auto low_result = write_probe(low, "tuning_low");
        REQUIRE_FALSE(low_result.ok());
        CHECK(low_result.error().message == "tuning 的 MIDI 值必须在 0..127");

        writers::ScoreDocument high = valid_document();
        high.header.tuning = {28, 33, 38, 128};
        const auto high_result = write_probe(high, "tuning_high");
        REQUIRE_FALSE(high_result.ok());
        CHECK(high_result.error().message == "tuning 的 MIDI 值必须在 0..127");
    }
    SECTION("fret_count 越界") {
        writers::ScoreDocument high = valid_document();
        high.header.fret_count = 37;
        const auto high_result = write_probe(high, "fret_count_high");
        REQUIRE_FALSE(high_result.ok());
        CHECK(high_result.error().message == "fret_count 必须在 0..36");

        // fret_count=-1 时任何非负品位都越界，所以这里只断言头部错误已按序出现。
        writers::ScoreDocument low = valid_document();
        low.header.fret_count = -1;
        const auto low_result = write_probe(low, "fret_count_low");
        REQUIRE_FALSE(low_result.ok());
        CHECK(low_result.error().message.find("fret_count 必须在 0..36") == 0);
    }
    SECTION("clef_transpose 越界（低/高）") {
        const int values[] = {-25, 25};
        for (const int transpose : values) {
            writers::ScoreDocument document = valid_document();
            document.header.clef_transpose = transpose;
            const auto result = write_probe(document, "clef_transpose");
            REQUIRE_FALSE(result.ok());
            CHECK(result.error().message == "clef_transpose 必须在 -24..24");
        }
    }
    SECTION("tempo 越界（低/高）") {
        const int values[] = {29, 321};
        for (const int tempo : values) {
            writers::ScoreDocument document = valid_document();
            document.header.tempo = tempo;
            const auto result = write_probe(document, "tempo");
            REQUIRE_FALSE(result.ok());
            CHECK(result.error().message == "tempo 必须在 30..320");
        }
    }
    SECTION("头部多字段错误按固定顺序报告") {
        writers::ScoreDocument document = valid_document();
        document.header.string_count = 8;
        document.header.tuning = {28, 33, 33, 128};
        document.header.fret_count = 37;
        document.header.clef_transpose = 25;
        document.header.tempo = 321;
        const auto result = write_probe(document, "header_error_order");
        REQUIRE_FALSE(result.ok());
        CHECK(
            result.error().message ==
            "string_count 必须在 4..7（GP5 调弦只有 7 个槽位）; tuning 长度与 string_count 不一致; "
            "tuning 必须严格递增（低音弦在前）; tuning 的 MIDI 值必须在 0..127; "
            "fret_count 必须在 0..36; clef_transpose 必须在 -24..24; tempo 必须在 30..320");
    }
    SECTION("measures 超过 10000") {
        writers::ScoreDocument document = valid_document();
        document.measures.clear();
        document.measures.reserve(10001);
        for (int index = 1; index <= 10001; ++index) {
            writers::Measure measure;
            measure.index = index;
            measure.time_beats = 4;
            measure.time_beat_type = 4;
            document.measures.push_back(std::move(measure));
        }
        const auto result = write_probe(document, "too_many_measures");
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message == "measures 超过 10000，疑似装配错误");
    }
}

TEST_CASE("writers validate: 小节结构字段与错误顺序", "[writers][validate][measure]") {
    SECTION("time_beats 越界（低/高）") {
        writers::ScoreDocument low = valid_document();
        low.measures[0].time_beats = 0;
        const auto low_result = write_probe(low, "time_beats_low");
        REQUIRE_FALSE(low_result.ok());
        CHECK(low_result.error().message == "measure 1: time_beats 越界");

        writers::ScoreDocument high = valid_document();
        high.measures[0].time_beats = 33;
        const auto high_result = write_probe(high, "time_beats_high");
        REQUIRE_FALSE(high_result.ok());
        CHECK(high_result.error().message == "measure 1: time_beats 越界");
    }
    SECTION("time_beat_type 非法") {
        writers::ScoreDocument document = valid_document();
        document.measures[0].time_beat_type = 3;
        const auto result = write_probe(document, "time_beat_type");
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message == "measure 1: time_beat_type 非法");
    }
    SECTION("key_fifths 越界（低/高）") {
        const int values[] = {-8, 8};
        for (const int fifths : values) {
            writers::ScoreDocument document = valid_document();
            document.measures[0].key_fifths = fifths;
            const auto result = write_probe(document, "key_fifths");
            REQUIRE_FALSE(result.ok());
            CHECK(result.error().message == "measure 1: key_fifths 越界");
        }
    }
    SECTION("repeat_close 只能 -1 或 2..126") {
        const int values[] = {1, 127};
        for (const int close : values) {
            writers::ScoreDocument document = valid_document();
            document.measures[0].repeat_close = close;
            const auto result = write_probe(document, "repeat_close");
            REQUIRE_FALSE(result.ok());
            CHECK(result.error().message == "measure 1: repeat_close 必须是 -1 或 2..126");
        }
    }
    SECTION("repeat_alternative 越界（低/高）") {
        const int values[] = {-1, 256};
        for (const int alternative : values) {
            writers::ScoreDocument document = valid_document();
            document.measures[0].repeat_alternative = alternative;
            const auto result = write_probe(document, "repeat_alternative");
            REQUIRE_FALSE(result.ok());
            CHECK(result.error().message == "measure 1: repeat_alternative 必须在 0..255");
        }
    }
    SECTION("小节多字段错误按固定顺序报告") {
        writers::ScoreDocument document = valid_document();
        document.measures[0].index = 2;
        document.measures[0].time_beats = 0;
        document.measures[0].time_beat_type = 3;
        document.measures[0].key_fifths = 8;
        document.measures[0].repeat_close = 1;
        document.measures[0].repeat_alternative = 256;
        const auto result = write_probe(document, "measure_error_order");
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message ==
              "measure 1: index 应为 1（实际 2），小节顺序不可信; measure 1: time_beats 越界; "
              "measure 1: time_beat_type 非法; measure 1: key_fifths 越界; "
              "measure 1: repeat_close 必须是 -1 或 2..126; "
              "measure 1: repeat_alternative 必须在 0..255");
    }
}

TEST_CASE("writers validate: 拍与音符规则", "[writers][validate][beat]") {
    SECTION("不认识的时值") {
        writers::Beat beat = quarter_note(2, 3);
        beat.duration = static_cast<writers::DurationValue>(3); // 3 不是 GP5 时值码
        const auto result = write_probe(with_first_beat(std::move(beat)), "bad_duration");
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message == "measure 1 beat 1: 不认识的时值");
    }
    SECTION("非法时值不切断 tie 链：normal -> 非法时值 -> tie 只报时值错") {
        writers::ScoreDocument document = valid_document();
        writers::Beat bad;
        bad.duration = static_cast<writers::DurationValue>(3);
        bad.notes.push_back(writers::Note{2, 3, writers::NoteKind::kNormal, false, {}});
        document.measures[0].beats[1] = std::move(bad);
        document.measures[0].beats[2] = quarter_note(2, 3, writers::NoteKind::kTie);
        const auto result = write_probe(document, "bad_duration_tie_chain");
        REQUIRE_FALSE(result.ok());
        // tie 仍在非法时值之后接上 beat 1 的同弦同品音：错误里只有时值，不应有 tie 错误。
        CHECK(result.error().message == "measure 1 beat 2: 不认识的时值");
    }
    SECTION("rest beat 不应带音符") {
        writers::Beat beat = quarter_rest();
        beat.notes.push_back(writers::Note{2, 3, writers::NoteKind::kNormal, false, {}});
        const auto result = write_probe(with_first_beat(std::move(beat)), "rest_with_notes");
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message == "measure 1 beat 1: rest beat 不应带音符");
    }
    SECTION("empty beat 不应带音符") {
        writers::Beat beat;
        beat.duration = writers::DurationValue::kQuarter;
        beat.kind = writers::BeatKind::kEmpty;
        beat.notes.push_back(writers::Note{2, 3, writers::NoteKind::kNormal, false, {}});
        const auto result = write_probe(with_first_beat(std::move(beat)), "empty_with_notes");
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message == "measure 1 beat 1: empty beat 不应带音符");
    }
    SECTION("normal beat 没有音符") {
        writers::Beat beat;
        beat.duration = writers::DurationValue::kQuarter;
        const auto result = write_probe(with_first_beat(std::move(beat)), "normal_no_notes");
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message == "measure 1 beat 1: normal beat 没有音符");
    }
    SECTION("弦号越界（0 与 5）") {
        const int values[] = {0, 5};
        for (const int string : values) {
            const auto result =
                write_probe(with_first_beat(quarter_note(string, 3)), "string_range");
            REQUIRE_FALSE(result.ok());
            CHECK(result.error().message ==
                  "measure 1 beat 1: 弦号 " + std::to_string(string) + " 越界");
        }
    }
    SECTION("品位越界（-1 与 25）") {
        const int values[] = {-1, 25};
        for (const int fret : values) {
            const auto result = write_probe(with_first_beat(quarter_note(2, fret)), "fret_range");
            REQUIRE_FALSE(result.ok());
            CHECK(result.error().message ==
                  "measure 1 beat 1: 品位 " + std::to_string(fret) + " 越界");
        }
    }
    SECTION("同拍同弦重复") {
        writers::Beat beat = quarter_note(2, 3);
        beat.notes.push_back(writers::Note{2, 4, writers::NoteKind::kNormal, false, {}});
        const auto result = write_probe(with_first_beat(std::move(beat)), "duplicate_string");
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message == "measure 1 beat 1: 同拍同弦重复（GP5 不允许）");
    }
    SECTION("tie 不能是 ghost / 带滑音；找不到前音的错误顺序") {
        writers::Beat tied;
        tied.duration = writers::DurationValue::kQuarter;
        tied.notes.push_back(writers::Note{
            2, 3, writers::NoteKind::kTie, true, {writers::SlideKind::kShiftSlideTo}});
        const auto result = write_probe(with_first_beat(std::move(tied)), "tie_attributes");
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message ==
              "measure 1 beat 1: tie 不能同时是 ghost; measure 1 beat 1: tie 不能带滑音; "
              "measure 1 beat 1: tie 找不到同弦前一个音");
    }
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
