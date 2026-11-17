#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"

using aiaomr::common::Error;
using aiaomr::common::ErrorCode;
using aiaomr::common::Result;

TEST_CASE("Result carries a value on success", "[common][result]") {
    const Result<int> result = 42;
    REQUIRE(result.ok());
    REQUIRE(result.value() == 42);
}

TEST_CASE("Result carries an error on failure", "[common][result]") {
    const Result<int> result =
        aiaomr::common::make_error(ErrorCode::kInputError, "bad input");
    REQUIRE_FALSE(result.ok());
    REQUIRE(result.error().code == ErrorCode::kInputError);
    REQUIRE(result.error().message == "bad input");
}

TEST_CASE("Result<void> reports success and failure", "[common][result]") {
    const Result<void> ok;
    REQUIRE(ok.ok());

    const Result<void> failed =
        aiaomr::common::make_error(ErrorCode::kToolError, "tool failed");
    REQUIRE_FALSE(failed.ok());
    REQUIRE(failed.error().code == ErrorCode::kToolError);
}

TEST_CASE("error codes have stable names", "[common][result]") {
    REQUIRE(aiaomr::common::error_code_name(ErrorCode::kImageInvalid) == "E_IMAGE_INVALID");
    REQUIRE(aiaomr::common::error_code_name(ErrorCode::kVlmSchema) == "E_VLM_SCHEMA");
}
