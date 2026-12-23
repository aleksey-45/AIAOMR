#include "catch_amalgamated.hpp"

#include <filesystem>
#include <iterator>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../../classify/client.hpp"
#include "../../classify/cache.hpp"
#include "../../recognize.hpp"
#include "../test_helpers.hpp"

namespace common = aiaomr::common;
namespace recognition = aiaomr::recognition;
namespace internal = aiaomr::recognition::internal;
namespace fs = std::filesystem;

namespace {

using aiaomr::recognition::ImageProfile;
using aiaomr::recognition::InputClass;
using aiaomr::recognition::Instrument;
using aiaomr::recognition::RowKind;
using aiaomr::recognition::internal::load_cached_profile;
using aiaomr::recognition::internal::store_cached_profile;

common::Image make_image() {
    common::Image image;
    image.width = 64;
    image.height = 64;
    image.channels = 3;
    image.pixels.assign(64 * 64 * 3, 255);
    return image;
}

common::RowPlan bass_tab_plan() {
    common::RowPlan plan;
    common::SystemRowPattern pattern;
    common::RowSpec bass;
    bass.kind = common::RowKind::kStaff;
    bass.instrument = common::Instrument::kBass;
    bass.track = "bass";
    bass.target = true;
    pattern.rows.push_back(bass);
    common::RowSpec tab;
    tab.kind = common::RowKind::kTab;
    pattern.rows.push_back(tab);
    plan.patterns.push_back(pattern);
    return plan;
}

common::RowPlan vocal_bass_tab_plan() {
    common::RowPlan plan;
    common::SystemRowPattern pattern;
    common::RowSpec vocal;
    vocal.kind = common::RowKind::kStaff;
    vocal.instrument = common::Instrument::kVocal;
    pattern.rows.push_back(vocal);
    common::RowSpec bass;
    bass.kind = common::RowKind::kStaff;
    bass.instrument = common::Instrument::kBass;
    pattern.rows.push_back(bass);
    common::RowSpec tab;
    tab.kind = common::RowKind::kTab;
    pattern.rows.push_back(tab);
    plan.patterns.push_back(pattern);
    return plan;
}

fs::path single_cache_file(const fs::path& dir) {
    for (const auto& entry : fs::directory_iterator(dir)) {
        if (entry.is_regular_file()) {
            return entry.path();
        }
    }
    return {};
}

std::string chat_response(const std::string& content) {
    common::Json body;
    body["choices"] = common::Json::array();
    body["choices"].push_back(common::Json{{"message", common::Json{{"content", content}}}});
    return body.dump();
}

ImageProfile current_profile() {
    ImageProfile profile;
    profile.cls = InputClass::kP;
    profile.instrument = Instrument::kBass;
    profile.string_count = 4;
    profile.rows = {RowKind::kStaff, RowKind::kTab};
    profile.row_plan = common::row_plan_from_kinds(profile.rows);
    profile.confidence = 1.0;
    profile.provider = "stub";
    profile.model = "stub-model";
    profile.prompt_version = "recognition-classify-3";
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

TEST_CASE("cached profile from schema 2 (rows only) is a miss and has no row_plan",
          "[recognition][cache]") {
    const auto dir = aiaomr::test::temp_dir("cache_stale_schema_v2");
    const std::string text = R"({"schema_version":"2","class":"P","instrument":"bass",)"
                             R"("string_count":4,"rows":["staff","tab"],"confidence":1.0,)"
                             R"("provider":"stub","model":"stub-model",)"
                             R"("prompt_version":"recognition-classify-2"})";
    REQUIRE(aiaomr::test::write_text_file(dir / "v2.json", text));
    auto loaded = load_cached_profile(dir, "v2");
    REQUIRE(loaded.ok());
    REQUIRE_FALSE(loaded.value().has_value());
    REQUIRE(aiaomr::test::read_text_file(dir / "v2.json") == text);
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
    second.row_plan = common::row_plan_from_kinds(second.rows);
    REQUIRE(store_cached_profile(dir, "entry", second).ok());

    auto loaded = load_cached_profile(dir, "entry");
    REQUIRE(loaded.ok());
    REQUIRE(loaded.value().has_value());
    CHECK(loaded.value()->rows == std::vector<RowKind>{RowKind::kTab});
    CHECK(loaded.value()->row_plan ==
          common::row_plan_from_kinds(std::vector<RowKind>{RowKind::kTab}));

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

TEST_CASE("CLI row_plan_hint overrides stub AI per-system rows without merging",
          "[recognition][row_plan]") {
    const auto dir = aiaomr::test::temp_dir("recognition_cli_override_stub");
    const auto stub_file = dir / "stub.json";
    REQUIRE(aiaomr::test::write_text_file(
        stub_file,
        R"({"class":"P","instrument":"bass","systems":[["staff","tab"],["staff","staff","tab"]]})"));
    const common::RowPlan cli = bass_tab_plan();
    recognition::RecognizeOptions options;
    options.provider = "stub";
    options.stub_path = stub_file;
    options.prompt_path = aiaomr::test::prompts_dir();
    options.row_plan_hint = cli;

    const auto profile = recognition::recognize(make_image(), options);
    REQUIRE(profile.ok());
    CHECK(profile.value().row_plan == cli);
    CHECK(profile.value().rows == std::vector<RowKind>{RowKind::kStaff, RowKind::kTab});
    CHECK(profile.value().instrument == Instrument::kBass);
    CHECK(profile.value().provider == "stub");
}

TEST_CASE("CLI rows + class_hint skip AI entirely and keep the CLI plan",
          "[recognition][row_plan]") {
    const common::RowPlan cli = vocal_bass_tab_plan();
    recognition::RecognizeOptions options;
    options.provider = "deepseek"; // 无 key、无 stub；class_hint 必须直接短路，不联网。
    options.class_hint = recognition::InputClass::kP;
    options.row_plan_hint = cli;

    const auto profile = recognition::recognize(make_image(), options);
    REQUIRE(profile.ok());
    CHECK(profile.value().provider == "class-hint");
    CHECK(profile.value().row_plan == cli);
    CHECK(profile.value().rows ==
          std::vector<RowKind>{RowKind::kStaff, RowKind::kStaff, RowKind::kTab});
}

TEST_CASE("recognition cache keeps raw AI observation and never stores or keys on CLI rows",
          "[recognition][row_plan][cache]") {
    const auto dir = aiaomr::test::temp_dir("recognition_cli_cache_separation");
    const common::Image image = make_image();
    const common::RowPlan cli_first = bass_tab_plan();
    const common::RowPlan cli_second = vocal_bass_tab_plan();
    recognition::RecognizeOptions options;
    options.provider = "deepseek";
    options.prompt_path = aiaomr::test::prompts_dir();
    options.cache_dir = dir / "cache";
    options.model = "test-model";
    options.max_retries = 0;
    options.row_plan_hint = cli_first;
    const std::string content =
        R"({"class":"P","instrument":"bass","systems":[["staff","tab"],["staff","staff","tab"]]})";

    {
        aiaomr::test::ScopedEnvironmentVariable api_key("DEEPSEEK_API_KEY", "test-key");
        const internal::HttpTransport transport = [&content](const internal::HttpRequest&) {
            internal::HttpResponse response;
            response.status_code = 200;
            response.body = chat_response(content);
            return response;
        };
        std::vector<std::string> warnings;
        const auto observation =
            internal::recognize_with_transport(image, options, transport, &warnings);
        REQUIRE(observation.ok());
        // internal 返回观察本身（未被 CLI 覆盖）；CLI 计划只在 public recognize 施加。
        CHECK(observation.value().row_plan.patterns.size() == 2);
        CHECK(observation.value().rows == std::vector<RowKind>{RowKind::kStaff, RowKind::kTab});
    }

    const fs::path cache_file = single_cache_file(options.cache_dir);
    REQUIRE(!cache_file.empty());
    const auto raw = common::parse_json_file(cache_file);
    REQUIRE(raw.ok());
    CHECK(raw.value()["row_plan"]["patterns"].size() == 2);
    CHECK(raw.value()["row_plan"]["patterns"][0]["rows"][0]["instrument"] == "unknown");
    CHECK_FALSE(raw.value()["row_plan"]["patterns"][0]["rows"][0].contains("track"));
    CHECK(raw.value()["row_plan"]["patterns"][0]["rows"][0]["target"] == false);

    // 缓存命中（无 API key 也不会请求）后，CLI 计划仍覆盖 AI 观察。
    recognition::RecognizeOptions cli_hit = options;
    cli_hit.row_plan_hint = cli_second;
    const auto effective = recognition::recognize(image, cli_hit);
    REQUIRE(effective.ok());
    CHECK(effective.value().provider == "deepseek");
    CHECK(effective.value().row_plan == cli_second);
    CHECK(effective.value().rows == common::legacy_rows(cli_second));

    // 缓存文件仍是 AI 观察：不会被 CLI 第二次计划改写。
    auto reloaded = internal::load_cached_profile(options.cache_dir, cache_file.stem().string());
    REQUIRE(reloaded.ok());
    REQUIRE(reloaded.value().has_value());
    CHECK(reloaded.value()->row_plan.patterns.size() == 2);

    // 同一缓存键、不带 CLI 计划：得到原始 AI 观察（证明键不因 CLI 声明改变）。
    recognition::RecognizeOptions plain = options;
    plain.row_plan_hint.reset();
    const auto observed = recognition::recognize(image, plain);
    REQUIRE(observed.ok());
    CHECK(observed.value().row_plan.patterns.size() == 2);
    CHECK(observed.value().rows == std::vector<RowKind>{RowKind::kStaff, RowKind::kTab});
}
