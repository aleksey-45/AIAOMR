#include "catch_amalgamated.hpp"

#include <filesystem>
#include <string>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../../classify/prompt/prompt.hpp"
#include "../test_helpers.hpp"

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
