#include "aiaomr/writers/api.hpp"

namespace aiaomr::writers {

Result<WriteResult> write_gp5(const ScoreDocument&, const std::filesystem::path&) {
    return common::make_error(common::ErrorCode::kNotImplemented,
                              "writers layer is not implemented yet (M4)");
}

}  // namespace aiaomr::writers
