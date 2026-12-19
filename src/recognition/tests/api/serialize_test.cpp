#include "catch_amalgamated.hpp"

#include <string>

#include "aiaomr/recognition/api.hpp"
#include "../test_helpers.hpp"

using aiaomr::recognition::ImageProfile;

TEST_CASE("profile schema version is current by default and stale versions are rejected",
          "[recognition][serialize]") {
    ImageProfile profile;
    REQUIRE(profile.schema_version == std::string(aiaomr::recognition::kProfileSchemaVersion));
    REQUIRE(profile.schema_version == "2");
    REQUIRE(aiaomr::recognition::validate_profile(profile).ok());

    profile.schema_version = "1";
    auto stale = aiaomr::recognition::validate_profile(profile);
    REQUIRE_FALSE(stale.ok());
    REQUIRE(stale.error().code == aiaomr::common::ErrorCode::kVlmSchema);
    REQUIRE(stale.error().message.find("schema_version") != std::string::npos);
}
