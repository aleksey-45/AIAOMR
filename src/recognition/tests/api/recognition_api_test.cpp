#include "catch_amalgamated.hpp"

#include <filesystem>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../../classify/client.hpp"
#include "../../classify/prompt.hpp"
#include "../../recognize.hpp"
#include "../test_helpers.hpp"

namespace {

using aiaomr::common::ErrorCode;
using aiaomr::recognition::ImageProfile;
using aiaomr::recognition::InputClass;
using aiaomr::recognition::Instrument;
using aiaomr::recognition::RecognizeOptions;
using aiaomr::recognition::RowKind;
using aiaomr::recognition::internal::HttpRequest;
using aiaomr::recognition::internal::HttpTransport;
using aiaomr::recognition::internal::stub_response_name;

constexpr const char* kGoodContent =
    "{\"class\":\"P\",\"instrument\":\"bass\",\"rows\":[\"staff\",\"tab\"]}";

RecognizeOptions base_options() {
    RecognizeOptions options;
    options.prompt_path = aiaomr::test::prompts_dir();
    return options;
}

bool has_warning(const std::vector<std::string>& warnings, std::string_view needle) {
    for (const std::string& warning : warnings) {
        if (warning.find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

void require_same_profile(const ImageProfile& left, const ImageProfile& right) {
    REQUIRE(left.cls == right.cls);
    REQUIRE(left.instrument == right.instrument);
    REQUIRE(left.string_count == right.string_count);
    REQUIRE(left.rows == right.rows);
    REQUIRE(left.confidence == right.confidence);
    REQUIRE(left.provider == right.provider);
    REQUIRE(left.model == right.model);
    REQUIRE(left.prompt_version == right.prompt_version);
    REQUIRE(left.schema_version == right.schema_version);
}

HttpTransport good_transport(int* calls) {
    return [calls](const HttpRequest&) {
        ++(*calls);
        return aiaomr::recognition::internal::HttpResponse{
            200, aiaomr::test::chat_completion_body(kGoodContent)};
    };
}

}  // namespace

TEST_CASE("class hint skips AI and sets system confidence", "[recognition][api]") {
    RecognizeOptions options = base_options();
    options.provider = "deepseek";
    options.class_hint = InputClass::kV;
    options.string_count_hint = 5;
    // 故意给一个不存在的 prompt 路径：class_hint 路径不应加载 prompt。
    options.prompt_path = aiaomr::test::temp_dir("api_class_hint") / "missing_prompts";
    const auto image = aiaomr::test::make_test_image(100, 80, 1);

    int calls = 0;
    std::vector<std::string> warnings;
    auto profile = aiaomr::recognition::internal::recognize_with_transport(
        image, options, good_transport(&calls), &warnings);
    REQUIRE(profile.ok());
    REQUIRE(calls == 0);
    REQUIRE(profile.value().cls == InputClass::kV);
    REQUIRE(profile.value().instrument == Instrument::kUnknown);
    REQUIRE(profile.value().rows.empty());
    REQUIRE(profile.value().string_count == 5);
    REQUIRE(profile.value().confidence == 1.0);
    REQUIRE(profile.value().provider == "class-hint");
    REQUIRE(profile.value().schema_version == "1");
    REQUIRE(has_warning(warnings, "class hint"));
}

TEST_CASE("class hint Unknown is allowed but warns", "[recognition][api]") {
    RecognizeOptions options = base_options();
    options.class_hint = InputClass::kUnknown;
    const auto image = aiaomr::test::make_test_image(100, 80, 2);

    std::vector<std::string> warnings;
    auto profile = aiaomr::recognition::internal::recognize_with_transport(
        image, options, HttpTransport{}, &warnings);
    REQUIRE(profile.ok());
    REQUIRE(profile.value().cls == InputClass::kUnknown);
    REQUIRE(profile.value().provider == "class-hint");
    REQUIRE(has_warning(warnings, "Unknown"));
}

TEST_CASE("stub file returns a complete profile", "[recognition][api]") {
    RecognizeOptions options = base_options();
    options.provider = "stub";
    options.stub_path = aiaomr::test::fixtures_dir() / "p_clean.json";
    const auto image = aiaomr::test::make_test_image(120, 90, 3);

    std::vector<std::string> warnings;
    auto profile = aiaomr::recognition::internal::recognize_with_transport(
        image, options, HttpTransport{}, &warnings);
    REQUIRE(profile.ok());
    REQUIRE(profile.value().cls == InputClass::kP);
    REQUIRE(profile.value().instrument == Instrument::kBass);
    REQUIRE(profile.value().rows == std::vector<RowKind>{RowKind::kStaff, RowKind::kTab});
    REQUIRE(profile.value().string_count == 0);
    REQUIRE(profile.value().confidence == 1.0);
    REQUIRE(profile.value().provider == "stub");
    REQUIRE(profile.value().prompt_version == "recognition-classify-1");
    REQUIRE(profile.value().schema_version == "1");
    REQUIRE(warnings.empty());
}

TEST_CASE("stub passes string_count hint through", "[recognition][api]") {
    RecognizeOptions options = base_options();
    options.provider = "stub";
    options.stub_path = aiaomr::test::fixtures_dir() / "v_video.json";
    options.string_count_hint = 6;
    const auto image = aiaomr::test::make_test_image(120, 90, 4);

    auto profile = aiaomr::recognition::internal::recognize_with_transport(
        image, options, HttpTransport{}, nullptr);
    REQUIRE(profile.ok());
    REQUIRE(profile.value().string_count == 6);
    REQUIRE(profile.value().cls == InputClass::kV);
    REQUIRE(profile.value().instrument == Instrument::kBass);
}

TEST_CASE("stub directory resolves by image fingerprint then default", "[recognition][api]") {
    const auto dir = aiaomr::test::temp_dir("api_stub_dir");
    const auto image = aiaomr::test::make_test_image(120, 90, 5);
    const auto other_image = aiaomr::test::make_test_image(120, 90, 6);
    REQUIRE(aiaomr::test::write_text_file(dir / (stub_response_name(image) + ".json"),
                                          "{\"class\":\"V\",\"instrument\":\"guitar\","
                                          "\"rows\":[\"staff_tab\"]}"));
    REQUIRE(aiaomr::test::write_text_file(
        dir / "default.json", "{\"class\":\"P\",\"instrument\":\"unknown\",\"rows\":[\"staff\"]}"));

    RecognizeOptions options = base_options();
    options.provider = "stub";
    options.stub_path = dir;

    auto hashed = aiaomr::recognition::internal::recognize_with_transport(
        image, options, HttpTransport{}, nullptr);
    REQUIRE(hashed.ok());
    REQUIRE(hashed.value().cls == InputClass::kV);
    REQUIRE(hashed.value().rows == std::vector<RowKind>{RowKind::kStaffTab});

    auto defaulted = aiaomr::recognition::internal::recognize_with_transport(
        other_image, options, HttpTransport{}, nullptr);
    REQUIRE(defaulted.ok());
    REQUIRE(defaulted.value().cls == InputClass::kP);
    REQUIRE(defaulted.value().rows == std::vector<RowKind>{RowKind::kStaff});

    // 文件名前缀就是 sha256(原图像素+dims) 的前 16 hex。
    REQUIRE(stub_response_name(image).size() == 16);
    REQUIRE(stub_response_name(image) != stub_response_name(other_image));
}

TEST_CASE("stub failures fall back to conservative P profile", "[recognition][api]") {
    RecognizeOptions options = base_options();
    options.provider = "stub";
    options.stub_path = aiaomr::test::temp_dir("api_stub_missing");
    options.string_count_hint = 4;
    const auto image = aiaomr::test::make_test_image(120, 90, 7);

    std::vector<std::string> warnings;
    auto profile = aiaomr::recognition::internal::recognize_with_transport(
        image, options, HttpTransport{}, &warnings);
    REQUIRE(profile.ok());
    REQUIRE(profile.value().cls == InputClass::kP);
    REQUIRE(profile.value().rows.empty());
    REQUIRE(profile.value().confidence == 0.0);
    REQUIRE(profile.value().provider == "fallback");
    REQUIRE(profile.value().string_count == 4);
    REQUIRE(profile.value().prompt_version == "recognition-classify-1");
    REQUIRE(has_warning(warnings, "fell back"));

    // schema 错的 stub 同样回落，而不是返回 Error。
    RecognizeOptions bad = base_options();
    bad.provider = "stub";
    bad.stub_path = aiaomr::test::fixtures_dir() / "bad_class.json";
    std::vector<std::string> bad_warnings;
    auto bad_profile = aiaomr::recognition::internal::recognize_with_transport(
        image, bad, HttpTransport{}, &bad_warnings);
    REQUIRE(bad_profile.ok());
    REQUIRE(bad_profile.value().provider == "fallback");
    REQUIRE(has_warning(bad_warnings, "E_VLM_SCHEMA"));
}

TEST_CASE("stub without configured path falls back honestly", "[recognition][api]") {
    RecognizeOptions options = base_options();
    options.provider = "stub";
    options.stub_path.clear();
    options.string_count_hint = 5;
    const auto image = aiaomr::test::make_test_image(320, 200, 15);

    std::vector<std::string> warnings;
    auto profile = aiaomr::recognition::internal::recognize_with_transport(
        image, options, HttpTransport{}, &warnings);
    REQUIRE(profile.ok());
    REQUIRE(profile.value().provider == "fallback");
    REQUIRE(profile.value().cls == InputClass::kP);
    REQUIRE(profile.value().confidence == 0.0);
    REQUIRE(profile.value().string_count == 5);
    REQUIRE(profile.value().prompt_version == "recognition-classify-1");
    REQUIRE(has_warning(warnings, "not configured"));
    REQUIRE(has_warning(warnings, "fell back"));
}

TEST_CASE("stub Unknown class stays Unknown with zero confidence", "[recognition][api]") {
    RecognizeOptions options = base_options();
    options.provider = "stub";
    options.stub_path = aiaomr::test::fixtures_dir() / "unknown_class.json";
    const auto image = aiaomr::test::make_test_image(120, 90, 8);

    std::vector<std::string> warnings;
    auto profile = aiaomr::recognition::internal::recognize_with_transport(
        image, options, HttpTransport{}, &warnings);
    REQUIRE(profile.ok());
    REQUIRE(profile.value().cls == InputClass::kUnknown);
    REQUIRE(profile.value().confidence == 0.0);
    REQUIRE(profile.value().provider == "stub");
    REQUIRE(has_warning(warnings, "class Unknown"));
}

TEST_CASE("invalid image and unknown provider are errors", "[recognition][api]") {
    RecognizeOptions options = base_options();
    options.provider = "stub";
    options.stub_path = aiaomr::test::fixtures_dir() / "p_clean.json";

    auto invalid = aiaomr::recognition::internal::recognize_with_transport(
        aiaomr::common::Image{}, options, HttpTransport{}, nullptr);
    REQUIRE_FALSE(invalid.ok());
    REQUIRE(invalid.error().code == ErrorCode::kImageInvalid);

    RecognizeOptions bad_provider = base_options();
    bad_provider.provider = "local-llm";
    auto unknown = aiaomr::recognition::internal::recognize_with_transport(
        aiaomr::test::make_test_image(80, 60, 9), bad_provider, HttpTransport{}, nullptr);
    REQUIRE_FALSE(unknown.ok());
    REQUIRE(unknown.error().code == ErrorCode::kInputError);
}

TEST_CASE("deepseek without api key falls back without transport", "[recognition][api]") {
    aiaomr::test::ScopedEnvironmentVariable key("DEEPSEEK_API_KEY", "");
    RecognizeOptions options = base_options();
    options.provider = "deepseek";
    options.cache_dir = aiaomr::test::temp_dir("api_no_key") / "cache";
    const auto image = aiaomr::test::make_test_image(320, 200, 10);

    int calls = 0;
    std::vector<std::string> warnings;
    auto profile = aiaomr::recognition::internal::recognize_with_transport(
        image, options, good_transport(&calls), &warnings);
    REQUIRE(profile.ok());
    REQUIRE(calls == 0);
    REQUIRE(profile.value().provider == "fallback");
    REQUIRE(profile.value().cls == InputClass::kP);
    REQUIRE(profile.value().rows.empty());
    REQUIRE(profile.value().confidence == 0.0);
    REQUIRE(profile.value().prompt_version == "recognition-classify-1");
    REQUIRE(has_warning(warnings, "E_VLM_UNAVAILABLE"));
    REQUIRE(has_warning(warnings, "fell back"));
}

TEST_CASE("deepseek success caches profile and cache hits skip network",
          "[recognition][api]") {
    aiaomr::test::ScopedEnvironmentVariable key("DEEPSEEK_API_KEY", "unit-test-key");
    const auto cache_dir = aiaomr::test::temp_dir("api_cache") / "cache";
    RecognizeOptions options = base_options();
    options.provider = "deepseek";
    options.model = "deepseek-chat";
    options.cache_dir = cache_dir;
    const auto image = aiaomr::test::make_test_image(320, 200, 11);

    int calls = 0;
    std::vector<std::string> warnings;
    auto first = aiaomr::recognition::internal::recognize_with_transport(
        image, options, good_transport(&calls), &warnings);
    REQUIRE(first.ok());
    REQUIRE(calls == 1);
    REQUIRE(first.value().provider == "deepseek");
    REQUIRE(first.value().model == "deepseek-chat");
    REQUIRE(first.value().cls == InputClass::kP);
    REQUIRE(first.value().rows == std::vector<RowKind>{RowKind::kStaff, RowKind::kTab});
    REQUIRE(first.value().confidence == 1.0);
    REQUIRE(std::filesystem::is_directory(cache_dir));

    int hit_calls = 0;
    auto hit = aiaomr::recognition::internal::recognize_with_transport(
        image, options,
        [&hit_calls](const HttpRequest&) {
            ++hit_calls;
            return aiaomr::recognition::internal::HttpResponse{500, "must not be called"};
        },
        nullptr);
    REQUIRE(hit.ok());
    REQUIRE(hit_calls == 0);
    require_same_profile(hit.value(), first.value());

    // model 变化必须 miss（缓存键含 model）。
    int other_calls = 0;
    RecognizeOptions other_model = options;
    other_model.model = "deepseek-reasoner";
    auto other = aiaomr::recognition::internal::recognize_with_transport(
        image, other_model, good_transport(&other_calls), nullptr);
    REQUIRE(other.ok());
    REQUIRE(other_calls == 1);
    REQUIRE(other.value().model == "deepseek-reasoner");

    // 缓存文件不得包含 key。
    for (const auto& entry : std::filesystem::directory_iterator(cache_dir)) {
        const std::string text = aiaomr::test::read_text_file(entry.path());
        REQUIRE(text.find("unit-test-key") == std::string::npos);
    }
}

TEST_CASE("deepseek schema failure falls back with model metadata", "[recognition][api]") {
    aiaomr::test::ScopedEnvironmentVariable key("DEEPSEEK_API_KEY", "unit-test-key");
    RecognizeOptions options = base_options();
    options.provider = "deepseek";
    options.model = "deepseek-chat";
    options.cache_dir = aiaomr::test::temp_dir("api_schema_fallback") / "cache";
    const auto image = aiaomr::test::make_test_image(320, 200, 12);

    int calls = 0;
    std::vector<std::string> warnings;
    HttpTransport transport = [&calls](const HttpRequest&) {
        ++calls;
        return aiaomr::recognition::internal::HttpResponse{
            200, aiaomr::test::chat_completion_body("garbage")};
    };
    auto profile = aiaomr::recognition::internal::recognize_with_transport(
        image, options, transport, &warnings);
    REQUIRE(profile.ok());
    REQUIRE(calls == 1);
    REQUIRE(profile.value().provider == "fallback");
    REQUIRE(profile.value().model == "deepseek-chat");
    REQUIRE(profile.value().cls == InputClass::kP);
    REQUIRE(profile.value().rows.empty());
    REQUIRE(profile.value().confidence == 0.0);
    REQUIRE(has_warning(warnings, "E_VLM_SCHEMA"));
}

TEST_CASE("public recognize falls back offline without network", "[recognition][api]") {
    aiaomr::test::ScopedEnvironmentVariable key("DEEPSEEK_API_KEY", "unit-test-key");
    aiaomr::test::ScopedEnvironmentVariable offline("AIAOMR_RECOGNITION_OFFLINE", "1");
    RecognizeOptions options;
    options.prompt_path = aiaomr::test::prompts_dir();
    options.provider = "deepseek";
    options.cache_dir = aiaomr::test::temp_dir("api_offline") / "cache";
    const auto image = aiaomr::test::make_test_image(320, 200, 13);

    auto profile = aiaomr::recognition::recognize(image, options);
    REQUIRE(profile.ok());
    REQUIRE(profile.value().provider == "fallback");
    REQUIRE(profile.value().confidence == 0.0);
}

TEST_CASE("public recognize supports class hint without prompt assets", "[recognition][api]") {
    RecognizeOptions options;
    options.prompt_path = "does/not/exist";
    options.class_hint = InputClass::kS;
    options.string_count_hint = 4;
    const auto image = aiaomr::test::make_test_image(100, 80, 14);

    auto profile = aiaomr::recognition::recognize(image, options);
    REQUIRE(profile.ok());
    REQUIRE(profile.value().cls == InputClass::kS);
    REQUIRE(profile.value().string_count == 4);
    REQUIRE(profile.value().confidence == 1.0);
    REQUIRE(profile.value().provider == "class-hint");
}

TEST_CASE("validate_profile enforces data contract", "[recognition][api]") {
    using aiaomr::recognition::validate_profile;

    ImageProfile valid;
    valid.cls = InputClass::kP;
    valid.instrument = Instrument::kBass;
    valid.string_count = 4;
    valid.rows = {RowKind::kStaff};
    valid.confidence = 1.0;
    valid.provider = "stub";
    valid.schema_version = "1";
    REQUIRE(validate_profile(valid).ok());

    for (const int strings : {0, 4, 6, 12}) {
        ImageProfile profile = valid;
        profile.string_count = strings;
        REQUIRE(validate_profile(profile).ok());
    }
    for (const int strings : {-1, 1, 3, 13}) {
        ImageProfile profile = valid;
        profile.string_count = strings;
        auto result = validate_profile(profile);
        REQUIRE_FALSE(result.ok());
        REQUIRE(result.error().code == ErrorCode::kInputError);
    }

    ImageProfile too_many_rows = valid;
    too_many_rows.rows.assign(9, RowKind::kStaff);
    auto rows_result = validate_profile(too_many_rows);
    REQUIRE_FALSE(rows_result.ok());
    REQUIRE(rows_result.error().code == ErrorCode::kVlmSchema);

    for (const double confidence : {-0.1, 1.5}) {
        ImageProfile profile = valid;
        profile.confidence = confidence;
        auto result = validate_profile(profile);
        REQUIRE_FALSE(result.ok());
        REQUIRE(result.error().code == ErrorCode::kInputError);
    }

    ImageProfile bad_schema = valid;
    bad_schema.schema_version = "2";
    REQUIRE(validate_profile(bad_schema).error().code == ErrorCode::kVlmSchema);

    ImageProfile bad_class = valid;
    bad_class.cls = static_cast<InputClass>(99);
    REQUIRE(validate_profile(bad_class).error().code == ErrorCode::kVlmSchema);

    ImageProfile bad_row = valid;
    bad_row.rows = {static_cast<RowKind>(99)};
    REQUIRE(validate_profile(bad_row).error().code == ErrorCode::kVlmSchema);
}
