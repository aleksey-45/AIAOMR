#include "catch_amalgamated.hpp"

#include <filesystem>
#include <string>
#include <string_view>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../../classify/prompt/prompt.hpp"
#include "../test_helpers.hpp"

namespace {

using aiaomr::recognition::internal::PromptAssets;

// prompt_spec §3 的稳定前缀 sha256；修改 classify.md 必须同时 bump versions.toml。
constexpr std::string_view kExpectedPrefixSha =
    "6528a82a83ac4fada7a2e66cecf64a41a60fffb138c08e83c77145ba0508ba19";

PromptAssets load_assets() {
    auto assets = aiaomr::recognition::internal::load_prompt_assets(aiaomr::test::prompts_dir());
    REQUIRE(assets.ok());
    return assets.take();
}

}  // namespace

TEST_CASE("prompt prefix sha is locked and matches versions.toml", "[recognition][prompt]") {
    const PromptAssets assets = load_assets();
    REQUIRE(assets.version == "recognition-classify-2");
    REQUIRE(assets.schema_version == "2");
    REQUIRE(assets.prompt_id == "recognition.classify");
    REQUIRE(assets.prefix_sha256 == kExpectedPrefixSha);
    REQUIRE(aiaomr::recognition::internal::sha256_hex_of_text(assets.prefix) ==
            kExpectedPrefixSha);
}

TEST_CASE("suffix rejects invalid variables, bad sections and oversized output",
          "[recognition][prompt]") {
    namespace internal = aiaomr::recognition::internal;
    auto unknown_variable = internal::render_suffix("Value: {{foo}}", 10, 10, std::nullopt);
    REQUIRE_FALSE(unknown_variable.ok());
    REQUIRE(unknown_variable.error().code == aiaomr::common::ErrorCode::kConfigError);

    auto mismatched = internal::render_suffix("{{#page_index}}x{{/width}}", 10, 10, 1);
    REQUIRE_FALSE(mismatched.ok());

    auto unclosed = internal::render_suffix("{{#page_index}}x", 10, 10, 1);
    REQUIRE_FALSE(unclosed.ok());

    auto zero_page = internal::render_suffix("{{#page_index}}p{{/page_index}}", 10, 10, 0);
    REQUIRE_FALSE(zero_page.ok());

    std::string oversized;
    for (int index = 0; index < 600; ++index) {
        oversized += "{{width}}";
    }
    auto too_long = internal::render_suffix(oversized, 10, 10, std::nullopt);
    REQUIRE_FALSE(too_long.ok());
    REQUIRE(too_long.error().code == aiaomr::common::ErrorCode::kConfigError);
}

TEST_CASE("prompt loader rejects modified prefix without version bump",
          "[recognition][prompt]") {
    namespace internal = aiaomr::recognition::internal;
    const auto dir = aiaomr::test::temp_dir("prompt_bad_sha");
    for (const char* name : {"classify.md", "suffix.md", "versions.toml"}) {
        std::filesystem::copy_file(aiaomr::test::prompts_dir() / name, dir / name);
    }
    const std::string original = aiaomr::test::read_text_file(dir / "classify.md");
    REQUIRE(aiaomr::test::write_text_file(dir / "classify.md", original + "extra line\n"));

    auto assets = internal::load_prompt_assets(dir);
    REQUIRE_FALSE(assets.ok());
    REQUIRE(assets.error().code == aiaomr::common::ErrorCode::kConfigError);
    REQUIRE(assets.error().message.find("sha256 mismatch") != std::string::npos);
}

TEST_CASE("prompt loader rejects stale schema_version instead of upgrading it",
          "[recognition][prompt]") {
    namespace internal = aiaomr::recognition::internal;
    const auto dir = aiaomr::test::temp_dir("prompt_stale_schema");
    for (const char* name : {"classify.md", "suffix.md", "versions.toml"}) {
        std::filesystem::copy_file(aiaomr::test::prompts_dir() / name, dir / name);
    }
    const std::string current = aiaomr::test::read_text_file(dir / "versions.toml");
    const std::string needle =
        "schema_version = \"" + std::string(aiaomr::recognition::kProfileSchemaVersion) + "\"";
    const std::size_t position = current.find(needle);
    REQUIRE(position != std::string::npos);
    std::string stale = current;
    stale.replace(position, needle.size(), "schema_version = \"1\"");
    REQUIRE(aiaomr::test::write_text_file(dir / "versions.toml", stale));

    auto assets = internal::load_prompt_assets(dir);
    REQUIRE_FALSE(assets.ok());
    REQUIRE(assets.error().code == aiaomr::common::ErrorCode::kConfigError);
    REQUIRE(assets.error().message.find("schema_version") != std::string::npos);
}

TEST_CASE("prompt loader rejects suffix with non-whitelisted variable",
          "[recognition][prompt]") {
    namespace internal = aiaomr::recognition::internal;
    const auto dir = aiaomr::test::temp_dir("prompt_bad_suffix");
    for (const char* name : {"classify.md", "suffix.md", "versions.toml"}) {
        std::filesystem::copy_file(aiaomr::test::prompts_dir() / name, dir / name);
    }
    REQUIRE(aiaomr::test::write_text_file(dir / "suffix.md", "Image: {{width}} {{margin}}\n"));
    auto assets = internal::load_prompt_assets(dir);
    REQUIRE_FALSE(assets.ok());
    REQUIRE(assets.error().code == aiaomr::common::ErrorCode::kConfigError);
    REQUIRE(assets.error().message.find("unsupported variable") != std::string::npos);
}

TEST_CASE("default prompt directory resolves from repo or build cwd",
          "[recognition][prompt]") {
    namespace internal = aiaomr::recognition::internal;
    const auto dir = internal::default_prompts_dir();
    REQUIRE(std::filesystem::is_regular_file(dir / "classify.md"));
    aiaomr::recognition::RecognizeOptions options;
    auto assets = internal::load_prompt_assets(options);
    REQUIRE(assets.ok());
    REQUIRE(assets.value().version == "recognition-classify-2");
}
