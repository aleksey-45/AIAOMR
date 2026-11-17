#include "catch_amalgamated.hpp"

#include <cstdint>
#include <string>
#include <utility>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../../classify/client.hpp"
#include "../../classify/prompt.hpp"
#include "../test_helpers.hpp"

namespace {

using aiaomr::common::ErrorCode;
using aiaomr::recognition::InputClass;
using aiaomr::recognition::RecognizeOptions;
using aiaomr::recognition::internal::base64_encode;
using aiaomr::recognition::internal::chat_completions_url;
using aiaomr::recognition::internal::DeepSeekConfig;
using aiaomr::recognition::internal::HttpRequest;
using aiaomr::recognition::internal::HttpResponse;
using aiaomr::recognition::internal::HttpTransport;
using aiaomr::recognition::internal::PromptAssets;
using aiaomr::recognition::internal::request_classification;
using aiaomr::recognition::internal::request_classification_with_config;
using aiaomr::recognition::internal::resolve_deepseek_config;

constexpr const char* kGoodContent =
    "{\"class\":\"P\",\"instrument\":\"bass\",\"rows\":[\"staff\",\"tab\"]}";

PromptAssets load_assets() {
    auto assets = aiaomr::recognition::internal::load_prompt_assets(aiaomr::test::prompts_dir());
    REQUIRE(assets.ok());
    return assets.take();
}

DeepSeekConfig test_config() {
    DeepSeekConfig config;
    config.base_url = "https://unit.test/v1";
    config.model = "test-model";
    config.api_key = "test-key";
    return config;
}

HttpTransport transport_returning(long status_code, std::string body, int* calls) {
    return [status_code, body = std::move(body), calls](const HttpRequest&) {
        ++(*calls);
        return HttpResponse{status_code, body};
    };
}

}  // namespace

TEST_CASE("base64 encoding matches RFC 4648 vectors", "[recognition][client]") {
    REQUIRE(base64_encode("") == "");
    REQUIRE(base64_encode("f") == "Zg==");
    REQUIRE(base64_encode("fo") == "Zm8=");
    REQUIRE(base64_encode("foo") == "Zm9v");
    REQUIRE(base64_encode("foob") == "Zm9vYg==");
    REQUIRE(base64_encode("fooba") == "Zm9vYmE=");
    REQUIRE(base64_encode("foobar") == "Zm9vYmFy");
    const std::string binary("\x00\x01\x02", 3);
    REQUIRE(base64_encode(binary) == "AAEC");
}

TEST_CASE("chat completions url normalizes base url", "[recognition][client]") {
    REQUIRE(chat_completions_url("https://api.deepseek.com") ==
            "https://api.deepseek.com/chat/completions");
    REQUIRE(chat_completions_url("https://api.deepseek.com/") ==
            "https://api.deepseek.com/chat/completions");
    REQUIRE(chat_completions_url("https://example.test/v1///") ==
            "https://example.test/v1/chat/completions");
}

TEST_CASE("deepseek config resolves env with options override", "[recognition][client]") {
    aiaomr::test::ScopedEnvironmentVariable base_url("AIAOMR_VLM_BASE_URL",
                                                    "https://env.test/base");
    aiaomr::test::ScopedEnvironmentVariable model("AIAOMR_VLM_MODEL", "env-model");
    aiaomr::test::ScopedEnvironmentVariable key("DEEPSEEK_API_KEY", "env-key");

    RecognizeOptions options;
    DeepSeekConfig config = resolve_deepseek_config(options);
    REQUIRE(config.base_url == "https://env.test/base");
    REQUIRE(config.model == "env-model");
    REQUIRE(config.api_key == "env-key");

    options.model = "option-model";
    config = resolve_deepseek_config(options);
    REQUIRE(config.model == "option-model");
}

TEST_CASE("deepseek config falls back to documented defaults", "[recognition][client]") {
    aiaomr::test::ScopedEnvironmentVariable base_url("AIAOMR_VLM_BASE_URL", "");
    aiaomr::test::ScopedEnvironmentVariable model("AIAOMR_VLM_MODEL", "");
    aiaomr::test::ScopedEnvironmentVariable key("DEEPSEEK_API_KEY", "");

    RecognizeOptions options;
    DeepSeekConfig config = resolve_deepseek_config(options);
    REQUIRE(config.base_url == "https://api.deepseek.com");
    REQUIRE(config.model == "deepseek-chat");
    REQUIRE(config.api_key.empty());
}

