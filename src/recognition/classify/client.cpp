#include "client.hpp"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <utility>

#include "aiaomr/common/api.hpp"
#include "../log.hpp"
#include "thumbnail.hpp"

namespace aiaomr::recognition::internal {
namespace {

constexpr const char* kDefaultBaseUrl = "https://api.deepseek.com";
constexpr const char* kDefaultModel = "deepseek-chat";
constexpr int kMaxTokens = 300;

std::string resolve_api_key() {
    return environment_value("DEEPSEEK_API_KEY");
}

std::string chat_completions_url(const std::string& base_url) {
    std::string base = base_url;
    while (!base.empty() && base.back() == '/') {
        base.pop_back();
    }
    return base + "/chat/completions";
}

std::string base64_encode(std::string_view bytes) {
    static constexpr char kTable[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    encoded.reserve(((bytes.size() + 2) / 3) * 4);
    std::size_t index = 0;
    while (index + 3 <= bytes.size()) {
        const auto first = static_cast<uint32_t>(static_cast<unsigned char>(bytes[index]));
        const auto second = static_cast<uint32_t>(static_cast<unsigned char>(bytes[index + 1]));
        const auto third = static_cast<uint32_t>(static_cast<unsigned char>(bytes[index + 2]));
        const uint32_t triple = (first << 16) | (second << 8) | third;
        encoded.push_back(kTable[(triple >> 18) & 0x3F]);
        encoded.push_back(kTable[(triple >> 12) & 0x3F]);
        encoded.push_back(kTable[(triple >> 6) & 0x3F]);
        encoded.push_back(kTable[triple & 0x3F]);
        index += 3;
    }
    const std::size_t remaining = bytes.size() - index;
    if (remaining == 1) {
        const auto first = static_cast<uint32_t>(static_cast<unsigned char>(bytes[index]));
        const uint32_t triple = first << 16;
        encoded.push_back(kTable[(triple >> 18) & 0x3F]);
        encoded.push_back(kTable[(triple >> 12) & 0x3F]);
        encoded.push_back('=');
        encoded.push_back('=');
    } else if (remaining == 2) {
        const auto first = static_cast<uint32_t>(static_cast<unsigned char>(bytes[index]));
        const auto second = static_cast<uint32_t>(static_cast<unsigned char>(bytes[index + 1]));
        const uint32_t triple = (first << 16) | (second << 8);
        encoded.push_back(kTable[(triple >> 18) & 0x3F]);
        encoded.push_back(kTable[(triple >> 12) & 0x3F]);
        encoded.push_back(kTable[(triple >> 6) & 0x3F]);
        encoded.push_back('=');
    }
    return encoded;
}

std::string build_request_body(const PromptAssets& assets, const std::string& model,
                               const std::string& suffix, const Thumbnail& thumbnail) {
    const std::string data_url =
        "data:image/jpeg;base64," +
        base64_encode(std::string_view(reinterpret_cast<const char*>(thumbnail.jpeg.data()),
                                       thumbnail.jpeg.size()));
    common::Json content = common::Json::array();
    content.push_back(
        common::Json{{"type", "image_url"}, {"image_url", common::Json{{"url", data_url}}}});
    content.push_back(common::Json{{"type", "text"}, {"text", suffix}});

    common::Json messages = common::Json::array();
    messages.push_back(common::Json{{"role", "system"}, {"content", assets.prefix}});
    messages.push_back(common::Json{{"role", "user"}, {"content", std::move(content)}});

    common::Json body;
    body["model"] = model;
    body["messages"] = std::move(messages);
    body["response_format"] = common::Json{{"type", "json_object"}};
    body["temperature"] = 0;
    body["max_tokens"] = kMaxTokens;
    body["stream"] = false;
    return body.dump();
}

Result<ParsedResponse> parse_chat_completion(std::string_view body) {
    using common::ErrorCode;
    using common::Json;
    using common::make_error;
    Json root;
    try {
        root = Json::parse(body);
    } catch (const Json::exception&) {
        return make_error(ErrorCode::kVlmSchema,
                          "chat completion response is not valid JSON (chars=" +
                              std::to_string(body.size()) + ")");
    }
    if (!root.is_object() || !root.contains("choices") || !root["choices"].is_array() ||
        root["choices"].empty()) {
        return make_error(ErrorCode::kVlmSchema, "chat completion response has no choices");
    }
    const Json& choice = root["choices"][0];
    if (!choice.is_object() || !choice.contains("message") || !choice["message"].is_object()) {
        return make_error(ErrorCode::kVlmSchema, "chat completion response has no message");
    }
    const Json& message = choice["message"];
    if (!message.contains("content") || !message["content"].is_string()) {
        return make_error(ErrorCode::kVlmSchema,
                          "chat completion message has no string content");
    }
    return parse_response(message["content"].get<std::string>());
}

} // namespace

std::string environment_value(const char* name) {
    const char* value = std::getenv(name);
    return value == nullptr ? std::string() : std::string(value);
}

DeepSeekConfig resolve_deepseek_config(const RecognizeOptions& options) {
    DeepSeekConfig config;
    config.base_url = environment_value("AIAOMR_VLM_BASE_URL");
    if (config.base_url.empty()) {
        config.base_url = kDefaultBaseUrl;
    }
    config.model = options.model.empty() ? environment_value("AIAOMR_VLM_MODEL") : options.model;
    if (config.model.empty()) {
        config.model = kDefaultModel;
    }
    config.api_key = resolve_api_key();
    return config;
}

Result<ParsedResponse> request_classification_with_config(const common::Image& image,
                                                          const RecognizeOptions& options,
                                                          const PromptAssets& assets,
                                                          const DeepSeekConfig& config,
                                                          const HttpTransport& transport) {
    using common::Error;
    using common::ErrorCode;
    using common::make_error;
    if (config.api_key.empty()) {
        return make_error(ErrorCode::kVlmUnavailable,
                          "DEEPSEEK_API_KEY is not set; use --provider stub or --class");
    }
    auto thumbnail =
        downscale_to_jpeg(image, options.max_side_px, options.max_pixels, options.jpeg_quality);
    if (!thumbnail) {
        return thumbnail.error();
    }
    auto suffix = render_suffix(assets.suffix_template, thumbnail.value().width,
                                thumbnail.value().height, std::nullopt);
    if (!suffix) {
        return suffix.error();
    }
    const std::string body =
        build_request_body(assets, config.model, suffix.value(), thumbnail.value());
    HttpRequest request;
    request.url = chat_completions_url(config.base_url);
    request.api_key = config.api_key;
    request.body = body;
    request.timeout_ms = options.timeout_ms;

    const int max_retries = std::max(0, options.max_retries);
    const int max_attempts = max_retries + 1;
    Error last_error = make_error(ErrorCode::kVlmUnavailable, "vlm request failed");
    for (int attempt = 1; attempt <= max_attempts; ++attempt) {
        Result<HttpResponse> response =
            transport ? transport(request) : perform_curl_request(request);
        if (!response) {
            last_error = response.error();
            if (attempt < max_attempts) {
                log_warning("vlm request failed (" +
                            std::string(common::error_code_name(last_error.code)) +
                            "), retry " + std::to_string(attempt) + "/" +
                            std::to_string(max_retries));
                continue;
            }
            break;
        }
        const long status = response.value().status_code;
        if (status == 200) {
            // schema 错误不重试，直接回落到上层 fallback。
            return parse_chat_completion(response.value().body);
        }
        if (status == 401 || status == 403) {
            return make_error(ErrorCode::kVlmUnavailable,
                              "vlm authentication failed (http " + std::to_string(status) + ")");
        }
        if (status == 429 || (status >= 500 && status <= 599)) {
            last_error = make_error(ErrorCode::kVlmUnavailable,
                                    "vlm http error " + std::to_string(status) +
                                        " (response_chars=" +
                                        std::to_string(response.value().body.size()) + ")");
            if (attempt < max_attempts) {
                log_warning("vlm http " + std::to_string(status) + ", retry " +
                            std::to_string(attempt) + "/" + std::to_string(max_retries));
                continue;
            }
            break;
        }
        return make_error(ErrorCode::kVlmUnavailable,
                          "vlm http error " + std::to_string(status) + " (response_chars=" +
                              std::to_string(response.value().body.size()) + ")");
    }
    return last_error;
}

}  // namespace aiaomr::recognition::internal
