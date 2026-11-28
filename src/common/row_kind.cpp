#include "aiaomr/common/api.hpp"

namespace aiaomr::common {

std::string_view row_kind_name(RowKind kind) {
    switch (kind) {
        case RowKind::kStaff:
            return "staff";
        case RowKind::kTab:
            return "tab";
        case RowKind::kNumber:
            return "number";
    }
    return "staff";
}

}  // namespace aiaomr::common
