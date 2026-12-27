#include "internal.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// 收口 meta：首系统谱号/调号 + 变化点、多小节休止表，以及 V 重排 warning 摘要。
// 拍号传播在 marks.cpp，序列化在 json.cpp。

namespace aiaomr::skeleton::detail {

// 全局 meta：首系统值 + 变化点；缺印不等于变化（只在 explicit 且不同时记变化）。
// 先清空自己派生的字段：窗口间可重复调用（静默刷新），最终 finish 再带 warning 跑一次。
void finalize_meta(SkeletonResult& result, const std::vector<detail::HeaderRef>& headers,
                   bool emit_warnings) {
    result.meta.clef = Clef::kUnknown;
    result.meta.clef_changes.clear();
    result.meta.key.reset();
    result.meta.key_changes.clear();
    result.meta.multi_rests.clear();
    bool have_clef = false;
    Clef clef = Clef::kUnknown;
    bool have_key = false;
    bool have_any_key_evidence = false;
    KeySignature key;
    for (const HeaderRef& ref : headers) {
        const detail::RowHeader& header = ref.header.first_staff_row();
        if (header.clef_explicit && header.clef != Clef::kUnknown) {
            if (!have_clef) {
                clef = header.clef;
                have_clef = true;
                result.meta.clef = clef;
            } else if (header.clef != clef) {
                result.meta.clef_changes.push_back({ref.measure, header.clef});
                clef = header.clef;
            }
        }
        if (header.key_explicit) {
            if (!have_any_key_evidence) {
                have_any_key_evidence = true;
                have_key = true;
                key = KeySignature{ref.measure, header.key_fifths, header.key_major};
                if (ref.measure <= 1) {
                    result.meta.key = key;
                } else {
                    // 第一个可读调号不在开头：开头仍是 C 大调，而它是中途变化，不能把它当全曲
                    // 初始调号（否则前 62 小节的 B 全被降成 Bb）。
                    result.meta.key = KeySignature{1, 0, true};
                    result.meta.key_changes.push_back(key);
                }
            } else if (header.key_fifths != key.fifths || header.key_major != key.major) {
                key = KeySignature{ref.measure, header.key_fifths, header.key_major};
                result.meta.key_changes.push_back(key);
            }
        } else if (have_any_key_evidence && key.fifths != 0) {
            // 后续 system 没印调号、而当前生效调号非 C：调号已回到 C。缺印本身不改变
            // 初始 C；只在已经见过调号且当前非零时才记回退，避免把“读没读到”当变化。
            key = KeySignature{ref.measure, 0, true};
            result.meta.key_changes.push_back(key);
        }
    }
    const bool have_time = !result.meta.time_signatures.empty();
    if (emit_warnings && !have_clef) {
        result.warnings.push_back({"clef_unknown", "system header clef not read", std::nullopt});
    }
    if (emit_warnings && !have_key) {
        result.warnings.push_back({"key_unknown", "system header key not read", std::nullopt});
    }
    if (emit_warnings && !have_time) {
        result.warnings.push_back({"time_unknown", "system header time not read", std::nullopt});
    }
    // 多小节休止：只记录有计数字形的格；first_measure 用印刷号（无则显示格号）。
    for (const MeasureCrop& measure : result.measures) {
        if (measure.multi_rest_count > 1) {
            result.meta.multi_rests.push_back(
                {measure.printed > 0 ? measure.printed : measure.index, measure.multi_rest_count});
        }
    }
}

namespace {

// T21 约定：SignatureGlyph 的 confidence 1.0 = 已读出（含 ♮ 抵消后的已知 fifths=0），
// 0.4 = 几何命中但读数不确定；只有 >= 0.5 才参与变化。这是置信度语义判别，不是检测阈值。
constexpr double kKnownGlyphMinConfidence = 0.5;

struct EffectiveValue {
    Clef clef{Clef::kUnknown};
    std::optional<KeySignature> key;
};

bool same_key(const KeySignature& left, const KeySignature& right) {
    return left.fifths == right.fifths && left.major == right.major;
}

bool valid_fifths(int fifths) {
    return fifths >= -7 && fifths <= 7;
}

struct StaffState {
    std::optional<Clef> initial_clef;
    std::optional<KeySignature> initial_key;
    Clef clef{Clef::kUnknown};
    std::optional<KeySignature> key;
    std::vector<ClefChange> clef_changes;
    std::vector<KeySignature> key_changes;
    std::map<int, EffectiveValue> effective; // 显示格 index → 该 staff 在场时的生效值

