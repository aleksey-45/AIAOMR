#include "validate_format.hpp"

#include <cstddef>
#include <string>
#include <vector>

#include "project.hpp"

namespace aiaomr::writers::detail {
namespace {

// 旧单轨头部字段范围/调弦契约：越界时 GP5 编码器无法给出可信文件。
void validate_legacy_header(const assemble::ScoreHeader& header, std::vector<std::string>& errors) {
    if (header.string_count < 4 || header.string_count > 7) {
        errors.push_back("string_count 必须在 4..7（GP5 调弦只有 7 个槽位）");
    }
    if (static_cast<int>(header.tuning.size()) != header.string_count) {
        errors.push_back("tuning 长度与 string_count 不一致");
    }
    for (std::size_t index = 1; index < header.tuning.size(); ++index) {
        if (header.tuning[index] <= header.tuning[index - 1]) {
            errors.push_back("tuning 必须严格递增（低音弦在前）");
            break;
        }
    }
    for (const int midi : header.tuning) {
        if (midi < 0 || midi > 127) {
            errors.push_back("tuning 的 MIDI 值必须在 0..127");
            break;
        }
    }
    if (header.fret_count < 0 || header.fret_count > 36) {
        errors.push_back("fret_count 必须在 0..36");
    }
    if (header.clef_transpose < -24 || header.clef_transpose > 24) {
        errors.push_back("clef_transpose 必须在 -24..24");
    }
    if (header.tempo < 30 || header.tempo > 320) {
        errors.push_back("tempo 必须在 30..320");
    }
}

// 共享小节头里 GP5 表达不了的反复值（legacy 与 canonical 同文案/同顺序）。
void validate_measure_repeats(const assemble::ScoreDocument& document,
                              std::vector<std::string>& errors) {
    for (std::size_t measure_index = 0; measure_index < document.measures.size(); ++measure_index) {
        const assemble::Measure& measure = document.measures[measure_index];
        const std::string number = std::to_string(measure_index + 1);
        if (measure.repeat_close != -1 &&
            (measure.repeat_close < 2 || measure.repeat_close > 126)) {
            errors.push_back("measure " + number + ": repeat_close 必须是 -1 或 2..126");
        }
        if (measure.repeat_alternative < 0 || measure.repeat_alternative > 255) {
            errors.push_back("measure " + number + ": repeat_alternative 必须在 0..255");
        }
    }
}

// canonical 轨的 GP5 可表示范围（模型不变量由 assemble::validate_score 负责）。
void validate_track(const assemble::Track& track, std::vector<std::string>& errors) {
    const std::string where = "track '" + track.header.id + "': ";
    if (track.staves.size() > 2) {
        errors.push_back(where + "多谱表（" + std::to_string(track.staves.size()) +
                         " staff）GP5 写出仅支持单谱表或双谱表轨");
    } else if (track.staves.size() == 2) {
        // 双谱表轨：GP5 仅以 clefTranspose 0/12（treble/bass）表达大谱表；TAB 轨没有
        // 大谱表语义，且多谱表内容需 voice1/voice2 单声部承载，不做混排。
        if (track.header.string_count > 0) {
            errors.push_back(where + "TAB 轨不支持双谱表写出");
        } else if (track.staves[0].clef != skeleton::Clef::kTreble ||
                   track.staves[1].clef != skeleton::Clef::kBass) {
            errors.push_back(where + "双谱表轨仅支持上谱表 treble + 下谱表 bass"
                                     "（GP5 clefTranspose 0/12）");
        }
    }
    const assemble::TrackHeader& header = track.header;
    if (header.string_count > 0) {
        if (header.string_count < 4 || header.string_count > 7) {
            errors.push_back(where + "string_count 必须在 4..7（GP5 调弦只有 7 个槽位）");
        }
        if (static_cast<int>(header.tuning.size()) != header.string_count) {
            errors.push_back(where + "tuning 长度与 string_count 不一致");
        }
        for (std::size_t index = 1; index < header.tuning.size(); ++index) {
            if (header.tuning[index] <= header.tuning[index - 1]) {
                errors.push_back(where + "tuning 必须严格递增（低音弦在前）");
                break;
            }
        }
        for (const int midi : header.tuning) {
            if (midi < 0 || midi > 127) {
                errors.push_back(where + "tuning 的 MIDI 值必须在 0..127");
                break;
            }
        }
        if (header.fret_count < 0 || header.fret_count > 36) {
            errors.push_back(where + "fret_count 必须在 0..36");
        }
    }
    if (header.clef_transpose < -24 || header.clef_transpose > 24) {
        errors.push_back(where + "clef_transpose 必须在 -24..24");
    }
    if (header.program.has_value()) {
        if (*header.program < 0 || *header.program > 127) {
            errors.push_back(where + "program 必须在 0..127");
        }
    } else if (!resolve_program(header).has_value()) {
        errors.push_back(where + "instrument '" +
                         std::string(common::instrument_name(header.instrument)) +
                         "' 没有可用的 GM program 缺省，需显式 program");
    }
}

} // namespace

std::vector<std::string> validate_gp5_format(const assemble::ScoreDocument& document) {
    std::vector<std::string> errors;
    validate_legacy_header(document.header, errors);
    validate_measure_repeats(document, errors);
    return errors;
}

std::vector<std::string> validate_gp5_format(const assemble::ScoreDocument& document,
                                             std::span<const common::TrackId> write_tracks) {
    if (document.tracks.empty()) {
        std::vector<std::string> errors = validate_gp5_format(document);
        if (!write_tracks.empty()) {
            errors.push_back("write_tracks: 旧单轨文档（tracks 为空）不支持选择写出轨");
        }
        return errors;
    }
    std::vector<std::string> errors;
    if (document.header.tempo < 30 || document.header.tempo > 320) {
        errors.push_back("tempo 必须在 30..320");
    }
    validate_measure_repeats(document, errors);
    auto resolved = resolve_write_tracks(document, write_tracks);
    if (!resolved) {
        // 未知 TrackId / target 缺失：assemble::validate_score 已报同一条错误，不重复追加。
        return errors;
    }
    const std::vector<const assemble::Track*>& tracks = resolved.value();
    if (static_cast<int>(tracks.size()) > kMaxGp5Tracks) {
        errors.push_back("写出轨数 " + std::to_string(tracks.size()) + " 超过 GP5 多轨上限 " +
                         std::to_string(kMaxGp5Tracks) +
                         "（首 16 MIDI 通道内 primary/effect 成对并避开打击乐通道 9；跨端口分配 "
                         "T05 未验证）");
        return errors;
    }
    for (const assemble::Track* track : tracks) {
        validate_track(*track, errors);
    }
    return errors;
}

} // namespace aiaomr::writers::detail
