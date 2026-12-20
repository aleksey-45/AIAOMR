#pragma once

// B1：rest 决策表/证据统一入口（Observation → Decision → Evidence）。
// rests.cpp / rest_template*.cpp 只做观察、候选与装配；具名 guard、检查、模板合并与整小节
// 回退统一在这里一次求值并给出 rule_id/reason/evidence。trace 只保留 B6-2 的 2 条规则，
// 元数据/顺序/字节不变；其余 guard 只进内部 Decision（不写 trace、不新增 JSON 字段），
// B6 预算声明仍在 evidence/trace_json.hpp。只允许 src/measure/staff/ 内 include。

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

#include "aiaomr/measure/api.hpp"
#include "../../internal/evidence_semantics.hpp"
#include "../rest_internal.hpp"
#include "../staff_common.hpp"

namespace aiaomr::measure::detail::rest {

// ---- 保留的 trace 规则（B6-2 仅 2 条）：元数据与旧 trace 逐字一致 ----
enum class RestRule : std::size_t { kTabUnavailable = 0, kExtraHookGate, kCount };

struct RestRuleRow {
    const char* rule_id;
    const char* rule;
    const char* target;
    const char* evidence;
    const char* check_kind;
    double threshold;
};

inline constexpr RestRuleRow kRestRuleRows[static_cast<std::size_t>(RestRule::kCount)] = {
    {"rest.check.tab_unavailable", "TAB abstained -> drop TAB-clear constraint for rest acceptance",
     "rest.glyph", "tab_abstain", "tab_abstain", 0.0},
    {"rest.template.extra_hook_gate",
     "16th/32nd extra hook: accepts_hook gate (coverage>=0.90, precision>=0.66, score>=0.80)",
     "rest.multi_hook", "shape_score_hook_gate", "hook_gate", 0.80},
};

inline DecisionTrace rest_trace(RestRule rule, double score, bool passed, bool accepted,
                                const char* reason, int cell, const common::Rect* box = nullptr) {
    const RestRuleRow& row = kRestRuleRows[static_cast<std::size_t>(rule)];
    DecisionTrace trace;
    trace.rule_id = row.rule_id;
    trace.rule = row.rule;
    trace.scope = "rest";
    trace.target = row.target;
    trace.evidence = row.evidence;
    trace.check_kind = row.check_kind;
    trace.score = score;
    trace.threshold = row.threshold;
    trace.passed = passed;
    trace.accepted = accepted;
    trace.reason = reason;
    trace.cell = cell;
    trace.page = -1;
    if (box != nullptr) {
        trace.box = *box;
    }
    return trace;
}

// TAB abstain → 放弃 TAB-clear 约束（行为在 evaluate_rest_glyph 的 tab_clear gate 内；本函数
// 只写 cell 级 trace 观测：accepted = 是否有休止输出）。
inline std::optional<DecisionTrace> evaluate_tab_unavailable(bool tab_available,
                                                             std::size_t rest_count, int cell) {
    if (tab_available) {
        return std::nullopt;
    }
    const bool accepted = rest_count > 0;
    return rest_trace(RestRule::kTabUnavailable, 0.0, true, accepted,
                      accepted ? "tab_abstain_drop_tab_clear" : "tab_abstain_no_rest_output", cell);
}

// ---- 结构法候选（全/二休止）具名 guard；失败给首个未过 guard 的 rule/reason/evidence ----
constexpr double kMultiRestBarWidthFraction = 0.5;
constexpr double kMultiRestBarMaxHeightDeg = 2.5;
constexpr double kDotNoiseMaxDeg = 0.25;

// whole/half 共用的小矩形结构门：线位 anchor 决定类型（hang/top_line=1 → whole，
// sit/bottom_line=2 → half）。原 RestTypeSpec whole/half 两行相同，值逐项保留；fill 天然
// ≤1，hooks 只允许 0，不再为每种休止展开按类型槽位。
constexpr double kRectMinWidthDeg = 0.8;
constexpr double kRectMaxWidthDeg = 1.6;
constexpr double kRectMinHeightDeg = 0.18;
constexpr double kRectMaxHeightDeg = 0.60;
constexpr double kRectMinFillRatio = 0.82;
constexpr double kRectMinAspectRatio = 1.8;
constexpr double kRectMaxAspectRatio = 8.0;
constexpr double kRectMinAreaDeg2 = 0.10;
constexpr double kRectMaxAreaDeg2 = 0.95;

struct RestGlyphContext {
    bool near_note{false};
    bool timesig_glyph{false};
    bool has_content_box{false};
    double content_width_deg{0.0};
    bool tab_clear{true};
    bool tab_abstain{false}; // TAB 不可用 → 由 decision 决定是否放弃 TAB-clear 约束
};

struct RestGlyphDecision {
    bool accepted{false};
    RestKind kind{RestKind::kUnknown};
    int anchor_line{-1};
    const char* rule_id{""};
    const char* reason{""};
    const char* evidence_kind{""};
    const char* evidence_label{""};
    bool content_box_missing{false};
};

// 结构路径只产出全/二（小矩形族）；四分/八分/十六/三十二由模板路径产出。
inline RestGlyphDecision evaluate_rest_glyph(const Features& f, const RestGlyphContext& ctx,
                                             const RestThresholds& thresholds) {
    RestGlyphDecision d;
    const auto reject = [&d](const char* rule_id, const char* evidence_kind,
                             const char* evidence_label) {
        d.rule_id = rule_id;
        d.reason = *evidence_label != '\0' ? evidence_label : rule_id;
        d.evidence_kind = evidence_kind;
        d.evidence_label = evidence_label;
        return d;
    };
    if (ctx.near_note) {
        return reject("rest.gate.near_note", kEvidenceRestNearNote, "rest_near_note");
    }
    if (ctx.timesig_glyph) {
        return reject("rest.gate.timesig_glyph", kEvidenceRestTimesigGlyph, "timesig_glyph");
    }
    d.content_box_missing = !ctx.has_content_box && f.height_deg <= kMultiRestBarMaxHeightDeg;
    if (ctx.has_content_box && f.width_deg >= kMultiRestBarWidthFraction * ctx.content_width_deg &&
        f.height_deg <= kMultiRestBarMaxHeightDeg) {
        return reject("rest.gate.multi_rest_bar", kEvidenceMultiRestBar, "multi_rest_bar");
    }
    if (f.width_deg < kDotNoiseMaxDeg && f.height_deg < kDotNoiseMaxDeg) {
        return reject("rest.gate.dot_noise", "", "");
    }
    const RestThresholds::Global& g = thresholds.global;
    if (f.width_deg < g.min_width_deg || f.width_deg > g.max_width_deg ||
        f.height_deg < g.min_height_deg || f.height_deg > g.max_height_deg ||
        f.area_deg2 < g.min_area_deg2) {
        return reject("rest.gate.size", kEvidenceRestShapeUnknown, "size_gate");
    }
    // `rest.check.tab_unavailable`：TAB abstain → 放弃 TAB-clear 约束，由本表统一求值；
    // rests.cpp 的 tab_clear 只观察重叠，不再提前返回 true 另做一份判定。
    const bool tab_clear_ok = ctx.tab_clear || ctx.tab_abstain;
    if (!tab_clear_ok) {
        return reject("rest.gate.tab_clear", kEvidenceRestTabOverlap, "rest_tab_overlap");
    }
    const bool rect_family = f.fill >= kRectMinFillRatio && f.aspect >= kRectMinAspectRatio &&
                             f.height_deg >= kRectMinHeightDeg &&
                             f.height_deg <= kRectMaxHeightDeg && f.width_deg >= kRectMinWidthDeg &&
                             f.width_deg <= kRectMaxWidthDeg && f.hooks == 0;
    const bool hang = f.anchor == Features::Anchor::kHang && f.top_line == 1;
    const bool sit = f.anchor == Features::Anchor::kSit && f.bottom_line == 2;
    RestKind kind = RestKind::kUnknown;
    if (rect_family) {
        if (hang) {
            kind = RestKind::kWhole;
        } else if (sit) {
            kind = RestKind::kHalf;
        }
    }
    if (kind == RestKind::kUnknown) {
        return reject("rest.gate.shape", kEvidenceRestShapeUnknown, "rest_shape_unknown");
    }
    if (f.aspect > kRectMaxAspectRatio || f.area_deg2 < kRectMinAreaDeg2 ||
        f.area_deg2 > kRectMaxAreaDeg2) {
        return reject("rest.gate.rect_signature", kEvidenceRestShapeUnknown, "rect_signature");
    }
    d.accepted = true;
    d.kind = kind;
    d.anchor_line = kind == RestKind::kWhole ? f.top_line : f.bottom_line;
    d.rule_id = "rest.gate.accepted";
    d.reason = "rest_accepted";
    return d;
}

// ---- 模板候选合并 guard：同位置同类型替换、重叠阻断、16/32 钩组压制 ----
constexpr double kTemplateOverlapBlockMin = 0.25;
constexpr double kSamePlaceCenterFraction = 0.5;

inline bool same_place_rest(const StaffRest& hit, const StaffRest& existing) {
    if (existing.kind != hit.kind) {
        return false;
    }
    const double existing_center = static_cast<double>(existing.box.x) + existing.box.width / 2.0;
    const double hit_center = static_cast<double>(hit.box.x) + hit.box.width / 2.0;
    const double center_gap =
        std::max(kSamePlaceCenterFraction * std::max(existing.box.width, hit.box.width),
                 static_cast<double>(hit.box.width));
    return std::abs(existing_center - hit_center) <= center_gap ||
           staff::rect_overlap_ratio(hit.box, existing.box) >= kTemplateOverlapBlockMin;
}

struct TemplateMergeDecision {
    bool keep{false};
    std::vector<std::size_t> replace; // 需从已有 rests 删除的下标（升序）
};

// 一个模板命中对已有 rests（结构法 + 已并入模板）的最终判定；merge 只负责按计划删除/追加。
inline TemplateMergeDecision evaluate_template_merge(const StaffRest& hit,
                                                     const std::vector<StaffRest>& rests) {
    TemplateMergeDecision d;
    bool blocked = false;
    for (std::size_t i = 0; i < rests.size(); ++i) {
        if (same_place_rest(hit, rests[i])) {
            d.replace.push_back(i);
        } else if (staff::rect_overlap_ratio(hit.box, rests[i].box) >= kTemplateOverlapBlockMin) {
            blocked = true;
        }
    }
    d.keep = !d.replace.empty() || !blocked;
    return d;
}

// quarter/eighth 命中与 16/32 钩组重叠 >= 0.25 即压制（钩组先占位）。
inline bool template_suppressed_by_multi_group(const common::Rect& box,
                                               const std::vector<common::Rect>& multi_boxes) {
    for (const common::Rect& multi : multi_boxes) {
        if (staff::rect_overlap_ratio(box, multi) >= kTemplateOverlapBlockMin) {
            return true;
        }
    }
    return false;
}

// ---- 整小节休止：全休止、居中、独一、无 TAB 内容；缺内容框回退裁片中心并记诊断证据 ----
constexpr double kContentBoxMinWidthFraction = 0.2;
constexpr double kFullBarCenterToleranceFraction = 0.1;

struct FullBarDecision {
    bool full_bar{false};
    bool fallback_evidence{false};
};

inline FullBarDecision evaluate_full_bar(RestKind kind, const common::Rect& box, bool tab_available,
                                         bool tab_has_content, int image_width, int rest_count,
                                         const common::Rect& content_box) {
    FullBarDecision d;
    if (kind != RestKind::kWhole || !tab_available || tab_has_content) {
        return d;
    }
    const bool has_content =
        !content_box.empty() && content_box.width >= kContentBoxMinWidthFraction * image_width;
    const double center = static_cast<double>(box.x) + box.width / 2.0;
    const double content_center =
        has_content ? content_box.x + content_box.width / 2.0 : image_width / 2.0;
    const double tolerance =
        (has_content ? content_box.width : image_width) * kFullBarCenterToleranceFraction;
    d.fallback_evidence = !has_content;
    d.full_bar = std::abs(center - content_center) <= tolerance && rest_count == 1;
    return d;
}

// ---- 模板候选合并顺序与装配 ----
// 低分误配（如 quarter 字形上的 8th 假命中）常因 bbox 更靠左而先被并入；随后高分正确候选
// 会被 evaluate_template_merge 的异类型重叠 guard 当成重复而阻断。按模板 score
// （rest.confidence）降序处理，同分保持 x/y 升序（同分同位置保持原顺序）；之后仍由同一
// guard 决定保留/阻断，不改变任何阈值与重叠口径。
inline void order_template_candidates(std::vector<TemplatedRest>& templated) {
    std::stable_sort(templated.begin(), templated.end(),
                     [](const TemplatedRest& left, const TemplatedRest& right) {
                         if (left.rest.confidence > right.rest.confidence) {
                             return true;
                         }
                         if (left.rest.confidence < right.rest.confidence) {
                             return false;
                         }
                         if (left.rest.box.x != right.rest.box.x) {
                             return left.rest.box.x < right.rest.box.x;
                         }
                         return left.rest.box.y < right.rest.box.y;
                     });
}

// 按给定顺序把模板候选并入 rests：合并 guard 仍由 evaluate_template_merge 判定；
// trace 非空时把最终保留候选的 hook-gate trace 回填 accepted（与旧装配逻辑一致）。
inline void merge_template_candidates(std::vector<StaffRest>& rests,
                                      const std::vector<TemplatedRest>& templated,
                                      std::vector<DecisionTrace>* trace) {
    for (const TemplatedRest& hit : templated) {
        const TemplateMergeDecision decision = evaluate_template_merge(hit.rest, rests);
        for (auto it = decision.replace.rbegin(); it != decision.replace.rend(); ++it) {
            rests.erase(rests.begin() + static_cast<std::ptrdiff_t>(*it));
        }
        if (!decision.keep) {
            continue;
        }
        if (trace != nullptr) {
            for (const int index : hit.trace_indexes) {
                if (index >= 0 && static_cast<std::size_t>(index) < trace->size()) {
                    (*trace)[index].accepted = true;
                }
            }
        }
        rests.push_back(hit.rest);
    }
}

} // namespace aiaomr::measure::detail::rest
