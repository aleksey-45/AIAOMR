#include "rows.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/row_spec.hpp"

namespace aiaomr::recognition::internal {

Result<std::vector<std::string>> validate_rows(const std::vector<RowKind>& rows) {
    if (rows.size() > kMaxRows) {
        return common::make_error(common::ErrorCode::kVlmSchema,
                                  "rows must contain at most " + std::to_string(kMaxRows) +
                                      " entries (actual=" + std::to_string(rows.size()) + ")");
    }
    std::vector<std::string> warnings;
    for (std::size_t index = 1; index < rows.size(); ++index) {
        if (rows[index] == rows[index - 1]) {
            warnings.push_back(
                "adjacent duplicate row kind: " + std::string(row_kind_name(rows[index])) +
                " at index " + std::to_string(index));
        }
    }
    return warnings;
}

Result<std::vector<std::string>> validate_system_rows(const std::vector<RowKind>& rows) {
    if (rows.size() > common::kMaxRowsPerSystem) {
        return common::make_error(common::ErrorCode::kVlmSchema,
                                  "system rows must contain at most " +
                                      std::to_string(common::kMaxRowsPerSystem) +
                                      " entries (actual=" + std::to_string(rows.size()) + ")");
    }
    std::vector<std::string> warnings;
    for (std::size_t index = 1; index < rows.size(); ++index) {
        if (rows[index] == rows[index - 1]) {
            warnings.push_back(
                "adjacent duplicate row kind: " + std::string(row_kind_name(rows[index])) +
                " at index " + std::to_string(index));
        }
    }
    return warnings;
}

} // namespace aiaomr::recognition::internal
