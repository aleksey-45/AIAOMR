#include "catch_amalgamated.hpp"

#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "../../layout/rows.hpp"
#include "../test_helpers.hpp"

namespace {

using aiaomr::recognition::RowKind;
using aiaomr::recognition::internal::validate_rows;

}  // namespace

TEST_CASE("validate_rows accepts 0..8 rows", "[recognition][rows]") {
    auto empty = validate_rows({});
    REQUIRE(empty.ok());
    REQUIRE(empty.value().empty());

    std::vector<RowKind> eight = {RowKind::kStaff, RowKind::kTab,     RowKind::kStaffTab,
                                  RowKind::kJianpu, RowKind::kText,    RowKind::kUnknown,
                                  RowKind::kStaff,  RowKind::kTab};
    auto accepted = validate_rows(eight);
    REQUIRE(accepted.ok());
    REQUIRE(accepted.value().empty());
}

TEST_CASE("validate_rows rejects more than eight rows", "[recognition][rows]") {
    std::vector<RowKind> nine(9, RowKind::kStaff);
    auto rejected = validate_rows(nine);
    REQUIRE_FALSE(rejected.ok());
    REQUIRE(rejected.error().code == aiaomr::common::ErrorCode::kVlmSchema);
}

TEST_CASE("validate_rows warns only on adjacent duplicates", "[recognition][rows]") {
    auto adjacent = validate_rows(
        {RowKind::kStaff, RowKind::kStaff, RowKind::kTab, RowKind::kTab});
    REQUIRE(adjacent.ok());
    REQUIRE(adjacent.value().size() == 2);
    for (const std::string& warning : adjacent.value()) {
        REQUIRE(warning.find("adjacent duplicate") != std::string::npos);
    }

    auto separated = validate_rows(
        {RowKind::kStaff, RowKind::kTab, RowKind::kStaff});
    REQUIRE(separated.ok());
    REQUIRE(separated.value().empty());
}
