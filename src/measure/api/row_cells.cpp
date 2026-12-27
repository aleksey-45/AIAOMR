#include "aiaomr/measure/api.hpp"

#include "aiaomr/common/api.hpp"

#include <cstddef>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "../internal.hpp"
#include "../internal/row_frame.hpp"
#include "../staff/symbols/internal.hpp"
#include "parallel_cells.hpp"

// T17：其它 kept staff 行的 staff-only 内容读取（不读 TAB、不合并、不触碰目标 TAB 链）。
// 逐行读 symbols（row-local）与 rests（crop.image 帧）并透传 T15/T23 行元数据；不产出
// Beat/StaffMeasure（时值/tie/写谱音高由 assemble T18B 单源构建）。非目标行跨小节 tie/slur
// 按 track+staff 逐行补齐；目标行以 T16 目标链为准（这里也做 per-row 连接以保持 rows 完整）。
// 页窗口：入参 meta + window（窗口几何数据 + 仅本窗口像素），结果按窗口序、全局 index。

namespace aiaomr::measure {
namespace {

std::string error_code_text(const common::Error& error) {
    return std::string(common::error_code_name(error.code));
}

MeasureCellInput cell_input_at(std::span<const MeasureCellInput> inputs, std::size_t index) {
    return index < inputs.size() ? inputs[index] : MeasureCellInput{};
}

std::string row_label(const skeleton::MeasureRow& row) {
    return "track '" + row.track + "' staff " + std::to_string(row.staff) + " row " +
           std::to_string(row.row_index);
}

} // namespace

Result<StaffRowsReadResult> read_measure_rows(const skeleton::ScoreMeta& meta,
                                              const skeleton::MeasureCropWindow& window,
                                              std::span<const MeasureCellInput> inputs,
                                              const StaffSymbolOptions& staff_options,
                                              const RestOptions& rest_options) {
    const std::size_t count = window.measures.size();
    if (!inputs.empty() && inputs.size() != count) {
        return common::make_error(common::ErrorCode::kMeasureFailed,
                                  "read_measure_rows: inputs size " +
                                      std::to_string(inputs.size()) + " != measures size " +
                                      std::to_string(count));
    }
    if (const auto invalid = detail::validate_target_rows(meta, window)) {
        return *invalid;
    }
    StaffRowsReadResult result;
    // 相邻对几何只读 box/page/system（轻量）；整份 MeasureInput 不常驻：首循环逐格建
    // staff 轻量投影、读完即弃，per-key 跨小节补检按对现建行帧引用（见下）。
    std::vector<skeleton::MeasureNeighbor> neighbors;
    neighbors.reserve(count > 1 ? count - 1 : 0);
    for (std::size_t index = 0; index + 1 < count; ++index) {
        neighbors.push_back(
            skeleton::measure_neighbor(window.measures[index], window.measures[index + 1]));
    }
    // (track, staff) → 该行在各 cell 的 entries 位置（用于逐行跨小节 tie/slur）。
    std::map<std::pair<std::string, int>, std::vector<std::pair<std::size_t, std::size_t>>>
        entries_by_key;
    for (std::size_t index = 0; index < count; ++index) {
        // legacy 单 staff+TAB（rows 空）：无其它 kept 轨，目标链不变；rows 保持空。
        if (window.measures[index].rows.empty()) {
            continue;
        }
        const skeleton::MeasureInput crop =
            detail::staff_crop_input(window.measures[index], window.images[index]);
        const MeasureCellInput cell_input = cell_input_at(inputs, index);
        const bool skipped = cell_input.multi_rest_count > 1;
        for (std::size_t row_index = 0; row_index < crop.rows.size(); ++row_index) {
            const skeleton::MeasureRow& row = crop.rows[row_index];
            if (!detail::is_symbol_staff_row(row)) {
                continue;
            }
            StaffRowSymbols entry = detail::row_meta(row, crop.index);
            if (!skipped) {
                auto symbols =
                    detail::staff::read_staff_symbol_row(crop, row, row_index, staff_options);
                if (symbols) {
                    entry.symbols = symbols.take();
                    // 其它轨 staff-only：不读目标 TAB（空 MeasureData，TAB-clear 约束空转）；
                    // 目标行 rows 条目也走 staff-only；目标 TAB 链仍以 T16 为准。
                    MeasureData staff_only;
                    staff_only.index = crop.index;
                    auto rests = detail::read_rests_row_in_crop(crop, row, row_index, staff_only,
                                                                rest_options, &entry.symbols);
                    if (rests) {
                        entry.rests = rests.take();
                    } else {
                        result.failures.push_back({crop.index, "rest_row",
                                                   error_code_text(rests.error()),
                                                   row_label(row) + ": " + rests.error().message});
                    }
                } else {
                    result.failures.push_back({crop.index, "staff_row",
                                               error_code_text(symbols.error()),
                                               row_label(row) + ": " + symbols.error().message});
                }
            }
            const std::size_t pos = result.rows.size();
            result.rows.push_back(std::move(entry));
            const std::pair<std::string, int> key{row.track, row.staff};
            entries_by_key[key].push_back({index, pos});
        }
    }
    // 逐行跨小节 tie/slur：按 track+staff 跨 cell 匹配（行数跨 system 可变），用小节行帧引用
    // 调公共补检；只回写 connectors。目标行也补（与 T16 目标链一致）；多小节休止格不参与。
    for (const auto& item : entries_by_key) {
        const std::pair<std::string, int>& key = item.first;
        const auto& refs = item.second;
        std::vector<StaffSymbols> row_symbols(count);
        std::vector<const skeleton::MeasureRow*> rows_by_cell(count, nullptr);
        std::vector<std::size_t> row_index_by_cell(count, 0);
        std::vector<std::size_t> positions(count, static_cast<std::size_t>(-1));
        for (const auto& ref : refs) {
            const std::size_t cell = ref.first;
            const std::size_t pos = ref.second;
            const skeleton::MeasureRow* match = nullptr;
            std::size_t match_index = 0;
            const std::vector<skeleton::MeasureRow>& cell_rows = window.measures[cell].rows;
            for (std::size_t row_index = 0; row_index < cell_rows.size(); ++row_index) {
                const skeleton::MeasureRow& row = cell_rows[row_index];
                if (detail::is_symbol_staff_row(row) && row.track == key.first &&
                    row.staff == key.second) {
                    match = &row;
                    match_index = row_index;
                    break;
                }
            }
            if (match == nullptr) {
                continue;
            }
            rows_by_cell[cell] = match;
            row_index_by_cell[cell] = match_index;
            row_symbols[cell] = result.rows[pos].symbols;
            positions[cell] = pos;
        }
        // 相邻对彼此独立、只写右格 connectors（左格 connectors 不参与去重）：每对在 worker 内
        // 现建左右两格行子裁片；行图直接引用窗口 row_images（缺图按 local_box 现裁），不再为
        // 每个 key 深拷整行图，逐对补检。
        if (count >= 2) {
            detail::parallel_for_cells(count - 1, [&](std::size_t pair) {
                if (positions[pair] == static_cast<std::size_t>(-1) ||
                    positions[pair + 1] == static_cast<std::size_t>(-1)) {
                    return;
                }
                common::Image scratches[2];
                skeleton::MeasureInput pair_crops[2];
                const common::Image* pair_frames[2] = {nullptr, nullptr};
                for (int side = 0; side < 2; ++side) {
                    const std::size_t cell = pair + static_cast<std::size_t>(side);
                    detail::FrameCrop frame = detail::make_row_subcrop(
                        window.measures[cell], window.images[cell], *rows_by_cell[cell],
                        row_index_by_cell[cell], scratches[side]);
                    pair_crops[side] = std::move(frame.crop);
                    pair_frames[side] = frame.image;
                }
                detail::complete_cross_measure_connectors_frames(
                    std::span<const skeleton::MeasureInput>(pair_crops),
                    std::span<const common::Image* const>(pair_frames, 2),
                    std::span<const skeleton::MeasureNeighbor>(neighbors).subspan(pair, 1),
                    std::span<StaffSymbols>(row_symbols).subspan(pair, 2));
            });
        }
        for (std::size_t cell = 0; cell < count; ++cell) {
            if (positions[cell] != static_cast<std::size_t>(-1)) {
                result.rows[positions[cell]].symbols.connectors =
                    std::move(row_symbols[cell].connectors);
            }
        }
    }
    return result;
}

} // namespace aiaomr::measure
