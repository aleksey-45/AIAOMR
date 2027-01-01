#include "options.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"

// T11：--rows 行计划语法与 --write-tracks 解析（CLI 边界校验；不读图、不调层）。
// --rows grammar:
//   patterns: ';' 分隔，每个 pattern 可加 `@page.system:` 绑定（1 起）
//   rows: ',' 分隔；token `[~]kind[:instrument][@track][*]`
//   flat rows 简写：整串仅由 ',' 分隔的 staff|tab|number 组成（无其它结构符）时归一化为
//   单个未绑定 pattern：恰一 staff → instrument=bass、target；tab/number 照常（§4）。
//   结构符 `, ; : @ *` 两侧允许空白；track id 内部仍禁止空白；`~` 后不得有空白。

namespace aiaomr::cli {
namespace {

using common::ErrorCode;
using common::make_error;

bool valid_track_id(std::string_view id) {
    if (id.empty())
        return false;
    for (const unsigned char ch : id) {
        if (ch <= 0x20 || ch >= 0x7f)
            return false;
        if (ch == ',' || ch == ';' || ch == ':' || ch == '@' || ch == '*' || ch == '=')
            return false;
    }
    return true;
}

std::optional<int> parse_positive_int(std::string_view text) {
    if (text.empty() || text.size() > 9)
        return std::nullopt;
    long long value = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9')
            return std::nullopt;
        value = value * 10 + (ch - '0');
    }
    if (value <= 0)
        return std::nullopt;
    return static_cast<int>(value);
}

bool is_ascii_space(char ch) {
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f';
}

std::string_view trim_space(std::string_view text) {
    while (!text.empty() && is_ascii_space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && is_ascii_space(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

common::Result<common::RowSpec> parse_row_token(std::string_view token) {
    token = trim_space(token);
    const auto token_error = [token](std::string message) {
        return make_error(ErrorCode::kInputError,
                          "row '" + std::string(token) + "': " + std::move(message));
    };
    common::RowSpec row;
    std::size_t pos = 0;
    if (pos < token.size() && token[pos] == '~') {
        row.disposition = common::RowDisposition::kDrop;
        ++pos;
        if (pos < token.size() && is_ascii_space(token[pos])) {
            return token_error("whitespace is not allowed between '~' and kind");
        }
    }
    const std::size_t kind_begin = pos;
    while (pos < token.size() && token[pos] != ':' && token[pos] != '@' && token[pos] != '*') {
        ++pos;
    }
    const std::string_view kind_name = trim_space(token.substr(kind_begin, pos - kind_begin));
    if (kind_name.empty()) {
        return token_error("missing row kind (expected [~]kind[:instrument][@track][*])");
    }
    const auto kind = common::parse_row_kind(kind_name);
    if (!kind.has_value()) {
        return token_error("unknown row kind '" + std::string(kind_name) +
                           "' (expected staff|tab|number)");
    }
    row.kind = *kind;

    if (pos < token.size() && token[pos] == ':') {
        ++pos;
        const std::size_t begin = pos;
        while (pos < token.size() && token[pos] != '@' && token[pos] != '*') {
            ++pos;
        }
        const std::string_view name = trim_space(token.substr(begin, pos - begin));
        if (name.empty()) {
            return token_error("empty instrument after ':'");
        }
        const auto instrument = common::parse_instrument(name);
        if (!instrument.has_value()) {
            return token_error("unknown instrument '" + std::string(name) + "'");
        }
        row.instrument = *instrument;
        if (row.disposition == common::RowDisposition::kKeep) {
            if (row.instrument == common::Instrument::kSax ||
                row.instrument == common::Instrument::kOther) {
                return token_error(
                    "instrument '" + std::string(name) +
                    "' needs a concrete subtype or explicit transpose_semitones; --rows has no "
                    "transpose syntax (use a sax subtype or mark the row ~)");
            }
            if (row.instrument == common::Instrument::kDrums) {
                return token_error("unpitched instrument 'drums' must be dropped with ~");
            }
            if (row.instrument == common::Instrument::kUnknown) {
                return token_error(
                    "instrument 'unknown' is not a writable kept track; omit :instrument or "
                    "mark the row ~");
            }
        }
    }

    if (pos < token.size() && token[pos] == '@') {
        ++pos;
        const std::size_t begin = pos;
        while (pos < token.size() && token[pos] != '*') {
            ++pos;
        }
        const std::string_view id = trim_space(token.substr(begin, pos - begin));
        if (id.empty()) {
            return token_error("empty track id after '@'");
        }
        if (!valid_track_id(id)) {
            return token_error("invalid track id '" + std::string(id) +
                               "' (printable ASCII without space or , ; : @ *)");
        }
        if (id == "target" || id == "all") {
            return token_error("track id '" + std::string(id) +
                               "' is reserved for --write-tracks; choose another id");
        }
        row.track = std::string(id);
    }

    if (pos < token.size() && token[pos] == '*') {
        row.target = true;
        ++pos;
    }
    if (pos != token.size()) {
        return token_error("unexpected trailing text '" + std::string(token.substr(pos)) +
                           "' (expected [~]kind[:instrument][@track][*])");
    }
    if (row.target &&
        (row.disposition == common::RowDisposition::kDrop || row.kind != common::RowKind::kStaff)) {
        return token_error("target '*' must be on a kept staff row");
    }
    return row;
}

common::Result<common::SystemRowPattern> parse_pattern(std::string_view text) {
    common::SystemRowPattern pattern;
    std::string_view body = trim_space(text);
    if (!body.empty() && body.front() == '@') {
        // 绑定前缀 `@page.system:`（1 起）；pattern 首个 '@' 只可能是绑定，track 在 kind 之后。
        const std::size_t colon = body.find(':');
        if (colon == std::string_view::npos) {
            return make_error(ErrorCode::kInputError,
                              "binding must be '@page.system:' before rows");
        }
        const std::string_view binding = trim_space(body.substr(1, colon - 1));
        const std::size_t dot = binding.find('.');
        if (dot == std::string_view::npos || binding.find('.', dot + 1) != std::string_view::npos) {
            return make_error(ErrorCode::kInputError, "binding '@" + std::string(binding) +
                                                          ":' must be @page.system (1-based)");
        }
        const auto page = parse_positive_int(binding.substr(0, dot));
        const auto system = parse_positive_int(binding.substr(dot + 1));
        if (!page.has_value() || !system.has_value()) {
            return make_error(ErrorCode::kInputError,
                              "binding '@" + std::string(binding) +
                                  ":' must use positive integers (1-based)");
        }
        pattern.binding = common::SystemBinding{*page, *system};
        body = trim_space(body.substr(colon + 1));
    }
    if (body.empty()) {
        return make_error(ErrorCode::kInputError, "pattern must contain at least one row");
    }
    std::size_t begin = 0;
    while (begin <= body.size()) {
        const std::size_t comma = body.find(',', begin);
        const std::string_view token = trim_space(body.substr(
            begin, comma == std::string_view::npos ? std::string_view::npos : comma - begin));
        if (token.empty()) {
            return make_error(ErrorCode::kInputError, "empty row token (check ',' placement)");
        }
        if (pattern.rows.size() >= common::kMaxRowsPerSystem) {
            return make_error(ErrorCode::kInputError,
                              "more than " + std::to_string(common::kMaxRowsPerSystem) +
                                  " rows in one system");
        }
        auto row = parse_row_token(token);
        if (!row)
            return row.error();
        pattern.rows.push_back(row.take());
        if (comma == std::string_view::npos)
            break;
        begin = comma + 1;
    }
    return pattern;
}

// flat rows 简写识别与归一化：整串仅由 ',' 分隔的 staff|tab|number 组成时返回结果；
// 含任何其它结构符/未知 token 返回 nullopt（走完整语法）。恰一 staff → bass + target。
std::optional<common::Result<common::RowPlan>> parse_flat_rows(std::string_view text) {
    common::SystemRowPattern pattern;
    std::size_t staff_count = 0;
    std::size_t begin = 0;
    while (begin <= text.size()) {
        const std::size_t comma = text.find(',', begin);
        const std::string_view token = trim_space(text.substr(
            begin, comma == std::string_view::npos ? std::string_view::npos : comma - begin));
        const auto kind = common::parse_row_kind(token);
        if (!kind.has_value())
            return std::nullopt;
        common::RowSpec row;
        row.kind = *kind;
        if (*kind == common::RowKind::kStaff) {
            ++staff_count;
            row.instrument = common::Instrument::kBass;
            row.target = true;
        }
        pattern.rows.push_back(std::move(row));
        if (comma == std::string_view::npos)
            break;
        begin = comma + 1;
    }
    if (staff_count == 0) {
        return make_error(
            ErrorCode::kInputError,
            "flat rows shorthand requires exactly one 'staff' row (got 0); tab/number rows "
            "cannot select a target; use full syntax '[~]kind[:instrument][@track][*]'");
    }
    if (staff_count > 1) {
        return make_error(ErrorCode::kInputError,
                          "flat rows shorthand requires exactly one 'staff' row (got " +
                              std::to_string(staff_count) +
                              "); use full syntax '[~]kind[:instrument][@track][*]' with explicit "
                              "'@track'/'*'");
    }
    common::RowPlan plan;
    plan.patterns.push_back(std::move(pattern));
    if (auto valid = common::validate_row_plan(plan); !valid) {
        return valid.error();
    }
    return plan;
}

} // namespace

common::Result<common::RowPlan> parse_row_plan(std::string_view text) {
    const auto row_error = [](std::string message) {
        return make_error(ErrorCode::kInputError, "invalid --rows: " + std::move(message));
    };
    const std::string_view input = trim_space(text);
    if (input.empty()) {
        return row_error("must not be empty");
    }
    if (auto flat = parse_flat_rows(input); flat.has_value()) {
        if (!flat->ok()) {
            return row_error(flat->error().message);
        }
        return flat->take();
    }
    common::RowPlan plan;
    std::size_t begin = 0;
    int pattern_index = 0;
    while (begin <= input.size()) {
        const std::size_t semicolon = input.find(';', begin);
        const std::string_view segment = trim_space(
            input.substr(begin, semicolon == std::string_view::npos ? std::string_view::npos
                                                                    : semicolon - begin));
        if (segment.empty()) {
            return row_error("pattern " + std::to_string(pattern_index) +
                             ": empty pattern (check ';' placement)");
        }
        auto pattern = parse_pattern(segment);
        if (!pattern) {
            return row_error("pattern " + std::to_string(pattern_index) + ": " +
                             pattern.error().message);
        }
        pattern_index += 1;
        plan.patterns.push_back(pattern.take());
        if (semicolon == std::string_view::npos)
            break;
        begin = semicolon + 1;
    }
    if (auto valid = common::validate_row_plan(plan); !valid) {
        return row_error(valid.error().message);
    }
    return plan;
}

// 显式“乐器→谱”两级入口：';' 分隔乐器条目（从上到下）；token `[id=]instrument[:kind,kind...][*]`。
// 同乐器多轨/多声部 = 多个不同 id 的条目；同条目内 kind 列表从上到下；末尾 `*` = 该条目目标
// （其第一个 staff 行）。省略 `:kind,...` 才用乐器缺省；列了就严格按列表。
common::Result<common::RowPlan> parse_instruments(std::string_view text) {
    const auto error = [](std::string message) {
        return make_error(ErrorCode::kInputError, "invalid --instruments: " + std::move(message));
    };
    if (text.empty()) {
        return error("must not be empty");
    }
    common::InstrumentPlan plan;
    std::size_t begin = 0;
    int entry_index = 0;
    while (begin <= text.size()) {
        const std::size_t semi = text.find(';', begin);
        const std::string_view segment = text.substr(
            begin, semi == std::string_view::npos ? std::string_view::npos : semi - begin);
        if (segment.empty()) {
            return error("entry " + std::to_string(entry_index) + " is empty (check ';')");
        }
        const std::string_view token = segment;
        common::InstrumentEntry entry;
        std::string_view rest = token;
        bool drop = false;
        if (!rest.empty() && rest.front() == '~') {
            drop = true;
            rest.remove_prefix(1);
        }
        const std::size_t eq = rest.find('=');
        if (eq != std::string_view::npos) {
            const std::string_view id = rest.substr(0, eq);
            if (!valid_track_id(id)) {
                return error("entry " + std::to_string(entry_index) + ": invalid id '" +
                             std::string(id) + "'");
            }
            entry.id = std::string(id);
            rest = rest.substr(eq + 1);
        }
        bool target = false;
        if (!rest.empty() && rest.back() == '*') {
            target = true;
            rest.remove_suffix(1);
        }
        const std::size_t colon = rest.find(':');
        const std::string_view instrument_name =
            rest.substr(0, colon == std::string_view::npos ? std::string_view::npos : colon);
        if (instrument_name.empty()) {
            return error("entry " + std::to_string(entry_index) + ": missing instrument");
        }
        const auto instrument = common::parse_instrument(instrument_name);
        if (!instrument.has_value()) {
            return error("entry " + std::to_string(entry_index) + ": unknown instrument '" +
                         std::string(instrument_name) + "'");
        }
        entry.instrument = *instrument;
        if (drop) {
            if (target) {
                return error("entry " + std::to_string(entry_index) +
                             ": drop '~' entry must not have target '*'");
            }
            if (colon != std::string_view::npos) {
                return error("entry " + std::to_string(entry_index) +
                             ": drop '~' entry must not list staves");
            }
            entry.drop = true;
            plan.instruments.push_back(std::move(entry));
            ++entry_index;
            if (semi == std::string_view::npos) {
                break;
            }
            begin = semi + 1;
            continue;
        }
        entry.target = target;
        if (colon != std::string_view::npos) {
            const std::string_view kinds = rest.substr(colon + 1);
            if (kinds.empty()) {
                return error("entry " + std::to_string(entry_index) +
                             ": empty staves after ':' (omit ':' for defaults)");
            }
            std::size_t kbegin = 0;
            while (kbegin <= kinds.size()) {
                const std::size_t comma = kinds.find(',', kbegin);
                const std::string_view kind_text =
                    kinds.substr(kbegin, comma == std::string_view::npos ? std::string_view::npos
                                                                         : comma - kbegin);
                if (kind_text.empty()) {
                    return error("entry " + std::to_string(entry_index) +
                                 ": empty staff kind (check ',')");
                }
                const auto kind = common::parse_row_kind(kind_text);
                if (!kind.has_value()) {
                    return error("entry " + std::to_string(entry_index) + ": unknown staff kind '" +
                                 std::string(kind_text) + "' (expected staff|tab)");
                }
                entry.staves.push_back(common::StaffEntry{*kind});
                if (comma == std::string_view::npos)
                    break;
                kbegin = comma + 1;
            }
        }
        plan.instruments.push_back(std::move(entry));
        ++entry_index;
        if (semi == std::string_view::npos)
            break;
        begin = semi + 1;
    }
    auto normalized = common::row_plan_from_instruments(plan);
    if (!normalized) {
        return error(normalized.error().message);
    }
    return normalized.take();
}

common::Result<WriteTrackSelection> parse_write_tracks(std::string_view text) {
    const auto tracks_error = [](std::string message) {
        return make_error(ErrorCode::kInputError, "invalid --write-tracks: " + std::move(message));
    };
    if (text.empty()) {
        return tracks_error("must not be empty (target|all|<TrackId,...>)");
    }
    WriteTrackSelection selection;
    if (text == "target") {
        selection.mode = WriteTracksMode::kTarget;
        return selection;
    }
    if (text == "all") {
        selection.mode = WriteTracksMode::kAll;
        return selection;
    }
    selection.mode = WriteTracksMode::kIds;
    std::size_t begin = 0;
    while (begin <= text.size()) {
        const std::size_t comma = text.find(',', begin);
        const std::string_view id = text.substr(
            begin, comma == std::string_view::npos ? std::string_view::npos : comma - begin);
        if (id.empty()) {
            return tracks_error("empty track id (check ',' placement)");
        }
        if (!valid_track_id(id)) {
            return tracks_error("invalid track id '" + std::string(id) +
                                "' (printable ASCII without space or , ; : @ *)");
        }
        if (id == "target" || id == "all") {
            return tracks_error("track id '" + std::string(id) +
                                "' is a keyword in --write-tracks; use target/all alone or "
                                "choose another id");
        }
        const std::string name(id);
        for (const std::string& existing : selection.track_ids) {
            if (existing == name) {
                return tracks_error("duplicate track id '" + name + "'");
            }
        }
        selection.track_ids.push_back(name);
        if (comma == std::string_view::npos)
            break;
        begin = comma + 1;
    }
    return selection;
}

} // namespace aiaomr::cli
