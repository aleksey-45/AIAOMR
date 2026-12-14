#include "aiaomr/writers/api.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#include "gp5/encode.hpp"

namespace aiaomr::writers {
namespace {

using common::ErrorCode;

constexpr int kTicksPerQuarter = 960;  // GP5 的 Duration.quarterTime

std::string join(const std::vector<std::string>& items) {
    std::string text;
    for (const std::string& item : items) {
        if (!text.empty()) {
            text += "; ";
        }
        text += item;
    }
    return text;
}

std::string join_codes(const std::vector<LossyReason>& reasons) {
    std::string text;
    for (const LossyReason& reason : reasons) {
        if (!text.empty()) {
            text += "; ";
        }
        text += reason.code + ": " + reason.message;
    }
    return text;
}

bool valid_duration(DurationValue value) {
    switch (value) {
        case DurationValue::kWhole:
        case DurationValue::kHalf:
        case DurationValue::kQuarter:
        case DurationValue::kEighth:
        case DurationValue::kSixteenth:
        case DurationValue::kThirtySecond:
        case DurationValue::kSixtyFourth:
            return true;
    }
    return false;
}

int beat_ticks(const Beat& beat) {
    int ticks = (kTicksPerQuarter * 4) / static_cast<int>(beat.duration);
    if (beat.dotted) {
        ticks = ticks * 3 / 2;
    }
    return ticks;
}

// 返回校验错误（空 = 可写）；warning 是人读降级记录，lossy_reasons 是结构化保真损失。
std::vector<std::string> validate(const ScoreDocument& document, std::vector<std::string>& warnings,
                                  std::vector<LossyReason>& lossy_reasons,
                                  int& incomplete_beats) {
    std::vector<std::string> errors;
    const ScoreHeader& header = document.header;
    if (document.measures.empty()) {
        errors.push_back("measures 为空");
    }
    if (document.measures.size() > 10000U) {
        errors.push_back("measures 超过 10000，疑似装配错误");
    }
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

    int empty_measures = 0;
    int duration_mismatch_measures = 0;
    int duration_gap_measures = 0;
    int duration_overflow_measures = 0;
    bool source_index_known = false;
    int previous_source_index = 0;

    // 弦号 1..7 -> 上一拍（或上一小节末拍）同弦音的品；-1 = 无。
    // tie 只能接紧邻的前一拍：休止/空拍清空，dead 不写入；跨小节不清空。
    std::array<int, 8> last_fret;
    last_fret.fill(-1);
    for (std::size_t measure_index = 0; measure_index < document.measures.size();
         ++measure_index) {
        const Measure& measure = document.measures[measure_index];
        const int number = static_cast<int>(measure_index) + 1;
        // 小节号是文件结构的硬契约：乱序/缺号会直接把小节写到错误位置。
        if (measure.index != number) {
            errors.push_back("measure " + std::to_string(number) + ": index 应为 " +
                             std::to_string(number) + "（实际 " +
                             std::to_string(measure.index) + "），小节顺序不可信");
        }
        // source_index 只做单调性校验：多小节展开会重复同一值；全 0 表示来源未知（JSON 旁路）。
        if (measure.source_index != 0) {
            source_index_known = true;
            if (measure.source_index < previous_source_index) {
                errors.push_back("measure " + std::to_string(number) + ": source_index " +
                                 std::to_string(measure.source_index) +
                                 " 小于前一个 " + std::to_string(previous_source_index) +
                                 "，显示格顺序不可信");
            }
            previous_source_index = measure.source_index;
        } else if (source_index_known) {
            errors.push_back("measure " + std::to_string(number) +
                             ": source_index=0 出现在已知来源之后，顺序不可信");
        }
        if (measure.time_beats < 1 || measure.time_beats > 32) {
            errors.push_back("measure " + std::to_string(number) + ": time_beats 越界");
        }
        switch (measure.time_beat_type) {
            case 1: case 2: case 4: case 8: case 16: case 32: case 64: break;
            default:
                errors.push_back("measure " + std::to_string(number) +
                                 ": time_beat_type 非法");
                break;
        }
        if (measure.key_fifths < -7 || measure.key_fifths > 7) {
            errors.push_back("measure " + std::to_string(number) + ": key_fifths 越界");
        }
        if (measure.repeat_close != -1 &&
            (measure.repeat_close < 2 || measure.repeat_close > 126)) {
            errors.push_back("measure " + std::to_string(number) +
                             ": repeat_close 必须是 -1 或 2..126");
        }
        if (measure.repeat_alternative < 0 || measure.repeat_alternative > 255) {
            errors.push_back("measure " + std::to_string(number) +
                             ": repeat_alternative 必须在 0..255");
        }
        if (measure.beats.empty()) {
            // GP5 允许空小节（truth 里有），但不能静默：warning + lossy code 让人/下游看见。
            ++empty_measures;
            warnings.push_back("measure " + std::to_string(number) + ": 没有 beat（空小节）");
        }
        int total_ticks = 0;
        for (std::size_t beat_index = 0; beat_index < measure.beats.size(); ++beat_index) {
            const Beat& beat = measure.beats[beat_index];
            const std::string where = "measure " + std::to_string(number) + " beat " +
                                      std::to_string(beat_index + 1);
            if (!valid_duration(beat.duration)) {
                errors.push_back(where + ": 不认识的时值");
                continue;
            }
            total_ticks += beat_ticks(beat);
            if (beat.kind == BeatKind::kRest) {
                if (!beat.notes.empty()) {
                    errors.push_back(where + ": rest beat 不应带音符");
                }
                last_fret.fill(-1); // 休止切断 tie 链
                continue;
            }
            if (beat.kind == BeatKind::kEmpty) {
                ++incomplete_beats;
                if (!beat.notes.empty()) {
                    errors.push_back(where + ": empty beat 不应带音符");
                }
                if (beat.text.empty()) {
                    warnings.push_back(where + ": 空占位 beat 没有 text 标记");
                } else {
                    warnings.push_back(where + ": 空占位 beat（" + beat.text + "）");
                }
                last_fret.fill(-1); // 空拍（没读出来）不能作 tie 前驱
                continue;
            }
            if (beat.notes.empty()) {
                errors.push_back(where + ": normal beat 没有音符");
            }
            if (!beat.text.empty()) {
                warnings.push_back(where + ": beat text 标记（" + beat.text + "）");
            }
            std::array<int, 8> next_fret;
            next_fret.fill(-1);
            std::array<bool, 8> seen_strings{};
            for (const Note& note : beat.notes) {
                if (note.string < 1 || note.string > header.string_count) {
                    errors.push_back(where + ": 弦号 " + std::to_string(note.string) + " 越界");
                }
                if (note.fret < 0 || note.fret > header.fret_count) {
                    errors.push_back(where + ": 品位 " + std::to_string(note.fret) + " 越界");
                }
                if (note.string >= 1 && note.string <= 7) {
                    if (seen_strings[note.string]) {
                        errors.push_back(where + ": 同拍同弦重复（GP5 不允许）");
                    }
                    seen_strings[note.string] = true;
                }
                if (note.kind == NoteKind::kTie) {
                    if (note.ghost) {
                        errors.push_back(where + ": tie 不能同时是 ghost");
                    }
                    if (!note.slides.empty()) {
                        errors.push_back(where + ": tie 不能带滑音");
                    }
                    const int previous =
                        (note.string >= 1 && note.string <= 7) ? last_fret[note.string] : -1;
                    if (previous < 0) {
                        errors.push_back(where + ": tie 找不到同弦前一个音");
                    } else if (previous != note.fret) {
                        errors.push_back(where + ": tie 的品与前一个音不一致");
                    } else if (note.string >= 1 && note.string <= 7) {
                        // 延续链：下一拍同弦同品还能再接一个 tie。
                        next_fret[note.string] = note.fret;
                    }
                } else if (note.kind == NoteKind::kDead) {
                    // dead 不作前驱：本拍不写入该弦，下一拍同弦 tie 视为找不到前音。
                } else if (note.string >= 1 && note.string <= 7) {
                    next_fret[note.string] = note.fret;
                }
            }
            last_fret = next_fret;
        }
        const int bar_ticks =
            measure.time_beats * (kTicksPerQuarter * 4 / measure.time_beat_type);
        if (!measure.beats.empty() && total_ticks != bar_ticks) {
            ++duration_mismatch_measures;
            if (total_ticks < bar_ticks) {
                ++duration_gap_measures;
            } else {
                ++duration_overflow_measures;
            }
            warnings.push_back("measure " + std::to_string(number) + ": 时值合计 " +
                               std::to_string(total_ticks) + " != " +
                               std::to_string(bar_ticks));
        }
    }

    // 结构化 lossy 原因（按 code 聚合，避免逐小节刷屏）；顺序固定，结果可复现。
    if (empty_measures > 0) {
        lossy_reasons.push_back(
            LossyReason{"empty_measure", std::to_string(empty_measures) +
                                             " 个小节没有 beat（空小节），文件可打开但需人工补"});
    }
    if (incomplete_beats > 0) {
        lossy_reasons.push_back(
            LossyReason{"incomplete_beat", std::to_string(incomplete_beats) +
                                               " 个 beat 未读出（kEmpty 占位），未猜音符/休止"});
    }
    if (duration_mismatch_measures > 0) {
        lossy_reasons.push_back(
            LossyReason{"duration_sum_mismatch", std::to_string(duration_mismatch_measures) +
                                                    " 个小节的时值合计与拍号不符"});
    }
    if (duration_gap_measures > 0) {
        lossy_reasons.push_back(
            LossyReason{"duration_gap", std::to_string(duration_gap_measures) +
                                            " 个小节的 beat 合计少于拍号，末尾缺时值（未补猜）"});
    }
    if (duration_overflow_measures > 0) {
        lossy_reasons.push_back(
            LossyReason{"duration_overflow", std::to_string(duration_overflow_measures) +
                                                 " 个小节的 beat 合计超过拍号（未截断，优先查检测重复）"});
    }
    return errors;
}

Result<void> write_file(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        return common::make_error(ErrorCode::kWriteFailed, "无法写临时文件: " + path.string());
    }
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    file.flush();
    file.close();
    if (!file) {
        return common::make_error(ErrorCode::kWriteFailed, "写临时文件失败: " + path.string());
    }
    return {};
}

Result<void> commit_file(const std::filesystem::path& temporary,
                         const std::filesystem::path& target) {
#ifdef _WIN32
    if (!MoveFileExW(temporary.wstring().c_str(), target.wstring().c_str(),
                     MOVEFILE_REPLACE_EXISTING)) {
        return common::make_error(ErrorCode::kWriteFailed,
                                  "原子改名失败: " + target.string());
    }
    return {};
#else
    std::error_code error;
    std::filesystem::rename(temporary, target, error);
    if (error) {
        return common::make_error(ErrorCode::kWriteFailed,
                                  "原子改名失败: " + error.message());
    }
    return {};
#endif
}

}  // namespace

