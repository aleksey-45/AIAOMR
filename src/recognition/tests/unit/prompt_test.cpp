#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <string_view>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../../classify/parse.hpp"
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

std::string lowercase(std::string_view text) {
    std::string lowered(text);
    std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return lowered;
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

TEST_CASE("prompt prefix has no forbidden content", "[recognition][prompt]") {
    const PromptAssets assets = load_assets();
    const std::string prefix = lowercase(assets.prefix);
    for (const char* forbidden : {"truth", "expected", "iou", "accuracy", "api key", "apikey",
                                  "deepseek", "bearer", "recognition-classify-2", "{{"}) {
        INFO("forbidden term: " << forbidden);
        REQUIRE(prefix.find(forbidden) == std::string::npos);
    }
    // 明确要求：不输出坐标/弦数/confidence，只输出一个 JSON 对象。
    REQUIRE(prefix.find("do not output coordinates") != std::string::npos);
    REQUIRE(prefix.find("rows are ordered from top to bottom") != std::string::npos);
    REQUIRE(prefix.find("return exactly one json object") != std::string::npos);
    REQUIRE(prefix.find("output schema:") != std::string::npos);
    REQUIRE(prefix.find("\"class\":\"p|v|s|unknown\"") != std::string::npos);
}

TEST_CASE("prompt prefix schema example parses as response", "[recognition][prompt]") {
    const PromptAssets assets = load_assets();
    const std::string example = "{\"class\":\"P\",\"instrument\":\"bass\","
                                "\"rows\":[\"staff\",\"tab\"]}";
    REQUIRE(assets.prefix.find(example) != std::string::npos);
    auto parsed = aiaomr::recognition::internal::parse_response(example);
    REQUIRE(parsed.ok());
    REQUIRE(parsed.value().cls == aiaomr::recognition::InputClass::kP);
    REQUIRE(parsed.value().instrument == aiaomr::recognition::Instrument::kBass);
    REQUIRE(parsed.value().rows.size() == 2);
}

TEST_CASE("suffix renders width/height and optional page index", "[recognition][prompt]") {
    const PromptAssets assets = load_assets();
    REQUIRE(assets.suffix_template.find("{{width}}") != std::string::npos);
    REQUIRE(assets.suffix_template.find("{{height}}") != std::string::npos);
    REQUIRE(assets.suffix_template.find("{{#page_index}}") != std::string::npos);

    auto without_page = aiaomr::recognition::internal::render_suffix(
        assets.suffix_template, 100, 50, std::nullopt);
    REQUIRE(without_page.ok());
    REQUIRE(without_page.value() == "Image: 100x50 px.");

    auto with_page = aiaomr::recognition::internal::render_suffix(
        assets.suffix_template, 120, 60, 2);
    REQUIRE(with_page.ok());
    REQUIRE(with_page.value() == "Image: 120x60 px.\nPage index: 2.");
}

TEST_CASE("suffix drops empty-section lines and blank lines", "[recognition][prompt]") {
    const std::string template_text =
        "Image: {{width}}x{{height}} px.\n\n{{#page_index}}Page {{page_index}}.{{/page_index}}\n";
    auto without_page = aiaomr::recognition::internal::render_suffix(template_text, 10, 20,
                                                                    std::nullopt);
    REQUIRE(without_page.ok());
    REQUIRE(without_page.value() == "Image: 10x20 px.");

    auto with_page = aiaomr::recognition::internal::render_suffix(template_text, 10, 20, 3);
    REQUIRE(with_page.ok());
    REQUIRE(with_page.value() == "Image: 10x20 px.\nPage 3.");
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

