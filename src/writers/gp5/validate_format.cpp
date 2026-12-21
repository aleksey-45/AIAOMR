#include "validate_format.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace aiaomr::writers::detail {
namespace {

// 头部字段范围/调弦契约：越界时 GP5 编码器无法给出可信文件。
void validate_header(const assemble::ScoreHeader& header, std::vector<std::string>& errors) {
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

} // namespace

std::vector<std::string> validate_gp5_format(const assemble::ScoreDocument& document) {
    std::vector<std::string> errors;
    validate_header(document.header, errors);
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
    return errors;
}

} // namespace aiaomr::writers::detail
