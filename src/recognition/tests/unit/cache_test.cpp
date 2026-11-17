#include "catch_amalgamated.hpp"

#include <filesystem>
#include <string>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../../classify/cache.hpp"
#include "../../classify/prompt.hpp"
#include "../test_helpers.hpp"

namespace {

using aiaomr::recognition::ImageProfile;
using aiaomr::recognition::InputClass;
using aiaomr::recognition::Instrument;
using aiaomr::recognition::RecognizeOptions;
using aiaomr::recognition::RowKind;
using aiaomr::recognition::internal::compute_cache_key;
using aiaomr::recognition::internal::image_fingerprint;
using aiaomr::recognition::internal::load_cached_profile;
using aiaomr::recognition::internal::profile_from_json;
using aiaomr::recognition::internal::profile_to_json;
using aiaomr::recognition::internal::PromptAssets;
using aiaomr::recognition::internal::store_cached_profile;

PromptAssets load_assets() {
    auto assets = aiaomr::recognition::internal::load_prompt_assets(aiaomr::test::prompts_dir());
    REQUIRE(assets.ok());
    return assets.take();
}

ImageProfile make_profile() {
    ImageProfile profile;
    profile.cls = InputClass::kP;
    profile.instrument = Instrument::kBass;
    profile.string_count = 4;
    profile.rows = {RowKind::kStaff, RowKind::kTab};
    profile.confidence = 1.0;
    profile.provider = "deepseek";
    profile.model = "deepseek-chat";
    profile.prompt_version = "recognition-classify-1";
    profile.schema_version = "1";
    return profile;
}

}  // namespace

TEST_CASE("image fingerprint is stable and dimension aware", "[recognition][cache]") {
    const auto image = aiaomr::test::make_test_image(32, 16, 1);
    REQUIRE(image_fingerprint(image) == image_fingerprint(image));
    REQUIRE(image_fingerprint(image).size() == 64);

    const auto other_pixels = aiaomr::test::make_test_image(32, 16, 2);
    REQUIRE(image_fingerprint(image) != image_fingerprint(other_pixels));

    const auto other_dims = aiaomr::test::make_test_image(16, 32, 1);
    REQUIRE(image_fingerprint(image) != image_fingerprint(other_dims));
}

TEST_CASE("cache key includes prompt/schema/model/strings/thumbnail versions",
          "[recognition][cache]") {
    const PromptAssets assets = load_assets();
    const auto image = aiaomr::test::make_test_image(40, 20, 3);
    RecognizeOptions options;
    const std::string baseline = compute_cache_key(image, assets, options, "deepseek-chat");
    REQUIRE(baseline.size() == 64);
    REQUIRE(baseline == compute_cache_key(image, assets, options, "deepseek-chat"));

    PromptAssets bumped = assets;
    bumped.version = "recognition-classify-2";
    REQUIRE(compute_cache_key(image, assets, options, "deepseek-chat") !=
            compute_cache_key(image, bumped, options, "deepseek-chat"));

    PromptAssets schema_bumped = assets;
    schema_bumped.schema_version = "2";
    REQUIRE(compute_cache_key(image, assets, options, "deepseek-chat") !=
            compute_cache_key(image, schema_bumped, options, "deepseek-chat"));

    REQUIRE(compute_cache_key(image, assets, options, "deepseek-chat") !=
            compute_cache_key(image, assets, options, "deepseek-reasoner"));

    RecognizeOptions with_strings = options;
    with_strings.string_count_hint = 5;
    REQUIRE(compute_cache_key(image, assets, options, "deepseek-chat") !=
            compute_cache_key(image, assets, with_strings, "deepseek-chat"));

    RecognizeOptions smaller = options;
    smaller.max_pixels = 600000;
    REQUIRE(compute_cache_key(image, assets, options, "deepseek-chat") !=
            compute_cache_key(image, assets, smaller, "deepseek-chat"));
}

