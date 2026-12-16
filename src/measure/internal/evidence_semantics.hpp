#pragma once

// P0-5：Evidence 的 accepted/rejected 语义（跨 staff/rest/audit 共用，内部头）。
// Evidence 公共结构/旧 JSON 字段保持不变（API/序列化兼容）；语义由 kind 显式分类：
//   - 生产者在构造 Evidence 时使用本表常量（staff 符头、rest 证据）；
//   - audit 只把 accepted evidence 的框当作“已解释墨迹”，rejected/diagnostic 不得进 mask；
//   - 未登记 kind 默认 rejected：未来新增拒绝/诊断证据不会静默压低 residual。
// TAB 内容证据（tab_digit/tab_tie/tab_mute/tab_slide）同样按 kind 判定，与 audit 的
// is_tab_content_evidence 同源。

#include <string_view>

namespace aiaomr::measure::detail {

// 证据对墨迹解释的语义：只有 accepted 可用于 symbol mask。
enum class EvidenceDisposition {
    kAccepted,   // 对应已输出符号/已接受候选的墨迹
    kRejected,   // 候选被拒绝（不得当已解释墨迹）
    kDiagnostic, // 仅记录诊断（不得当已解释墨迹）
};

// staff 符头证据（src/measure/staff/symbols/heads.cpp）。
// notehead_score 只对最终存活的救援符头输出（被去重/精修/顶缘过滤淘汰的候选会删掉孤儿分数）。
inline constexpr const char* kEvidenceNoteheadScore = "notehead_score";
inline constexpr const char* kEvidenceNoteheadTopEdge = "notehead_top_edge_fragment";
inline constexpr const char* kEvidenceNoteheadOffStaff = "notehead_off_staff";
inline constexpr const char* kEvidenceNoteheadFlatShape = "notehead_flat_shape";

// rests 证据（src/measure/staff/rest/rests.cpp）：当前全是拒绝/诊断记录。
inline constexpr const char* kEvidenceRestNearNote = "rest_near_note";
inline constexpr const char* kEvidenceRestTimesigGlyph = "rest_timesig_glyph";
inline constexpr const char* kEvidenceMultiRestBar = "multi_rest_bar";
inline constexpr const char* kEvidenceRestShapeUnknown = "rest_shape_unknown";
inline constexpr const char* kEvidenceRestTabOverlap = "rest_tab_overlap";
inline constexpr const char* kEvidenceRestAmbiguousWholeHalf = "rest_ambiguous_whole_half";
inline constexpr const char* kEvidenceFullBarFallback = "full_bar_fallback_crop_center";

// TAB 内容证据（src/measure/api/read_measure.cpp、tab/tab_columns.cpp）。
inline constexpr const char* kEvidenceTabDigit = "tab_digit";
inline constexpr const char* kEvidenceTabTie = "tab_tie";
inline constexpr const char* kEvidenceTabMute = "tab_mute";
inline constexpr const char* kEvidenceTabSlide = "tab_slide";

inline bool is_tab_content_kind(std::string_view kind) {
    return kind == kEvidenceTabDigit || kind == kEvidenceTabTie || kind == kEvidenceTabMute ||
           kind == kEvidenceTabSlide;
}

inline EvidenceDisposition evidence_disposition(std::string_view kind) {
    if (kind == kEvidenceNoteheadScore || is_tab_content_kind(kind)) {
        return EvidenceDisposition::kAccepted;
    }
    if (kind == kEvidenceFullBarFallback) {
        return EvidenceDisposition::kDiagnostic;
    }
    return EvidenceDisposition::kRejected;
}

inline bool evidence_explains_ink(std::string_view kind) {
    return evidence_disposition(kind) == EvidenceDisposition::kAccepted;
}

} // namespace aiaomr::measure::detail