    EffectiveValue snapshot() const {
        return EffectiveValue{clef, key};
    }

    // 首个已知值 = 初始（不是 change）；后续与生效值不同才记变化。
    void apply_clef(int measure, Clef value) {
        if (value == Clef::kUnknown) {
            return;
        }
        if (clef == Clef::kUnknown) {
            clef = value;
            if (!initial_clef.has_value()) {
                initial_clef = value;
            }
            return;
        }
        if (clef == value) {
            return;
        }
        clef = value;
        if (!clef_changes.empty() && clef_changes.back().measure == measure) {
            const Clef previous = clef_changes.size() >= 2
                                      ? clef_changes[clef_changes.size() - 2].clef
                                      : initial_clef.value_or(Clef::kUnknown);
            if (previous == value) {
                clef_changes.pop_back();
            } else {
                clef_changes.back().clef = value;
            }
            return;
        }
        clef_changes.push_back({measure, value});
    }

    void apply_key(int measure, int fifths, bool major) {
        if (!valid_fifths(fifths)) {
            return;
        }
        const KeySignature value{measure, fifths, major};
        if (!key.has_value()) {
            key = value;
            if (!initial_key.has_value()) {
                initial_key = value;
            }
            return;
        }
        if (same_key(*key, value)) {
            return;
        }
        key = value;
        if (!key_changes.empty() && key_changes.back().measure == measure) {
            const KeySignature previous =
                key_changes.size() >= 2 ? key_changes[key_changes.size() - 2]
                                        : initial_key.value_or(KeySignature{measure, 0, true});
            if (same_key(previous, value)) {
                key_changes.pop_back();
            } else {
                key_changes.back() = value;
            }
            return;
        }
        key_changes.push_back(value);
    }

    // 无小节系统（裁片全空）：只补初始值，不产生无 measure 的变化。
    void seed_clef(Clef value) {
        if (clef == Clef::kUnknown && value != Clef::kUnknown) {
            clef = value;
            if (!initial_clef.has_value()) {
                initial_clef = value;
            }
        }
    }
    void seed_key(int fifths, bool major) {
        if (!key.has_value() && valid_fifths(fifths)) {
            key = KeySignature{0, fifths, major};
            if (!initial_key.has_value()) {
                initial_key = key;
            }
        }
    }
};

struct TrackBuilder {
    common::TrackId id;
    std::vector<std::optional<StaffState>> staves; // 下标 = staff
};

struct Collection {
    std::vector<TrackBuilder> tracks;

