// writers 写层 validate：tie 前驱状态（休止/空拍/dead/跨事件）与跨小节/和弦 tie 回归。
// tie 链是 assemble::validate_score 的模型不变量；write_gp7 先跑 validate_score 再投影。
#include "catch_amalgamated.hpp"

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/common/pitch.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "writers.hpp"

namespace common = aiaomr::common;
namespace skeleton = aiaomr::skeleton;
namespace assemble = aiaomr::assemble;
namespace writers = aiaomr::writers;
using aiaomr::test_support::has_lossy_code;
using aiaomr::test_support::sync_target_projection;

namespace {

constexpr int kBassTuning[] = {28, 33, 38, 43}; // 标准 4 弦 bass 发声音高（低音弦在前）

// canonical TAB 音：string/fret 镜像、tab 与写谱音高（bass 写谱 = 发声音高 + 12）。
assemble::Note tab_note(int string, int fret,
                        assemble::NoteKind kind = assemble::NoteKind::kNormal) {
    assemble::Note note;
    note.string = string;
    note.fret = fret;
    note.kind = kind;
    note.staff = 0;
    note.tab = common::TabPosition{string, fret};
    const int sounding = kBassTuning[string - 1] + fret;
    note.written_pitch = common::pitch_from_midi(sounding + 12, 0);
    return note;
}

// validate/write 路径探针：写当前目录下的临时 .gp，失败（E_WRITE）不会落盘。
std::filesystem::path tie_probe_path(const std::string& name) {
    return std::filesystem::current_path() / ("writers_tie_" + name + ".gp");
}

common::Result<writers::WriteResult> write_tie_probe(const assemble::ScoreDocument& document,
                                                     const std::string& name,
                                                     const writers::WriteOptions& options = {}) {
    const std::filesystem::path path = tie_probe_path(name);
    std::error_code error;
    std::filesystem::remove(path, error);
    return writers::write_gp7(document, path, options);
}

void remove_tie_probe(const std::string& name) {
    std::error_code error;
    std::filesystem::remove(tie_probe_path(name), error);
}

assemble::Beat quarter_note(int string, int fret,
                            assemble::NoteKind kind = assemble::NoteKind::kNormal) {
    assemble::Beat beat;
    beat.duration = assemble::DurationValue::kQuarter;
    beat.notes.push_back(tab_note(string, fret, kind));
    return beat;
}

assemble::Beat quarter_rest() {
    assemble::Beat beat;
    beat.duration = assemble::DurationValue::kQuarter;
    beat.kind = assemble::BeatKind::kRest;
    return beat;
}

assemble::Beat quarter_empty() {
    assemble::Beat beat;
    beat.duration = assemble::DurationValue::kQuarter;
    beat.kind = assemble::BeatKind::kEmpty;
    beat.text = "?";
    return beat;
}

// canonical 目标 bass 空白文档：单轨、target 已设置；小节由 append_measure 逐节补齐。
assemble::ScoreDocument score_document() {
    assemble::ScoreDocument document;
    document.header.title = "Tie";
    document.header.tempo = 120;
    assemble::Track track;
    track.header.id = "bass";
    track.header.name = "Bass";
    track.header.instrument = common::Instrument::kBass;
    track.header.transpose_semitones = -12;
    track.header.string_count = 4;
    track.header.tuning = {28, 33, 38, 43};
    track.header.fret_count = 24;
    track.header.clef_transpose = -12;
    track.header.program = 33;
    assemble::Staff staff;
    staff.index = 0;
    staff.clef = skeleton::Clef::kBass;
    staff.key = assemble::KeySignature{0, true};
    track.staves.push_back(std::move(staff));
    document.tracks.push_back(std::move(track));
    document.target = assemble::TargetRef{"bass", 0};
    return document;
}

// 追加一小节（共享小节 + target 轨内容）并同步 header/measures 投影。
void append_measure(assemble::ScoreDocument& document, int index,
                    std::vector<assemble::Beat> beats) {
    assemble::Measure measure;
    measure.index = index;
    measure.source_index = index;
    measure.time_beats = 4;
    measure.time_beat_type = 4;
    document.measures.push_back(std::move(measure));
    assemble::TrackMeasure track_measure;
    track_measure.measure_index = index;
    track_measure.present = true;
    assemble::StaffMeasure content;
    content.clef = skeleton::Clef::kBass;
    content.key = assemble::KeySignature{0, true};
    content.beats = std::move(beats);
    track_measure.staves.push_back(std::move(content));
    document.tracks[0].measures.push_back(std::move(track_measure));
    sync_target_projection(document);
}

} // namespace