Result<WriteResult> write_gp5(const ScoreDocument& document,
                              const std::filesystem::path& output_path,
                              const WriteOptions& options) {
    std::vector<std::string> warnings;
    std::vector<LossyReason> lossy_reasons;
    int incomplete_beats = 0;
    const std::vector<std::string> errors =
        validate(document, warnings, lossy_reasons, incomplete_beats);
    if (!errors.empty()) {
        return common::make_error(ErrorCode::kWriteFailed, join(errors));
    }
    // strict：有损即拒绝，且必须在落盘前判断（不留半成品）。
    if (options.strict && !lossy_reasons.empty()) {
        return common::make_error(ErrorCode::kWriteFailed,
                                  "strict 写出被拒绝，文件有损: " + join_codes(lossy_reasons));
    }
    auto bytes = detail::encode_gp5(document);
    if (!bytes) {
        return bytes.error();
    }
    const std::filesystem::path parent = output_path.parent_path();
    if (!parent.empty()) {
        std::error_code error;
        std::filesystem::create_directories(parent, error);
        if (error) {
            return common::make_error(ErrorCode::kWriteFailed,
                                      "无法创建输出目录: " + parent.string());
        }
    }
    std::filesystem::path temporary = output_path;
    temporary += ".tmp";
    if (auto written = write_file(temporary, bytes.value()); !written) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return written.error();
    }
    if (auto committed = commit_file(temporary, output_path); !committed) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return committed.error();
    }
    WriteResult result;
    result.output_path = output_path.string();
    result.bytes = bytes.value().size();
    result.measures = static_cast<int>(document.measures.size());
    result.incomplete_beats = incomplete_beats;
    result.warnings = std::move(warnings);
    result.lossy = !lossy_reasons.empty();
    result.lossy_reasons = std::move(lossy_reasons);
    return result;
}

}  // namespace aiaomr::writers