    StaffState& ensure(const common::TrackId& track, int staff) {
        for (TrackBuilder& builder : tracks) {
            if (builder.id == track) {
                if (static_cast<int>(builder.staves.size()) <= staff) {
                    builder.staves.resize(static_cast<std::size_t>(staff) + 1);
                }
                if (!builder.staves[static_cast<std::size_t>(staff)].has_value()) {
                    builder.staves[static_cast<std::size_t>(staff)].emplace();
                }
                return *builder.staves[static_cast<std::size_t>(staff)];
            }
        }
        TrackBuilder builder;
        builder.id = track;
        builder.staves.resize(static_cast<std::size_t>(staff) + 1);
        builder.staves[static_cast<std::size_t>(staff)].emplace();
        tracks.push_back(std::move(builder));
        return *tracks.back().staves[static_cast<std::size_t>(staff)];
    }
};

bool staff_row(const SystemRow& row) {
    return row.kind == RowKind::kStaff && !row.track.empty() && row.staff >= 0;
}

void set_effective_row(SystemRow& row, const EffectiveValue& value) {
    row.clef = value.clef;
    row.clef_explicit = value.clef != Clef::kUnknown;
    row.key_fifths = value.key.has_value() ? value.key->fifths : 0;
    row.key_explicit = value.key.has_value();
}

void set_effective_row(MeasureRow& row, const EffectiveValue& value) {
    row.clef = value.clef;
    row.clef_explicit = value.clef != Clef::kUnknown;
    row.key_fifths = value.key.has_value() ? value.key->fifths : 0;
    row.key_explicit = value.key.has_value();
}

Clef global_clef_at(const ScoreMeta& meta, int display) {
    Clef clef = meta.clef;
    for (const ClefChange& change : meta.clef_changes) {
        if (change.measure > 0 && change.measure <= display) {
            clef = change.clef;
        }
    }
    return clef;
}

std::optional<KeySignature> global_key_at(const ScoreMeta& meta, int display) {
    std::optional<KeySignature> key = meta.key;
    for (const KeySignature& change : meta.key_changes) {
        if (change.measure > 0 && change.measure <= display) {
            key = change;
        }
    }
    return key;
}

// legacy 单 staff+TAB（无 MeasureRow）：全局 meta 仍是该目标轨的有效曲线；按全局曲线
// 合成 meta.tracks 与 SystemRow 生效值，旧目标路径/字节不变。
void legacy_effective_meta(SkeletonResult& result) {
    ScoreMeta& meta = result.meta;
    const common::TrackId track_id = meta.target_track.value_or(std::string{"bass"});
    const int staff_index = std::max(0, meta.target_staff.value_or(0));
    TrackMeta track;
    track.track = track_id;
    StaffMeta staff;
    staff.staff = staff_index;
    staff.clef = meta.clef;
    staff.key = meta.key;
    staff.clef_changes = meta.clef_changes;
    staff.key_changes = meta.key_changes;
    track.staves.push_back(std::move(staff));
    meta.tracks.clear();
    meta.tracks.push_back(std::move(track));

    std::map<int, int> first_measure_by_system;
    for (const MeasureCrop& crop : result.measures) {
        if (first_measure_by_system.count(crop.system) == 0) {
            first_measure_by_system[crop.system] = crop.index;
        }
    }
    for (SystemLayout& system : meta.systems) {
        const auto it = first_measure_by_system.find(system.index);
        if (it == first_measure_by_system.end()) {
            continue;
        }
        const EffectiveValue value{global_clef_at(meta, it->second),
                                   global_key_at(meta, it->second)};
        for (SystemRow& row : system.rows) {
            if (!staff_row(row) || row.track != track_id || row.staff != staff_index) {
                continue;
            }
            set_effective_row(row, value);
        }
    }
}

} // namespace

void propagate_effective_meta(SkeletonResult& result,
                              const std::vector<SignatureGlyph>& mid_measure_glyphs) {
    bool any_measure_rows = false;
    for (const MeasureCrop& crop : result.measures) {
        if (!crop.rows.empty()) {
            any_measure_rows = true;
            break;
        }
    }
    if (!any_measure_rows) {
        legacy_effective_meta(result);
        return;
    }

    // 1) 轨道/ staff 顺序：按 system 内行首次出现自上而下；只收 kept staff 行。
    Collection collection;
    std::map<std::pair<common::TrackId, int>, StaffState*> states;
    for (const SystemLayout& system : result.meta.systems) {
        for (const SystemRow& row : system.rows) {
            if (!staff_row(row)) {
                continue;
            }
            collection.ensure(row.track, row.staff);
        }
    }
    for (TrackBuilder& builder : collection.tracks) {
        for (std::size_t staff = 0; staff < builder.staves.size(); ++staff) {
            if (builder.staves[staff].has_value()) {
                states[{builder.id, static_cast<int>(staff)}] = &*builder.staves[staff];
            }
        }
    }

    // 2) 显示格 → system / MeasureCrop；已知变化字形按 measure 分组（保持行内 x 序）。
    std::map<int, const SystemLayout*> system_by_index;
    for (const SystemLayout& system : result.meta.systems) {
        system_by_index[system.index] = &system;
    }
    std::map<int, std::vector<int>> measures_by_system;
    std::map<int, MeasureCrop*> crop_by_index;
    for (MeasureCrop& crop : result.measures) {
        measures_by_system[crop.system].push_back(crop.index);
        crop_by_index[crop.index] = &crop;
    }
    std::map<int, std::vector<const SignatureGlyph*>> glyphs_by_measure;
    for (const SignatureGlyph& glyph : mid_measure_glyphs) {
        if (glyph.measure <= 0 || glyph.confidence < kKnownGlyphMinConfidence) {
            continue;
        }
        if (glyph.kind != SignatureKind::kClef && glyph.kind != SignatureKind::kKey) {
            continue;
        }
        glyphs_by_measure[glyph.measure].push_back(&glyph);
    }
    for (auto& [measure, glyphs] : glyphs_by_measure) {
        std::stable_sort(glyphs.begin(), glyphs.end(),
                         [](const SignatureGlyph* left, const SignatureGlyph* right) {
                             return left->box.x < right->box.x;
                         });
    }

    // 3) 逐 system（= 显示格顺序）传播 header 初始证据 + 系统内变化字形。
    for (SystemLayout& system : result.meta.systems) {
        const auto measures_it = measures_by_system.find(system.index);
        const bool has_measures =
            measures_it != measures_by_system.end() && !measures_it->second.empty();
        if (!has_measures) {
            for (const SystemRow& row : system.rows) {
                if (!staff_row(row)) {
                    continue;
                }
                StaffState& state = *states.at({row.track, row.staff});
                if (row.clef_explicit) {
                    state.seed_clef(row.clef);
                }
                if (row.key_explicit) {
                    state.seed_key(row.key_fifths, true);
                }
            }
            continue;
        }
        const int first_measure = measures_it->second.front();
        // 系统首显示格：header 证据（仅 explicit 且已知才更新；未知不猜）。
        for (const SystemRow& row : system.rows) {
            if (!staff_row(row)) {
                continue;
            }
            StaffState& state = *states.at({row.track, row.staff});
            if (row.clef_explicit) {
                state.apply_clef(first_measure, row.clef);
            }
            if (row.key_explicit) {
                state.apply_key(first_measure, row.key_fifths, true);
            }
        }
        for (const int measure : measures_it->second) {
            const auto glyphs_it = glyphs_by_measure.find(measure);
            if (glyphs_it != glyphs_by_measure.end()) {
                for (const SignatureGlyph* glyph : glyphs_it->second) {
                    if (glyph->row_index < 0 ||
                        static_cast<std::size_t>(glyph->row_index) >= system.rows.size()) {
                        continue;
                    }
                    const SystemRow& row = system.rows[static_cast<std::size_t>(glyph->row_index)];
                    if (!staff_row(row)) {
                        continue;
                    }
                    StaffState& state = *states.at({row.track, row.staff});
                    if (glyph->kind == SignatureKind::kClef) {
                        state.apply_clef(measure, glyph->clef);
                    } else {
                        state.apply_key(measure, glyph->fifths, true);
                    }
                }
            }
            for (const SystemRow& row : system.rows) {
                if (!staff_row(row)) {
                    continue;
                }
                states.at({row.track, row.staff})->effective[measure] =
                    states.at({row.track, row.staff})->snapshot();
            }
            const auto crop_it = crop_by_index.find(measure);
            if (crop_it == crop_by_index.end()) {
                continue;
            }
            for (MeasureRow& row : crop_it->second->rows) {
                if (row.kind != RowKind::kStaff || row.track.empty() || row.staff < 0) {
                    continue;
                }
                const auto state_it = states.find({row.track, row.staff});
                if (state_it == states.end()) {
                    continue;
                }
                const auto value_it = state_it->second->effective.find(measure);
                if (value_it != state_it->second->effective.end()) {
                    set_effective_row(row, value_it->second);
                }
            }
        }
        // SystemRow 生效值 = 本系统首显示格（含该格系统内变化）的生效值。
        for (SystemRow& row : system.rows) {
            if (!staff_row(row)) {
                continue;
            }
            StaffState& state = *states.at({row.track, row.staff});
            const auto value_it = state.effective.find(first_measure);
            if (value_it != state.effective.end()) {
                set_effective_row(row, value_it->second);
            }
        }
    }

    // 4) meta.tracks：初始值 = 首个已知生效值；changes 为纯变化（显示格 index）。
    result.meta.tracks.clear();
    for (const TrackBuilder& builder : collection.tracks) {
        TrackMeta track;
        track.track = builder.id;
        for (std::size_t staff = 0; staff < builder.staves.size(); ++staff) {
            if (!builder.staves[staff].has_value()) {
                continue;
            }
            const StaffState& state = *builder.staves[staff];
            StaffMeta meta;
            meta.staff = static_cast<int>(staff);
            meta.clef = state.initial_clef.value_or(Clef::kUnknown);
            meta.key = state.initial_key;
            meta.clef_changes = state.clef_changes;
            meta.key_changes = state.key_changes;
            track.staves.push_back(std::move(meta));
        }
        if (!track.staves.empty()) {
            result.meta.tracks.push_back(std::move(track));
        }
    }
}

// SystemRow 的原始 header 证据：只在 system 首次出现时记录（新窗口追加系统时补记）；
// propagate_effective_meta 会回写生效值，重复刷新前必须先恢复原证据。
void capture_system_evidence(const SkeletonResult& result,
                             std::vector<std::vector<SystemRowEvidence>>& evidence) {
    while (evidence.size() < result.meta.systems.size()) {
        const SystemLayout& system = result.meta.systems[evidence.size()];
        std::vector<SystemRowEvidence> rows;
        rows.reserve(system.rows.size());
        for (const SystemRow& row : system.rows) {
            rows.push_back(SystemRowEvidence{row.kind, row.track, row.staff, row.clef,
                                             row.clef_explicit, row.key_fifths, row.key_explicit});
        }
        evidence.push_back(std::move(rows));
    }
}

void restore_system_evidence(SkeletonResult& result,
                             const std::vector<std::vector<SystemRowEvidence>>& evidence) {
    const std::size_t systems = std::min(result.meta.systems.size(), evidence.size());
    for (std::size_t index = 0; index < systems; ++index) {
        SystemLayout& system = result.meta.systems[index];
        const std::vector<SystemRowEvidence>& rows = evidence[index];
        const std::size_t count = std::min(system.rows.size(), rows.size());
        for (std::size_t row_index = 0; row_index < count; ++row_index) {
            SystemRow& row = system.rows[row_index];
            const SystemRowEvidence& original = rows[row_index];
            row.kind = original.kind;
            row.track = original.track;
            row.staff = original.staff;
            row.clef = original.clef;
            row.clef_explicit = original.clef_explicit;
            row.key_fifths = original.key_fifths;
            row.key_explicit = original.key_explicit;
        }
    }
}

void refresh_derived_meta(SkeletonResult& result, const std::vector<HeaderRef>& headers,
                          const std::vector<SignatureGlyph>& mid_measure_glyphs,
                          std::vector<std::vector<SystemRowEvidence>>& evidence) {
    propagate_time_signatures(result, headers, false);
    finalize_meta(result, headers, false);
    apply_signature_meta_changes(result, mid_measure_glyphs);
    capture_system_evidence(result, evidence);
    restore_system_evidence(result, evidence);
    propagate_effective_meta(result, mid_measure_glyphs);
}

// 重排 warning 摘要：只列发生位置变化的行（orig->new），太多时截断。
std::string reorder_summary(const std::vector<int>& order) {
    std::string message = "systems reordered by printed number:";
    int shown = 0;
    for (std::size_t position = 0; position < order.size(); ++position) {
        const int original = order[position];
        if (original == static_cast<int>(position)) {
            continue;
        }
        if (shown >= 16) {
            message += " ...";
            break;
        }
        message += " orig" + std::to_string(original + 1) + "->new" + std::to_string(position + 1);
        ++shown;
    }
    return message;
}

} // namespace aiaomr::skeleton::detail
