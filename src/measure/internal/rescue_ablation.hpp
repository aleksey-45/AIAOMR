#pragma once

// RESCUE-1：rescue/override 与未 trace guard 的**实验性消融开关**（默认关闭，不是产品开关）。
// 只供离线消融/测试通过环境变量 `AIAOMR_RESCUE_ABLATION` 注入，不读配置、不写事件/JSON：
//   unset / "" / "0" / "off" / "none" → 不关闭任何路径（默认行为与输出字节不变）；
//   "all"   → 关闭 6 条保留 rescue/override + 6 条未 trace guard；
//   "rescue"→ 只关闭 6 条保留 rescue/override；"guards"→ 只关闭未 trace guard；
//   也可逗号分隔逐个关闭（token 见 kRuleTokens / kGuardTokens）。
// 关闭语义是“去掉该 rescue/override/guard 的放行效果”，让候选只能走主门；观测/trace 仍按
// 原条件记录 attempts（关闭行 passed=false、reason="ablation_disabled"），便于与 baseline
// 对照 accepted/命中损失。仅 src/measure/ 内部 include。

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace aiaomr::measure::detail::ablation {

inline constexpr const char* kEnvName = "AIAOMR_RESCUE_ABLATION";

// RESCUE-1 后保留的 6 条 rule_id + 6 条未 trace guard（顺序固定，bit 位即 token 位）；
// 已删除 `head.rescue.solid_offstaff`、已折叠 `head.rescue.hollow_gate`→whole_note_geometry。
inline constexpr const char* kRuleTokens[] = {
    "head.rescue.solid_interior",      "head.rescue.hollow_coverage_narrow",
    "head.rescue.whole_note_geometry", "head.override.offstaff_tolerance",
    "rest.override.tab_unavailable",   "rest.template.extra_hook_gate",
};
inline constexpr const char* kGuardTokens[] = {
    "rest.guard.full_bar",         "rest.guard.full_bar_fallback",
    "rest.guard.template_replace", "rest.guard.template_blocked",
    "rest.guard.multi_suppressed", "rest.guard.multi_rest_gate_skipped",
};

// 计数常量不用 `k*` 命名：C4 constexpr 扫描只收 `k*` 数值阈值（这些是 token 表长度，不是阈值）。
inline constexpr std::size_t rule_token_count = sizeof(kRuleTokens) / sizeof(kRuleTokens[0]);
inline constexpr std::size_t guard_token_count = sizeof(kGuardTokens) / sizeof(kGuardTokens[0]);
inline constexpr std::size_t token_count = rule_token_count + guard_token_count;
// 12 条 token + "rescue"/"guards"/"all" 参与判定；mask 直接按 token 下标置位。
using Mask = unsigned long long;

inline Mask all_mask() {
    return (Mask{1} << token_count) - 1;
}
inline Mask rule_mask() {
    return (Mask{1} << rule_token_count) - 1;
}
inline Mask guard_mask() {
    return all_mask() & ~rule_mask();
}

inline std::string trim(const std::string& text) {
    const std::size_t begin = text.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) {
        return {};
    }
    const std::size_t end = text.find_last_not_of(" \t\r\n");
    return text.substr(begin, end - begin + 1);
}

inline Mask parse_mask(const char* spec) {
    Mask mask = 0;
    const std::string text = spec != nullptr ? std::string(spec) : std::string();
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t comma = text.find(',', start);
        const std::string token = trim(
            text.substr(start, comma == std::string::npos ? std::string::npos : comma - start));
        if (token == "all") {
            mask |= all_mask();
        } else if (token == "rescue") {
            mask |= rule_mask();
        } else if (token == "guards") {
            mask |= guard_mask();
        } else if (!token.empty() && token != "off" && token != "0" && token != "none") {
            for (std::size_t i = 0; i < rule_token_count; ++i) {
                if (token == kRuleTokens[i]) {
                    mask |= Mask{1} << i;
                }
            }
            for (std::size_t i = 0; i < guard_token_count; ++i) {
                if (token == kGuardTokens[i]) {
                    mask |= Mask{1} << (rule_token_count + i);
                }
            }
        }
        if (comma == std::string::npos) {
            break;
        }
        start = comma + 1;
    }
    return mask;
}

// 每次按环境变量内容缓存解析结果（默认 unset 时只做一次 getenv+空指针判断，不构造字符串）。
// 测试在同一进程内改 env 时按内容刷新，避免首次调用把开关固化。
inline Mask active_mask() {
    const char* spec = std::getenv(kEnvName);
    if (spec == nullptr || *spec == '\0') {
        return 0;
    }
    thread_local std::string cached_spec;
    thread_local Mask cached_mask = 0;
    if (cached_spec != spec) {
        cached_spec = spec;
        cached_mask = parse_mask(spec);
    }
    return cached_mask;
}

// true = 该 token 的 rescue/override/guard 在本次运行中被实验性关闭。
inline bool disabled_by_token(const char* token) {
    const Mask mask = active_mask();
    if (mask == 0) {
        return false;
    }
    for (std::size_t i = 0; i < rule_token_count; ++i) {
        if (std::strcmp(token, kRuleTokens[i]) == 0) {
            return (mask & (Mask{1} << i)) != 0;
        }
    }
    for (std::size_t i = 0; i < guard_token_count; ++i) {
        if (std::strcmp(token, kGuardTokens[i]) == 0) {
            return (mask & (Mask{1} << (rule_token_count + i))) != 0;
        }
    }
    return false;
}

} // namespace aiaomr::measure::detail::ablation
