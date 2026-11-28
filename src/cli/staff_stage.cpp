#include "staff_stage.hpp"

#include <chrono>
#include <iostream>
#include <utility>

#include "aiaomr/common/api.hpp"

namespace aiaomr::cli {

StaffStageResult read_staff_stage(const skeleton::SkeletonResult& skeleton) {
    StaffStageResult stage;
    stage.symbols.reserve(skeleton.measures.size());
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        measure::StaffSymbols item;
        item.index = crop.index;
        if (crop.multi_rest_count <= 1) {
            const auto started = std::chrono::steady_clock::now();
            auto read = measure::read_staff_symbols(crop, measure::StaffSymbolOptions{});
            stage.cell_ms.push_back(std::chrono::duration<double, std::milli>(
                                        std::chrono::steady_clock::now() - started)
                                        .count());
            if (read) {
                item = read.take();
            } else {
                item.warnings.push_back(
                    {"staff_symbols_failed", read.error().message, std::nullopt});
                std::cerr << "aiaomr: staff: cell " << crop.index << ": "
                          << common::error_code_name(read.error().code) << ": "
                          << read.error().message << "\n";
            }
        }
        stage.symbols.push_back(std::move(item));
    }
    return stage;
}

}  // namespace aiaomr::cli
