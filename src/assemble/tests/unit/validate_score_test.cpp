// assemble 模型校验（validate_score）：模型不变量归 assemble；目标格式可表示范围
// （string_count/tuning/fret_count/clef_transpose/tempo/repeat_*）只由 writers 层校验。
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "catch_amalgamated.hpp"
#include "writers.hpp"

namespace assemble = aiaomr::assemble;

using aiaomr::test_support::complete_document;
using aiaomr::test_support::sync_target_projection;

namespace {

// canonical 目标 bass 文档：4 个四分音符填满 4/4，第 1 小节带一条 hammer-on。
assemble::ScoreDocument valid_model_document() {
    assemble::ScoreDocument document = complete_document("Validate");
    const assemble::SlurSpan hammer_on{0, 1, assemble::SlurKind::kHammerOn};
    document.measures[0].slurs = {hammer_on};
    document.tracks[0].measures[0].staves[0].slurs = {hammer_on};
    return document;
}

} // namespace

TEST_CASE("assemble validate: 模型合法但仅超目标格式可表示范围时不报错", "[assemble][validate]") {
    assemble::ScoreDocument document = valid_model_document();
    assemble::TrackHeader& header = document.tracks[0].header;
    header.string_count = 3;
    header.tuning = {28, 200, 40}; // 非严格递增 / MIDI 越界：只属 writer 格式契约
    header.fret_count = 37;
    header.clef_transpose = 30;
    sync_target_projection(document);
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
    SECTION("共享小节 index 与 time_beat_type") {
        assemble::ScoreDocument document = valid_model_document();
        document.measures[0].index = 2;
        document.measures[0].time_beat_type = 3;

        const assemble::ScoreValidation validation = assemble::validate_score(document);
        REQUIRE(validation.errors.size() == 2);
        CHECK(validation.errors[0] == "measure 1: index 应为 1（实际 2），小节顺序不可信");
        CHECK(validation.errors[1] == "measure 1: time_beat_type 非法");
    }
    SECTION("key_fifths 越界") {
        assemble::ScoreDocument document = valid_model_document();
        document.tracks[0].staves[0].key = assemble::KeySignature{8, true};
        document.tracks[0].measures[0].staves[0].key = assemble::KeySignature{8, true};
        document.measures[0].key_fifths = 8;

        const assemble::ScoreValidation validation = assemble::validate_score(document);
        REQUIRE(validation.errors.size() == 2);
        CHECK(validation.errors[0] == "track 'bass': staff 0: 初始 key fifths 越界");
        CHECK(validation.errors[1] == "measure 1: key_fifths 越界");
    }
}

TEST_CASE("assemble validate: slur 端点越界/倒序/零长度由 validate_score 报出",
          "[assemble][validate][slur]") {
    assemble::ScoreDocument document = valid_model_document();
    const std::vector<assemble::SlurSpan> invalid = {
        {0, 4, assemble::SlurKind::kSlur},
        {2, 1, assemble::SlurKind::kSlur},
        {1, 1, assemble::SlurKind::kSlur},
    };
    for (const assemble::SlurSpan& slur : invalid) {
        document.measures[0].slurs.push_back(slur);
        document.tracks[0].measures[0].staves[0].slurs.push_back(slur);
    }

    const assemble::ScoreValidation validation = assemble::validate_score(document);
    REQUIRE(validation.errors.size() == 3);
    CHECK(validation.errors[0] == "measure 1: slur 范围非法（from_beat=0, to_beat=4，beats=4）");
    CHECK(validation.errors[1] == "measure 1: slur 范围非法（from_beat=2, to_beat=1，beats=4）");
    CHECK(validation.errors[2] == "measure 1: slur 范围非法（from_beat=1, to_beat=1，beats=4）");
}