TEST_CASE("request builds OpenAI-compatible vision payload", "[recognition][client]") {
    const PromptAssets assets = load_assets();
    const auto image = aiaomr::test::make_test_image(320, 200, 1);
    RecognizeOptions options;
    HttpRequest captured;
    int calls = 0;
    HttpTransport transport = [&captured, &calls](const HttpRequest& request) {
        ++calls;
        captured = request;
        return HttpResponse{200, aiaomr::test::chat_completion_body(kGoodContent)};
    };

    auto parsed =
        request_classification_with_config(image, options, assets, test_config(), transport);
    REQUIRE(parsed.ok());
    REQUIRE(calls == 1);
    REQUIRE(parsed.value().cls == InputClass::kP);
    REQUIRE(parsed.value().rows.size() == 2);

    REQUIRE(captured.url == "https://unit.test/v1/chat/completions");
    REQUIRE(captured.api_key == "test-key");
    REQUIRE(captured.timeout_ms == options.timeout_ms);
    REQUIRE(captured.body.find("test-key") == std::string::npos);

    const auto body = aiaomr::common::Json::parse(captured.body);
    REQUIRE(body["model"] == "test-model");
    REQUIRE(body["response_format"]["type"] == "json_object");
    REQUIRE(body["temperature"] == 0);
    REQUIRE(body["max_tokens"] == 300);
    REQUIRE(body["stream"] == false);
    REQUIRE(body["messages"].size() == 2);
    REQUIRE(body["messages"][0]["role"] == "system");
    REQUIRE(body["messages"][0]["content"] == assets.prefix);
    REQUIRE(body["messages"][1]["role"] == "user");

    const auto& content = body["messages"][1]["content"];
    REQUIRE(content.is_array());
    REQUIRE(content.size() == 2);
    REQUIRE(content[0]["type"] == "image_url");
    const std::string data_url = content[0]["image_url"]["url"];
    REQUIRE(data_url.rfind("data:image/jpeg;base64,", 0) == 0);
    REQUIRE(data_url.size() > 100);
    REQUIRE(content[1]["type"] == "text");
    REQUIRE(content[1]["text"] == "Image: 320x200 px.");
}

TEST_CASE("request retries network errors and retriable http statuses", "[recognition][client]") {
    const PromptAssets assets = load_assets();
    const auto image = aiaomr::test::make_test_image(160, 100, 2);
    RecognizeOptions options;
    options.max_retries = 1;

    int calls = 0;
    HttpTransport server_error_then_ok = [&calls](const HttpRequest&) {
        ++calls;
        if (calls == 1) {
            return HttpResponse{500, "boom"};
        }
        return HttpResponse{200, aiaomr::test::chat_completion_body(kGoodContent)};
    };
    auto retried = request_classification_with_config(image, options, assets, test_config(),
                                                      server_error_then_ok);
    REQUIRE(retried.ok());
    REQUIRE(calls == 2);

    calls = 0;
    HttpTransport rate_limit_then_ok = [&calls](const HttpRequest&) {
        ++calls;
        if (calls == 1) {
            return HttpResponse{429, "slow down"};
        }
        return HttpResponse{200, aiaomr::test::chat_completion_body(kGoodContent)};
    };
    REQUIRE(request_classification_with_config(image, options, assets, test_config(),
                                               rate_limit_then_ok)
                .ok());
    REQUIRE(calls == 2);

    calls = 0;
    HttpTransport transport_error_then_ok =
        [&calls](const HttpRequest&) -> aiaomr::common::Result<HttpResponse> {
        ++calls;
        if (calls == 1) {
            return aiaomr::common::make_error(ErrorCode::kVlmUnavailable, "tls handshake failed");
        }
        return HttpResponse{200, aiaomr::test::chat_completion_body(kGoodContent)};
    };
    REQUIRE(request_classification_with_config(image, options, assets, test_config(),
                                               transport_error_then_ok)
                .ok());
    REQUIRE(calls == 2);
}

TEST_CASE("request stops after max retries", "[recognition][client]") {
    const PromptAssets assets = load_assets();
    const auto image = aiaomr::test::make_test_image(160, 100, 3);
    RecognizeOptions options;
    options.max_retries = 1;

    int calls = 0;
    auto transport = transport_returning(503, "unavailable", &calls);
    auto result =
        request_classification_with_config(image, options, assets, test_config(), transport);
    REQUIRE_FALSE(result.ok());
    REQUIRE(result.error().code == ErrorCode::kVlmUnavailable);
    REQUIRE(calls == 2);

    RecognizeOptions no_retry;
    no_retry.max_retries = 0;
    calls = 0;
    auto single = request_classification_with_config(image, no_retry, assets, test_config(),
                                                     transport_returning(500, "", &calls));
    REQUIRE_FALSE(single.ok());
    REQUIRE(calls == 1);
}