TEST_CASE("writers validate: 休止/空拍/dead/跨事件之后的 tie 被拒绝（E_WRITE）",
          "[writers][validate][tie]") {
    SECTION("write 探针 tie_after_rest：normal → rest → tie → rest") {
        assemble::ScoreDocument document = score_document();
        append_measure(document, 1,
                       {quarter_note(1, 3), quarter_rest(),
                        quarter_note(1, 3, assemble::NoteKind::kTie), quarter_rest()});
        const std::string name = "after_rest";
        const auto result = write_tie_probe(document, name);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message.find("tie 找不到同弦前一个音") != std::string::npos);
        CHECK_FALSE(std::filesystem::exists(tie_probe_path(name)));
    }
    SECTION("write 探针 dead_tie：normal → dead → tie → rest") {
        assemble::ScoreDocument document = score_document();
        append_measure(document, 1,
                       {quarter_note(1, 3), quarter_note(1, 3, assemble::NoteKind::kDead),
                        quarter_note(1, 3, assemble::NoteKind::kTie), quarter_rest()});
        const std::string name = "dead_tie";
        const auto result = write_tie_probe(document, name);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message.find("tie 找不到同弦前一个音") != std::string::npos);
        CHECK_FALSE(std::filesystem::exists(tie_probe_path(name)));
    }
    SECTION("write 探针 empty_tie：normal → empty → tie → rest") {
        assemble::ScoreDocument document = score_document();
        append_measure(document, 1,
                       {quarter_note(1, 3), quarter_empty(),
                        quarter_note(1, 3, assemble::NoteKind::kTie), quarter_rest()});
        const std::string name = "empty_tie";
        const auto result = write_tie_probe(document, name);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message.find("tie 找不到同弦前一个音") != std::string::npos);
        CHECK_FALSE(std::filesystem::exists(tie_probe_path(name)));
    }
    SECTION("tie 与前一同弦音不同品") {
        assemble::ScoreDocument document = score_document();
        append_measure(document, 1,
                       {quarter_note(1, 3), quarter_note(1, 5, assemble::NoteKind::kTie),
                        quarter_rest(), quarter_rest()});
        const std::string name = "fret_mismatch";
        const auto result = write_tie_probe(document, name);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find("tie 的品与前一个音不一致") != std::string::npos);
    }
    SECTION("tie 不能跨过中间的拍（与 assembler 每拍替换状态一致）") {
        assemble::ScoreDocument document = score_document();
        append_measure(document, 1,
                       {quarter_note(1, 3), quarter_note(2, 5),
                        quarter_note(1, 3, assemble::NoteKind::kTie), quarter_rest()});
        const std::string name = "skip_beat";
        const auto result = write_tie_probe(document, name);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find("tie 找不到同弦前一个音") != std::string::npos);
    }
}

TEST_CASE("writers validate: 跨小节 tie、和弦局部 tie 与连续 tie 链允许写出",
          "[writers][validate][tie]") {
    SECTION("跨小节 tie（上一小节末拍 → 下一小节首拍）strict 通过") {
        assemble::ScoreDocument document = score_document();
        append_measure(document, 1,
                       {quarter_rest(), quarter_rest(), quarter_rest(), quarter_note(1, 3)});
        append_measure(document, 2,
                       {quarter_note(1, 3, assemble::NoteKind::kTie), quarter_rest(),
                        quarter_rest(), quarter_rest()});
        const std::string name = "cross_measure_ok";
        const auto result = write_tie_probe(document, name, writers::WriteOptions{true});
        REQUIRE(result.ok());
        CHECK(std::filesystem::exists(tie_probe_path(name)));
        remove_tie_probe(name);
    }
    SECTION("和弦里 dead 只断本弦：同拍另一根弦的 tie 仍成立") {
        assemble::Beat last;
        last.duration = assemble::DurationValue::kQuarter;
        last.notes = {tab_note(1, 3), tab_note(2, 5)};
        assemble::Beat next;
        next.duration = assemble::DurationValue::kQuarter;
        next.notes = {tab_note(1, 3, assemble::NoteKind::kTie),
                      tab_note(2, 0, assemble::NoteKind::kDead)};
        assemble::ScoreDocument document = score_document();
        append_measure(document, 1, {quarter_rest(), quarter_rest(), quarter_rest(), last});
        append_measure(document, 2, {next, quarter_rest(), quarter_rest(), quarter_rest()});
        const std::string name = "chord_dead_ok";
        // GP7 把 dead 按普通音写出并记 dead_note_unrepresented lossy；tie 模型校验仍成立，
        // 故 non-strict 可写出（strict 会因 dead 的 lossy 拒绝）。
        const auto result = write_tie_probe(document, name);
        REQUIRE(result.ok());
        CHECK(has_lossy_code(result.value(), "dead_note_unrepresented"));
        CHECK_FALSE(has_lossy_code(result.value(), "tie_unmatched"));
        CHECK(std::filesystem::exists(tie_probe_path(name)));
        remove_tie_probe(name);
    }
    SECTION("连续 tie 链 normal → tie → tie 允许") {
        assemble::ScoreDocument document = score_document();
        append_measure(document, 1,
                       {quarter_note(1, 3), quarter_note(1, 3, assemble::NoteKind::kTie),
                        quarter_note(1, 3, assemble::NoteKind::kTie), quarter_rest()});
        const std::string name = "tie_chain_ok";
        const auto result = write_tie_probe(document, name, writers::WriteOptions{true});
        REQUIRE(result.ok());
        CHECK(std::filesystem::exists(tie_probe_path(name)));
        remove_tie_probe(name);
    }
}