TEST_CASE("cache stores and loads a valid profile", "[recognition][cache]") {
    const PromptAssets assets = load_assets();
    const auto image = aiaomr::test::make_test_image(24, 12, 4);
    RecognizeOptions options;
    const std::string key = compute_cache_key(image, assets, options, "deepseek-chat");
    const auto dir = aiaomr::test::temp_dir("cache_roundtrip") / "cache";

    const ImageProfile profile = make_profile();
    REQUIRE(store_cached_profile(dir, key, profile).ok());
    REQUIRE(std::filesystem::is_regular_file(dir / (key + ".json")));

    auto cached = load_cached_profile(dir, key);
    REQUIRE(cached.ok());
    REQUIRE(cached.value().has_value());
    const ImageProfile& loaded = cached.value().value();
    REQUIRE(loaded.cls == profile.cls);
    REQUIRE(loaded.instrument == profile.instrument);
    REQUIRE(loaded.string_count == profile.string_count);
    REQUIRE(loaded.rows == profile.rows);
    REQUIRE(loaded.confidence == profile.confidence);
    REQUIRE(loaded.provider == profile.provider);
    REQUIRE(loaded.model == profile.model);
    REQUIRE(loaded.prompt_version == profile.prompt_version);
    REQUIRE(loaded.schema_version == profile.schema_version);
}

TEST_CASE("cache treats corrupt or stale entries as miss", "[recognition][cache]") {
    const PromptAssets assets = load_assets();
    const auto image = aiaomr::test::make_test_image(24, 12, 5);
    RecognizeOptions options;
    const std::string key = compute_cache_key(image, assets, options, "deepseek-chat");
    const auto dir = aiaomr::test::temp_dir("cache_corrupt");

    REQUIRE(store_cached_profile(dir, key, make_profile()).ok());
    REQUIRE(aiaomr::test::write_text_file(dir / (key + ".json"), "not json"));

    auto corrupt = load_cached_profile(dir, key);
    REQUIRE(corrupt.ok());
    REQUIRE_FALSE(corrupt.value().has_value());

    // schema 版本不符：JSON 合法但校验失败，同样当 miss。
    auto json = profile_to_json(make_profile());
    json["schema_version"] = "2";
    REQUIRE(aiaomr::test::write_text_file(dir / (key + ".json"),
                                          aiaomr::common::write_json_string(json, false)));
    auto stale = load_cached_profile(dir, key);
    REQUIRE(stale.ok());
    REQUIRE_FALSE(stale.value().has_value());
}

TEST_CASE("cache never stores invalid profiles", "[recognition][cache]") {
    const PromptAssets assets = load_assets();
    const auto image = aiaomr::test::make_test_image(24, 12, 6);
    RecognizeOptions options;
    const std::string key = compute_cache_key(image, assets, options, "deepseek-chat");
    const auto dir = aiaomr::test::temp_dir("cache_invalid");

    ImageProfile invalid = make_profile();
    invalid.string_count = 3;
    auto stored = store_cached_profile(dir, key, invalid);
    REQUIRE_FALSE(stored.ok());
    REQUIRE(stored.error().code == aiaomr::common::ErrorCode::kInputError);
    REQUIRE_FALSE(std::filesystem::is_regular_file(dir / (key + ".json")));

    // 空 cache_dir 表示不落缓存：读写都安全。
    REQUIRE(store_cached_profile({}, key, make_profile()).ok());
    auto miss = load_cached_profile({}, key);
    REQUIRE(miss.ok());
    REQUIRE_FALSE(miss.value().has_value());
}

TEST_CASE("profile json round-trips and rejects broken payloads", "[recognition][cache]") {
    const ImageProfile profile = make_profile();
    auto parsed = profile_from_json(profile_to_json(profile));
    REQUIRE(parsed.ok());
    REQUIRE(parsed.value().rows == profile.rows);
    REQUIRE(parsed.value().provider == "deepseek");

    auto missing_class = profile_to_json(profile);
    missing_class.erase("class");
    REQUIRE_FALSE(profile_from_json(missing_class).ok());

    auto bad_row = profile_to_json(profile);
    bad_row["rows"] = aiaomr::common::Json::array({"bogus"});
    REQUIRE_FALSE(profile_from_json(bad_row).ok());
}
