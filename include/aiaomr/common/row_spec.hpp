#pragma once

// 行声明/行计划公共值类型（plan 20261222 §3.1-3.2）。
// CLI --rows 与 recognition 行检测产出同型 RowPlan；purify 只消费一份有效 RowPlan。
// 目标 `*` 只表达显式目标；默认目标（TAB 上方最近 kept bass / 无 TAB 唯一 kept
// bass）由下游按结构判定。
// `~` 行 disposition=kDrop：参与布局/匹配/归属/切割，切完后才丢弃（不进 measure/track/writers）。

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/instrument.hpp"

namespace aiaomr::common {

enum class RowDisposition { kKeep, kDrop };

using TrackId = std::string;

// 每 system 行数上限（新 grammar/RowPlan；legacy flat rows 仍按旧 kMaxRows=8 校验）。
inline constexpr std::size_t kMaxRowsPerSystem = 16;

struct RowSpec {
    RowKind kind{RowKind::kStaff};
    Instrument instrument{Instrument::kUnknown};
    std::optional<TrackId> track; // 显式 @track；空=按 §3.2 默认分轨
    RowDisposition disposition{RowDisposition::kKeep};
    bool target{false}; // 仅显式 `*`；每 pattern 最多一个，必须 kept staff
    // 显式移调覆盖（other/sax/未知变体必须给）；空=查 §3.2 表。unknown 不可作为可写轨。
    std::optional<int> transpose_semitones;

    bool operator==(const RowSpec&) const = default;
};

// 页/页内 system 序号（1 起）；仅 CLI `@p.s:` 绑定给出。未绑定的 pattern 由匹配逻辑按
// 行数 + kind 序列 + 块类型证据匹配。
struct SystemBinding {
    int page{0};
    int system{0};

    bool operator==(const SystemBinding&) const = default;
};

struct SystemRowPattern {
    std::vector<RowSpec> rows;
    std::optional<SystemBinding> binding;

    bool operator==(const SystemRowPattern&) const = default;
};

struct RowPlan {
    std::vector<SystemRowPattern> patterns;

