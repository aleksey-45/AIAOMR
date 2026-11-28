#pragma once

#include <vector>

// 符头位置网格：五线内用真实线坐标，五线外用边缘间距外推。
// 只允许 src/measure/staff/ 内 include。

namespace aiaomr::measure::detail::staff {

struct NoteGrid {
    std::vector<float> y;
    std::vector<int> steps;  // 0 = 中间线；偶数=线，奇数=间；负数向谱表上方
};

NoteGrid build_note_grid(const std::vector<float>& staff_lines, double deg, int image_height);

}  // namespace aiaomr::measure::detail::staff
