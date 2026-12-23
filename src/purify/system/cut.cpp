// T14 cut 入口实现：ownership/crop 只对 multi-staff system 计算；所有 system 移除 kDrop。
#include "cut.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

#include "../crop/row_ownership.hpp"
#include "../internal/image_ops.hpp"

namespace aiaomr::purify::detail {
namespace {

bool is_multi_staff(const ScoreSystem& system) {
    int staff_rows = 0;
    for (const RowLine& row : system.rows) {
        if (row.kind == common::RowKind::kStaff && row.lines.size() >= 2) {
            ++staff_rows;
        }
    }
    return staff_rows >= 2;
}

// kDrop 行已参与归属/切割；输出前从 rows 移除并重映射 mark_rows（kept 行顺序不变）。
void erase_dropped_rows(ScoreSystem& system) {
    const std::size_t old_size = system.rows.size();
    const bool has_drop =
        std::any_of(system.rows.begin(), system.rows.end(), [](const RowLine& row) {
            return row.disposition == common::RowDisposition::kDrop;
        });
    if (!has_drop) {
        return;
    }
    std::vector<RowLine> kept;
    kept.reserve(old_size);
    std::vector<int> old_to_new(old_size, -1);
    for (std::size_t i = 0; i < old_size; ++i) {
        if (system.rows[i].disposition == common::RowDisposition::kDrop) {
            continue;
        }
        old_to_new[i] = static_cast<int>(kept.size());
        kept.push_back(std::move(system.rows[i]));
    }
    system.rows = std::move(kept);
    std::vector<int> remapped;
    remapped.reserve(system.mark_rows.size());
    for (const int old_mark : system.mark_rows) {
        if (old_mark < 0 || old_mark >= static_cast<int>(old_size)) {
            continue;
        }
        const int ni = old_to_new[static_cast<std::size_t>(old_mark)];
        if (ni >= 0) {
            remapped.push_back(ni);
        }
    }
    std::sort(remapped.begin(), remapped.end());
    remapped.erase(std::unique(remapped.begin(), remapped.end()), remapped.end());
    system.mark_rows = std::move(remapped);
}

} // namespace

void cut_row_ownership(PurifiedPage& page) {
    if (page.image.empty() || page.systems.empty()) {
        return;
    }
    // 旧单 staff(+TAB) 页不转灰度、不算 Otsu，保持 P/V/S 旧路径开销不变。
    bool any_multi_staff = false;
    for (const ScoreSystem& system : page.systems) {
        if (is_multi_staff(system)) {
            any_multi_staff = true;
            break;
        }
    }
    if (!any_multi_staff) {
        for (ScoreSystem& system : page.systems) {
            erase_dropped_rows(system);
        }
        return;
    }
    const GrayImage gray = to_gray(page.image);
    const int otsu = otsu_threshold(gray);
    const float dark_cut = static_cast<float>(std::max(1, otsu));
    for (ScoreSystem& system : page.systems) {
        if (is_multi_staff(system)) {
            RowCutResult result;
            if (compute_row_cut(page.image, gray, dark_cut, system, result)) {
                for (std::size_t i = 0; i < system.rows.size() && i < result.crops.size(); ++i) {
                    if (result.crops[i].has_value()) {
                        system.rows[i].crop = std::move(result.crops[i]);
                    }
                }
                system.shared_barlines = std::move(result.shared_barlines);
            }
        }
        erase_dropped_rows(system);
    }
}

} // namespace aiaomr::purify::detail
