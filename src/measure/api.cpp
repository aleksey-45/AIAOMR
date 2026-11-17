#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure {

Result<MeasureData> read_measure(const skeleton::MeasureCrop&, const MeasureContext&,
                                 const ReadOptions&) {
    return common::make_error(common::ErrorCode::kNotImplemented,
                              "measure layer is not implemented yet (M3)");
}

}  // namespace aiaomr::measure