    bool operator==(const RowPlan&) const = default;
};

inline std::string_view row_disposition_name(RowDisposition disposition) {
    return disposition == RowDisposition::kDrop ? "drop" : "keep";
}

inline std::optional<RowDisposition> parse_row_disposition(std::string_view name) {
    if (name == "keep")
        return RowDisposition::kKeep;
    if (name == "drop")
        return RowDisposition::kDrop;
    return std::nullopt;
}

inline std::optional<RowKind> parse_row_kind(std::string_view name) {
    if (name == "staff")
        return RowKind::kStaff;
    if (name == "tab")
        return RowKind::kTab;
    if (name == "number")
        return RowKind::kNumber;
    return std::nullopt;
}

namespace row_spec_detail {

inline Error row_plan_error(std::string message) {
    return make_error(ErrorCode::kInputError, std::move(message));
}

inline Result<std::string> required_string(const Json& json, const char* key) {
    if (!json.contains(key) || !json[key].is_string()) {
        return row_plan_error(std::string("row plan: missing string field '") + key + "'");
    }
    return json[key].get<std::string>();
}

} // namespace row_spec_detail

// 行计划 JSON（profile/cache 共用；schema 见 schemas/recognition/profile.schema.json）。
// 固定字段：kind/instrument/disposition/target；track/transpose_semitones/binding 仅在设置时输出。
inline Json row_spec_to_json(const RowSpec& row) {
    Json json;
    json["kind"] = std::string(row_kind_name(row.kind));
    json["instrument"] = std::string(instrument_name(row.instrument));
    json["disposition"] = std::string(row_disposition_name(row.disposition));
    json["target"] = row.target;
    if (row.track.has_value()) {
        json["track"] = *row.track;
    }
    if (row.transpose_semitones.has_value()) {
        json["transpose_semitones"] = *row.transpose_semitones;
    }
    return json;
}

inline Json row_plan_to_json(const RowPlan& plan) {
    Json patterns = Json::array();
    for (const SystemRowPattern& pattern : plan.patterns) {
        Json rows = Json::array();
        for (const RowSpec& row : pattern.rows) {
            rows.push_back(row_spec_to_json(row));
        }
        Json entry;
        entry["rows"] = std::move(rows);
        if (pattern.binding.has_value()) {
            entry["binding"] =
                Json{{"page", pattern.binding->page}, {"system", pattern.binding->system}};
        }
        patterns.push_back(std::move(entry));
    }
    return Json{{"patterns", std::move(patterns)}};
}

inline Result<RowSpec> row_spec_from_json(const Json& json) {
    using namespace row_spec_detail;
    if (!json.is_object()) {
        return row_plan_error("row plan: row must be an object");
    }
    auto kind_name = required_string(json, "kind");
    if (!kind_name)
        return kind_name.error();
    const auto kind = parse_row_kind(kind_name.value());
    if (!kind.has_value()) {
        return row_plan_error("row plan: unknown row kind '" + kind_name.value() + "'");
    }
    RowSpec row;
    row.kind = *kind;
    if (json.contains("instrument")) {
        if (!json["instrument"].is_string()) {
            return row_plan_error("row plan: field 'instrument' must be a string");
        }
        const auto instrument = parse_instrument(json["instrument"].get<std::string>());
        if (!instrument.has_value()) {
            return row_plan_error("row plan: unknown instrument '" +
                                  json["instrument"].get<std::string>() + "'");
        }
        row.instrument = *instrument;
    }
    if (json.contains("track")) {
        if (!json["track"].is_string() || json["track"].get<std::string>().empty()) {
            return row_plan_error("row plan: field 'track' must be a non-empty string");
        }
        row.track = json["track"].get<std::string>();
    }
    if (json.contains("disposition")) {
        if (!json["disposition"].is_string()) {
            return row_plan_error("row plan: field 'disposition' must be a string");
        }
        const auto disposition = parse_row_disposition(json["disposition"].get<std::string>());
        if (!disposition.has_value()) {
            return row_plan_error("row plan: field 'disposition' must be keep|drop");
        }
        row.disposition = *disposition;
    }
    if (json.contains("target")) {
        if (!json["target"].is_boolean()) {
            return row_plan_error("row plan: field 'target' must be a boolean");
        }
        row.target = json["target"].get<bool>();
    }
    if (json.contains("transpose_semitones")) {
        if (!json["transpose_semitones"].is_number_integer()) {
            return row_plan_error("row plan: field 'transpose_semitones' must be an integer");
        }
        row.transpose_semitones = json["transpose_semitones"].get<int>();
    }
    return row;
}

// 形状校验（外部 JSON/CLI 计划边界）：pattern 非空、每 system ≤16 行；binding 1 起且不重复；
// 每 pattern 最多一个 target，且必须在 kept staff 行；未设 track 时不得为空串。
inline Result<void> validate_row_plan(const RowPlan& plan) {
    using namespace row_spec_detail;
    std::vector<SystemBinding> bindings;
    for (std::size_t index = 0; index < plan.patterns.size(); ++index) {
        const SystemRowPattern& pattern = plan.patterns[index];
        const std::string where = "row plan pattern " + std::to_string(index);
        if (pattern.rows.empty()) {
            return row_plan_error(where + ": must contain at least one row");
        }
        if (pattern.rows.size() > kMaxRowsPerSystem) {
            return row_plan_error(where + ": has " + std::to_string(pattern.rows.size()) +
                                  " rows (max " + std::to_string(kMaxRowsPerSystem) + ")");
        }
        if (pattern.binding.has_value()) {
            if (pattern.binding->page <= 0 || pattern.binding->system <= 0) {
                return row_plan_error(where + ": binding page/system must be 1-based");
            }
            for (const SystemBinding& existing : bindings) {
                if (existing == *pattern.binding) {
                    return row_plan_error(where + ": duplicate binding page " +
                                          std::to_string(existing.page) + " system " +
                                          std::to_string(existing.system));
                }
            }
            bindings.push_back(*pattern.binding);
        }
        int target_count = 0;
        for (std::size_t row_index = 0; row_index < pattern.rows.size(); ++row_index) {
            const RowSpec& row = pattern.rows[row_index];
            const std::string row_where = where + " row " + std::to_string(row_index);
            if (row.track.has_value() && row.track->empty()) {
                return row_plan_error(row_where + ": track id must not be empty");
            }
            if (!row.target)
                continue;
            ++target_count;
            if (row.kind != RowKind::kStaff || row.disposition != RowDisposition::kKeep) {
                return row_plan_error(row_where + ": target '*' must be on a kept staff row");
            }
            if (target_count > 1) {
                return row_plan_error(where + ": at most one target '*' is allowed");
            }
        }
    }
    return Result<void>{};
}

inline Result<RowPlan> row_plan_from_json(const Json& json) {
    using namespace row_spec_detail;
    if (!json.is_object()) {
        return row_plan_error("row plan: must be an object");
    }
    if (!json.contains("patterns") || !json["patterns"].is_array()) {
        return row_plan_error("row plan: missing array field 'patterns'");
    }
    RowPlan plan;
    for (const Json& entry : json["patterns"]) {
        if (!entry.is_object()) {
            return row_plan_error("row plan: each pattern must be an object");
        }
        if (!entry.contains("rows") || !entry["rows"].is_array()) {
            return row_plan_error("row plan: each pattern needs an array 'rows'");
        }
        SystemRowPattern pattern;
        for (const Json& row_json : entry["rows"]) {
            auto row = row_spec_from_json(row_json);
            if (!row)
                return row.error();
            pattern.rows.push_back(row.take());
        }
        if (entry.contains("binding") && !entry["binding"].is_null()) {
            if (!entry["binding"].is_object()) {
                return row_plan_error("row plan: 'binding' must be an object");
            }
            const Json& binding = entry["binding"];
            if (!binding.contains("page") || !binding["page"].is_number_integer() ||
                !binding.contains("system") || !binding["system"].is_number_integer()) {
                return row_plan_error("row plan: binding needs integer 'page' and 'system'");
            }
            pattern.binding =
                SystemBinding{binding["page"].get<int>(), binding["system"].get<int>()};
        }
        plan.patterns.push_back(std::move(pattern));
    }
    if (auto valid = validate_row_plan(plan); !valid) {
        return valid.error();
    }
    return plan;
}

// 旧 flat `rows` 兼容投影：取首个 pattern 的全部 kind（含 kDrop，供 T13/T14 布局/切割前消费）。
inline std::vector<RowKind> legacy_rows(const RowPlan& plan) {
    std::vector<RowKind> rows;
    if (plan.patterns.empty())
        return rows;
    for (const RowSpec& row : plan.patterns.front().rows) {
        rows.push_back(row.kind);
    }
    return rows;
}

// 旧 rows 列表 → 单个未绑定 pattern（keep/unknown/无显式目标）。
inline RowPlan row_plan_from_kinds(const std::vector<RowKind>& rows) {
    RowPlan plan;
    if (rows.empty())
        return plan;
    SystemRowPattern pattern;
    for (const RowKind kind : rows) {
        RowSpec row;
        row.kind = kind;
        pattern.rows.push_back(std::move(row));
    }
    plan.patterns.push_back(std::move(pattern));
    return plan;
}

// 默认分轨结果（§3.2）：Track 顺序按首次出现自上而下；row_indices 是 pattern.rows 下标，
// 其在 vector 中的位置即 staff 0/1…。instrument/transpose 已解析为有效值。
struct TrackLayout {
    struct Track {
        TrackId id;
        Instrument instrument{Instrument::kUnknown};
        int transpose_semitones{0};
        std::vector<std::size_t> row_indices;
    };
    std::vector<Track> tracks;
};

// 按 §3.2 默认分轨：显式 @track 优先且同 id 必须同乐器/移调；无显式 id 时每个可解析乐器
// 一轨，仅 keys/piano 的相邻两行可合为一轨；同乐器隐式重复/非相邻/超两行或与显式轨混用
// → 歧义报错（不自动合并）。kDrop/kTab/kNumber 不参与分轨（number 只是号行标记）；
// kept staff 的 unknown/unpitched 报错。
// 显式 `*` 且省略 instrument 的目标行按默认 bass 处理；隐式目标需调用方先补默认 bass。
inline Result<TrackLayout> resolve_track_layout(const SystemRowPattern& pattern) {
    using namespace row_spec_detail;
    TrackLayout layout;
    struct PendingRow {
        std::size_t index{0};
        Instrument instrument{Instrument::kUnknown};
        int transpose{0};
    };
    std::vector<PendingRow> implicit_rows;
    for (std::size_t index = 0; index < pattern.rows.size(); ++index) {
        const RowSpec& row = pattern.rows[index];
        if (row.disposition == RowDisposition::kDrop || row.kind == RowKind::kTab ||
            row.kind == RowKind::kNumber) {
            continue;
        }
        Instrument instrument = row.instrument;
        if (instrument == Instrument::kUnknown && row.target)
            instrument = Instrument::kBass;
        if (instrument == Instrument::kUnknown) {
            return row_plan_error("row " + std::to_string(index) +
                                  ": kept staff row has unknown instrument; mark it ~ or give "
                                  ":instrument");
        }
        if (!instrument_is_pitched(instrument)) {
            return row_plan_error("row " + std::to_string(index) + ": instrument '" +
                                  std::string(instrument_name(instrument)) +
                                  "' is unpitched; only ~ rows are allowed");
        }
        const auto transpose = resolve_transpose_semitones(instrument, row.transpose_semitones);
        if (!transpose.has_value()) {
            return row_plan_error("row " + std::to_string(index) + ": instrument '" +
                                  std::string(instrument_name(instrument)) +
                                  "' requires an explicit transpose_semitones");
        }
        if (row.track.has_value()) {
            TrackLayout::Track* existing = nullptr;
            for (TrackLayout::Track& track : layout.tracks) {
                if (track.id == *row.track) {
                    existing = &track;
                    break;
                }
            }
            if (existing != nullptr) {
                if (existing->instrument != instrument ||
                    existing->transpose_semitones != *transpose) {
                    return row_plan_error("track '" + *row.track +
                                          "' has conflicting instrument/transposition");
                }
                existing->row_indices.push_back(index);
            } else {
                TrackLayout::Track track;
                track.id = *row.track;
                track.instrument = instrument;
                track.transpose_semitones = *transpose;
                track.row_indices.push_back(index);
                layout.tracks.push_back(std::move(track));
            }
            continue;
        }
        implicit_rows.push_back(PendingRow{index, instrument, *transpose});
    }

    struct Group {
        Instrument instrument{Instrument::kUnknown};
        int transpose{0};
        std::vector<std::size_t> indices;
    };
    std::vector<Group> groups;
    for (const PendingRow& pending : implicit_rows) {
        Group* group = nullptr;
        for (Group& candidate : groups) {
            if (candidate.instrument == pending.instrument) {
                group = &candidate;
                break;
            }
        }
        if (group != nullptr) {
            if (group->transpose != pending.transpose) {
                return row_plan_error("instrument '" +
                                      std::string(instrument_name(pending.instrument)) +
                                      "' has implicit rows with conflicting explicit transpose");
            }
            group->indices.push_back(pending.index);
        } else {
            groups.push_back(Group{pending.instrument, pending.transpose, {pending.index}});
        }
    }

    std::vector<std::size_t> staff_order;
    for (std::size_t index = 0; index < pattern.rows.size(); ++index) {
        const RowSpec& row = pattern.rows[index];
        if (row.kind == RowKind::kStaff && row.disposition == RowDisposition::kKeep) {
            staff_order.push_back(index);
        }
    }
    const auto staff_position = [&staff_order](std::size_t row_index) -> std::size_t {
        for (std::size_t position = 0; position < staff_order.size(); ++position) {
            if (staff_order[position] == row_index)
                return position;
        }
        return staff_order.size();
    };

    std::vector<TrackLayout::Track> auto_tracks;
    for (const Group& group : groups) {
        const std::string name(instrument_name(group.instrument));
        for (const TrackLayout::Track& track : layout.tracks) {
            if (track.instrument == group.instrument) {
                return row_plan_error("instrument '" + name +
                                      "' has both explicit @track and implicit staff rows; give "
                                      "every kept row of it an explicit @track");
            }
            if (track.id == name) {
                return row_plan_error(
                    "default track id '" + name +
                    "' conflicts with an explicit @track; choose another track id");
            }
        }
        const bool merges_pair =
            group.instrument == Instrument::kKeys || group.instrument == Instrument::kPiano;
        if (group.indices.size() > 1) {
            if (!merges_pair) {
                return row_plan_error("instrument '" + name + "' appears in " +
                                      std::to_string(group.indices.size()) +
                                      " staff rows; give explicit @track ids");
            }
            if (group.indices.size() > 2) {
                return row_plan_error("instrument '" + name + "' appears in " +
                                      std::to_string(group.indices.size()) +
                                      " staff rows; only an adjacent pair may share one track");
            }
            if (staff_position(group.indices[0]) + 1 != staff_position(group.indices[1])) {
                return row_plan_error("instrument '" + name +
                                      "' rows are not adjacent; give explicit @track ids");
            }
        }
        TrackLayout::Track track;
        track.id = name;
        track.instrument = group.instrument;
        track.transpose_semitones = group.transpose;
        track.row_indices = group.indices;
        auto_tracks.push_back(std::move(track));
    }
    for (TrackLayout::Track& track : auto_tracks) {
        layout.tracks.push_back(std::move(track));
    }
    std::sort(layout.tracks.begin(), layout.tracks.end(),
              [](const TrackLayout::Track& a, const TrackLayout::Track& b) {
                  return a.row_indices.front() < b.row_indices.front();
              });
    return layout;
}

} // namespace aiaomr::common
