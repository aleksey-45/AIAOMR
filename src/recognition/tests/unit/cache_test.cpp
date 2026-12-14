#include "catch_amalgamated.hpp"

#include <filesystem>
#include <iterator>
#include <string>
#include <vector>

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

// 1x1 缓冲只用于 sha256 指纹/缓存键，不参与任何读谱/图像语义。
aiaomr::common::Image tiny_image() {
    aiaomr::common::Image image;
    image.width = 1;
    image.height = 1;
    image.channels = 3;
    image.pixels.assign(3, 0);
    return image;
}

PromptAssets current_assets() {
    PromptAssets assets;
    assets.version = "recognition-classify-2";
    assets.schema_version = "2";
    assets.suffix_template = "Image: {{width}}x{{height}} px.\n";
    return assets;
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

// ------------------------------ P0-12：缓存键/Unknown/原子写 ------------------------------

TEST_CASE("cache key includes suffix.md content hash (P0-12)", "[recognition][cache]") {
    const aiaomr::common::Image image = tiny_image();
    const RecognizeOptions options;
    PromptAssets assets = current_assets();
    const std::string base_key = compute_cache_key(image, assets, options, "model-x");

    // 只改 suffix 模板内容（version/schema 不变）也必须换键。
    assets.suffix_template = "Image: {{width}}x{{height}} px.\nExtra hint.\n";
    const std::string changed_key = compute_cache_key(image, assets, options, "model-x");
    REQUIRE(changed_key != base_key);

    // 同内容重复计算结果稳定。
    assets.suffix_template = "Image: {{width}}x{{height}} px.\n";
    CHECK(compute_cache_key(image, assets, options, "model-x") == base_key);
}

TEST_CASE("changing suffix.md content misses the previously stored entry (P0-12)",
          "[recognition][cache]") {
    const auto dir = aiaomr::test::temp_dir("cache_suffix_hash");
    const aiaomr::common::Image image = tiny_image();
    const RecognizeOptions options;
    PromptAssets assets = current_assets();
    const std::string old_key = compute_cache_key(image, assets, options, "model-x");
    REQUIRE(store_cached_profile(dir, old_key, current_profile()).ok());

    assets.suffix_template = "Image: {{width}}x{{height}} px.\nChanged suffix.\n";
    const std::string new_key = compute_cache_key(image, assets, options, "model-x");
    REQUIRE(new_key != old_key);

    auto miss = load_cached_profile(dir, new_key);
    REQUIRE(miss.ok());
    REQUIRE_FALSE(miss.value().has_value());
    // 旧键仍能命中：确认 miss 来自键变化而不是写盘失败。
    auto hit = load_cached_profile(dir, old_key);
    REQUIRE(hit.ok());
    REQUIRE(hit.value().has_value());
    CHECK(hit.value()->cls == InputClass::kP);
}

TEST_CASE("Unknown profile is never written to cache (P0-12)", "[recognition][cache]") {
    const auto dir = aiaomr::test::temp_dir("cache_unknown");
    ImageProfile unknown = current_profile();
    unknown.cls = InputClass::kUnknown;
    unknown.rows.clear();
    unknown.confidence = 0.0;
    unknown.provider = "deepseek";

    auto stored = store_cached_profile(dir, "unknown", unknown);
    REQUIRE(stored.ok());
    CHECK_FALSE(std::filesystem::exists(dir / "unknown.json"));
    CHECK(std::filesystem::is_empty(dir)); // 不落任何文件（含 .tmp）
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
