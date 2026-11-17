#include "client.hpp"

#include <algorithm>
#include <string>
#include <utility>

#include "aiaomr/common/api.hpp"
#include "client_parts.hpp"
#include "../log.hpp"
#include "thumbnail.hpp"

namespace aiaomr::recognition::internal {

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

Result<ParsedResponse> request_classification(const common::Image& image,
                                              const RecognizeOptions& options,
                                              const PromptAssets& assets,
                                              const HttpTransport& transport) {
    return request_classification_with_config(image, options, assets,
                                              resolve_deepseek_config(options), transport);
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
    auto thumbnail = downscale_to_jpeg(image, options.max_side_px, options.max_pixels,
                                       options.min_side_px, options.jpeg_quality);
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
