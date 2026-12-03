#include "catch_amalgamated.hpp"

#include <filesystem>
#include <string>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../../classify/cache.hpp"
#include "../../classify/prompt/prompt.hpp"
#include "../test_helpers.hpp"

namespace {

using aiaomr::common::ErrorCode;
using aiaomr::recognition::ImageProfile;
using aiaomr::recognition::InputClass;
using aiaomr::recognition::Instrument;
using aiaomr::recognition::kProfileSchemaVersion;
using aiaomr::recognition::RecognizeOptions;
using aiaomr::recognition::RowKind;
using aiaomr::recognition::internal::compute_cache_key;
using aiaomr::recognition::internal::load_cached_profile;
using aiaomr::recognition::internal::profile_from_json;
using aiaomr::recognition::internal::profile_to_json;
using aiaomr::recognition::internal::PromptAssets;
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

TEST_CASE("profile cache round-trips the current schema version", "[recognition][cache]") {
    const auto dir = aiaomr::test::temp_dir("cache_roundtrip");
    const ImageProfile profile = current_profile();
    REQUIRE(profile.schema_version == std::string(kProfileSchemaVersion));

    REQUIRE(store_cached_profile(dir, "current", profile).ok());
    REQUIRE(std::filesystem::is_regular_file(dir / "current.json"));

    auto loaded = load_cached_profile(dir, "current");
    REQUIRE(loaded.ok());
    REQUIRE(loaded.value().has_value());
    REQUIRE(loaded.value()->schema_version == "2");
    REQUIRE(loaded.value()->rows.size() == 2);
}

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

TEST_CASE("profile_from_json rejects stale schema", "[recognition][cache]") {
    auto parsed = aiaomr::common::Json::parse(stale_cache_text());
    auto profile = profile_from_json(parsed);
    REQUIRE_FALSE(profile.ok());
    REQUIRE(profile.error().code == ErrorCode::kVlmSchema);
    REQUIRE(profile.error().message.find("schema_version") != std::string::npos);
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

TEST_CASE("cache key includes schema_version so old entries naturally miss",
          "[recognition][cache]") {
    // 1x1 缓冲只用于 sha256 指纹，不参与任何读谱/图像语义；此测试只验证缓存键组成。
    aiaomr::common::Image image;
    image.width = 1;
    image.height = 1;
    image.channels = 3;
    image.pixels.assign(3, 0);

    PromptAssets assets;
    assets.version = "recognition-classify-2";
    const RecognizeOptions options;

    assets.schema_version = "1";
    const std::string stale_key = compute_cache_key(image, assets, options, "model-x");
    assets.schema_version = "2";
    const std::string current_key = compute_cache_key(image, assets, options, "model-x");

    REQUIRE(stale_key != current_key);
    REQUIRE(current_key == compute_cache_key(image, assets, options, "model-x"));
}

TEST_CASE("profile_to_json keeps the current schema version", "[recognition][cache]") {
    const aiaomr::common::Json json = profile_to_json(current_profile());
    REQUIRE(json["schema_version"] == "2");
}