TEST_CASE("auth errors and schema errors are not retried", "[recognition][client]") {
    const PromptAssets assets = load_assets();
    const auto image = aiaomr::test::make_test_image(160, 100, 4);
    RecognizeOptions options;
    options.max_retries = 3;

    for (const long status : {401L, 403L}) {
        int calls = 0;
        auto result = request_classification_with_config(
            image, options, assets, test_config(), transport_returning(status, "denied", &calls));
        REQUIRE_FALSE(result.ok());
        REQUIRE(result.error().code == ErrorCode::kVlmUnavailable);
        REQUIRE(calls == 1);
        REQUIRE(result.error().message.find("test-key") == std::string::npos);
        REQUIRE(result.error().message.find("denied") == std::string::npos);
    }

    int calls = 0;
    auto invalid_content = request_classification_with_config(
        image, options, assets, test_config(),
        transport_returning(200, aiaomr::test::chat_completion_body("not a json object"), &calls));
    REQUIRE_FALSE(invalid_content.ok());
    REQUIRE(invalid_content.error().code == ErrorCode::kVlmSchema);
    REQUIRE(calls == 1);

    calls = 0;
    auto missing_choices = request_classification_with_config(
        image, options, assets, test_config(),
        transport_returning(200, "{\"choices\":[]}", &calls));
    REQUIRE_FALSE(missing_choices.ok());
    REQUIRE(missing_choices.error().code == ErrorCode::kVlmSchema);
    REQUIRE(calls == 1);
}

TEST_CASE("missing api key never touches the transport", "[recognition][client]") {
    const PromptAssets assets = load_assets();
    const auto image = aiaomr::test::make_test_image(160, 100, 5);
    RecognizeOptions options;
    DeepSeekConfig config = test_config();
    config.api_key.clear();

    int calls = 0;
    auto result = request_classification_with_config(
        image, options, assets, config, transport_returning(200, "{}", &calls));
    REQUIRE_FALSE(result.ok());
    REQUIRE(result.error().code == ErrorCode::kVlmUnavailable);
    REQUIRE(result.error().message.find("DEEPSEEK_API_KEY") != std::string::npos);
    REQUIRE(calls == 0);
}

TEST_CASE("offline guard blocks real transport", "[recognition][client]") {
    const PromptAssets assets = load_assets();
    const auto image = aiaomr::test::make_test_image(160, 100, 6);
    RecognizeOptions options;
    aiaomr::test::ScopedEnvironmentVariable offline("AIAOMR_RECOGNITION_OFFLINE", "1");

    auto result = request_classification_with_config(image, options, assets, test_config(),
                                                     HttpTransport{});
    REQUIRE_FALSE(result.ok());
    REQUIRE(result.error().code == ErrorCode::kVlmUnavailable);
    REQUIRE(result.error().message.find("AIAOMR_RECOGNITION_OFFLINE") != std::string::npos);
}

TEST_CASE("request_classification reads env config", "[recognition][client]") {
    const PromptAssets assets = load_assets();
    const auto image = aiaomr::test::make_test_image(160, 100, 7);
    RecognizeOptions options;

    aiaomr::test::ScopedEnvironmentVariable base_url("AIAOMR_VLM_BASE_URL",
                                                    "https://env-unit.test");
    aiaomr::test::ScopedEnvironmentVariable model("AIAOMR_VLM_MODEL", "env-model");
    aiaomr::test::ScopedEnvironmentVariable key("DEEPSEEK_API_KEY", "env-key");

    HttpRequest captured;
    HttpTransport transport = [&captured](const HttpRequest& request) {
        captured = request;
        return HttpResponse{200, aiaomr::test::chat_completion_body(kGoodContent)};
    };
    auto result = request_classification(image, options, assets, transport);
    REQUIRE(result.ok());
    REQUIRE(captured.url == "https://env-unit.test/chat/completions");
    const auto body = aiaomr::common::Json::parse(captured.body);
    REQUIRE(body["model"] == "env-model");
    REQUIRE(captured.api_key == "env-key");
}
