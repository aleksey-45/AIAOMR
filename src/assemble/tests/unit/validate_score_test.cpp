// assemble 模型校验（validate_score）：模型不变量归 assemble；GP5 可表示范围
// （string_count/tuning/fret_count/clef_transpose/tempo/repeat_*）只由 writers/gp5 校验。
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "catch_amalgamated.hpp"

namespace assemble = aiaomr::assemble;

namespace {

assemble::Beat quarter_note(int string, int fret) {
    assemble::Beat beat;
    beat.duration = assemble::DurationValue::kQuarter;
    beat.notes.push_back(assemble::Note{string, fret, assemble::NoteKind::kNormal, false, {}});
    return beat;
}

assemble::ScoreDocument valid_model_document() {
    assemble::ScoreDocument document;
    document.header.title = "Validate";
    document.header.string_count = 4;
    document.header.tuning = {28, 33, 38, 43};
    document.header.fret_count = 24;
    document.header.clef_transpose = -12;
    document.header.tempo = 120;
    assemble::Measure measure;
    measure.index = 1;
    measure.time_beats = 4;
    measure.time_beat_type = 4;
    measure.beats = {quarter_note(1, 0), quarter_note(1, 1), quarter_note(1, 2),
                     quarter_note(1, 3)};
    measure.slurs = {assemble::SlurSpan{0, 1, assemble::SlurKind::kHammerOn}};
    document.measures.push_back(std::move(measure));
    return document;
}

} // namespace

TEST_CASE("assemble validate: 模型合法但仅超 GP5 可表示范围时不报错", "[assemble][validate]") {
    assemble::ScoreDocument document = valid_model_document();
    document.header.string_count = 3;
    document.header.tuning = {40, 40, 200}; // 非严格递增 / MIDI 越界：只属 GP5 格式契约
    document.header.fret_count = 37;
    document.header.clef_transpose = 30;
    document.header.tempo = 500;
    document.measures[0].repeat_close = 1;
    document.measures[0].repeat_alternative = 300;

    const assemble::ScoreValidation validation = assemble::validate_score(document);
    CHECK(validation.errors.empty());
    CHECK(validation.warnings.empty());
    CHECK(validation.lossy_reasons.empty());
    CHECK(validation.incomplete_beats == 0);
}

TEST_CASE("assemble validate: 模型不变量错误由 validate_score 报出", "[assemble][validate]") {
    assemble::ScoreDocument document = valid_model_document();
    document.measures[0].index = 2;
    document.measures[0].time_beat_type = 3;
    document.measures[0].key_fifths = 8;

    const assemble::ScoreValidation validation = assemble::validate_score(document);
    REQUIRE(validation.errors.size() == 3);
    CHECK(validation.errors[0] == "measure 1: index 应为 1（实际 2），小节顺序不可信");
    CHECK(validation.errors[1] == "measure 1: time_beat_type 非法");
    CHECK(validation.errors[2] == "measure 1: key_fifths 越界");
}

TEST_CASE("assemble validate: slur 端点越界/倒序/零长度由 validate_score 报出",
          "[assemble][validate][slur]") {
    assemble::ScoreDocument document = valid_model_document();
    document.measures[0].slurs.push_back(assemble::SlurSpan{0, 4, assemble::SlurKind::kSlur});
    document.measures[0].slurs.push_back(assemble::SlurSpan{2, 1, assemble::SlurKind::kSlur});
    document.measures[0].slurs.push_back(assemble::SlurSpan{1, 1, assemble::SlurKind::kSlur});

    const assemble::ScoreValidation validation = assemble::validate_score(document);
    REQUIRE(validation.errors.size() == 3);
    CHECK(validation.errors[0] == "measure 1: slur 范围非法（from_beat=0, to_beat=4，beats=4）");
    CHECK(validation.errors[1] == "measure 1: slur 范围非法（from_beat=2, to_beat=1，beats=4）");
    CHECK(validation.errors[2] == "measure 1: slur 范围非法（from_beat=1, to_beat=1，beats=4）");
}
