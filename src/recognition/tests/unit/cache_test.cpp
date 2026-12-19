#include "catch_amalgamated.hpp"

#include <filesystem>
#include <iterator>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../../classify/cache.hpp"
#include "../test_helpers.hpp"

namespace {

using aiaomr::common::ErrorCode;
using aiaomr::recognition::ImageProfile;
using aiaomr::recognition::InputClass;
using aiaomr::recognition::Instrument;
using aiaomr::recognition::RowKind;
using aiaomr::recognition::internal::load_cached_profile;
using aiaomr::recognition::internal::store_cached_profile;

ImageProfile current_profile() {
    ImageProfile profile;
    profile.cls = InputClass::kP;
    profile.instrument = Instrument::kBass;
    profile.string_count = 4;
    profile.rows = {RowKind::kStaff, RowKind::kTab};
    profile.confidence = 1.0;
    profile.provider = "stub";
    profile.model = "stub-model";
    profile.prompt_version = "recognition-classify-2";
    return profile;
}

std::string stale_cache_text() {
    return R"({"schema_version":"1","class":"P","instrument":"bass",)"
           R"("string_count":4,"rows":["staff","tab"],"confidence":1.0,)"
           R"("provider":"stub","model":"stub-model",)"
           R"("prompt_version":"recognition-classify-1"})";
}

} // namespace

TEST_CASE("cached profile with stale schema is a miss and is never upgraded",
          "[recognition][cache]") {
    const auto dir = aiaomr::test::temp_dir("cache_stale_schema");
    const std::string text = stale_cache_text();
    REQUIRE(aiaomr::test::write_text_file(dir / "stale.json", text));

    auto loaded = load_cached_profile(dir, "stale");
    REQUIRE(loaded.ok());
    REQUIRE_FALSE(loaded.value().has_value());
    // 拒绝旧 schema：不就地改写缓存文件内容。
    REQUIRE(aiaomr::test::read_text_file(dir / "stale.json") == text);
}

TEST_CASE("profile cache refuses to store a stale schema profile", "[recognition][cache]") {
    const auto dir = aiaomr::test::temp_dir("cache_store_stale");
    ImageProfile stale = current_profile();
    stale.schema_version = "1";

    auto stored = store_cached_profile(dir, "stale", stale);
    REQUIRE_FALSE(stored.ok());
    REQUIRE(stored.error().code == ErrorCode::kVlmSchema);
    REQUIRE_FALSE(std::filesystem::exists(dir / "stale.json"));
}

TEST_CASE("cache store replaces existing entry and leaves no .tmp files (P0-12)",
          "[recognition][cache]") {
    const auto dir = aiaomr::test::temp_dir("cache_atomic");
    // 预置上次崩溃遗留的同键临时文件，store 必须清掉。
    REQUIRE(aiaomr::test::write_text_file(dir / "entry.json.tmp", "stale-tmp"));
    ImageProfile first = current_profile();
    REQUIRE(store_cached_profile(dir, "entry", first).ok());
    CHECK_FALSE(std::filesystem::exists(dir / "entry.json.tmp"));

    ImageProfile second = current_profile();
    second.rows = {RowKind::kTab};
    REQUIRE(store_cached_profile(dir, "entry", second).ok());

    auto loaded = load_cached_profile(dir, "entry");
    REQUIRE(loaded.ok());
    REQUIRE(loaded.value().has_value());
    CHECK(loaded.value()->rows == std::vector<RowKind>{RowKind::kTab});

    CHECK(std::filesystem::exists(dir / "entry.json"));
    CHECK(std::distance(std::filesystem::directory_iterator(dir),
                        std::filesystem::directory_iterator{}) == 1);
}

TEST_CASE("corrupt cache file is treated as a miss (P0-12)", "[recognition][cache]") {
    const auto dir = aiaomr::test::temp_dir("cache_corrupt");
    REQUIRE(aiaomr::test::write_text_file(dir / "broken.json", "{not-json"));

    auto loaded = load_cached_profile(dir, "broken");
    REQUIRE(loaded.ok());
    REQUIRE_FALSE(loaded.value().has_value());
}
