#pragma once

// TAB 训练候选只读导出（实验准备/数据集建立，默认关闭）：与生产分类是否接受无关，
// 导出同一候选管线产出的全部非括号单字候选（含数字与闷音候选、未判读难例），不导出 truth/标签。

#include <filesystem>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure {

// 导出单格非括号 TAB 候选到独立目录（窗口安全：不同 cell_index 写不同文件，可重跑同字节）：
//   <dir>/glyphs/c<cell_index>_g<glyph_index>.png  1 通道二值 mask PNG（255=墨、0=背景，即分类输入
//   mask） <dir>/cells/cell_<cell_index>.json             schema_version=1 候选清单
// bbox 为 [x, y, x1, y1]，位于 tab_input 裁片坐标帧（与生产 evidence 框同帧）。
// 返回导出候选数；目录/写文件失败返回 kToolError（不静默跳过）。
Result<int> export_training_tab_candidates(const skeleton::MeasureInput& crop,
                                           const MeasureContext& context,
                                           const ReadOptions& options, int cell_index,
                                           const std::filesystem::path& dir);

} // namespace aiaomr::measure
