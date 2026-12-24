#include "internal.hpp"

#include <string>
#include <vector>

// 收口 meta：首系统谱号/调号 + 变化点、多小节休止表，以及 V 重排 warning 摘要。
// 拍号传播在 marks.cpp，序列化在 json.cpp。

namespace aiaomr::skeleton::detail {

// 全局 meta：首系统值 + 变化点；缺印不等于变化（只在 explicit 且不同时记变化）。
void finalize_meta(SkeletonResult& result, const std::vector<detail::HeaderRef>& headers) {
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
    if (!have_clef) {
        result.warnings.push_back({"clef_unknown", "system header clef not read", std::nullopt});
    }
    if (!have_key) {
        result.warnings.push_back({"key_unknown", "system header key not read", std::nullopt});
    }
    if (!have_time) {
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
