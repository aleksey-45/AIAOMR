#include "staff_stage.hpp"

#include <chrono>
#include <utility>

#include "aiaomr/common/api.hpp"
#include "cell_failure.hpp"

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
                report_cell_failure(&item.warnings, "staff_symbols_failed", "staff", crop.index,
                                    read.error());
            }
        }
        stage.symbols.push_back(std::move(item));
    }
    return stage;
}

}  // namespace aiaomr::cli
