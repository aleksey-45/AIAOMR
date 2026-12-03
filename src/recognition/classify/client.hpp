#pragma once

// VLM 客户端：deepseek（OpenAI 兼容 chat/completions，libcurl）与 stub（只读本地 JSON）。
// 网络/5xx/429 按 max_retries 重试；401/403/schema 不重试。
// 日志与错误只带状态码/长度摘要，绝不含 key/完整 prompt/完整响应。

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "aiaomr/recognition/api.hpp"
#include "parse.hpp"
#include "prompt/prompt.hpp"

namespace aiaomr::recognition::internal {

struct HttpRequest {
    std::string url;
    std::string api_key;
    std::string body;
    int timeout_ms{60000};
};

struct HttpResponse {
    long status_code{0};
    std::string body;
};

using HttpTransport = std::function<Result<HttpResponse>(const HttpRequest&)>;

// 真实 libcurl 实现；空 transport 时使用。
// AIAOMR_RECOGNITION_OFFLINE=1 时直接返回 E_VLM_UNAVAILABLE（测试零网络守卫）。
Result<HttpResponse> perform_curl_request(const HttpRequest& request);

struct DeepSeekConfig {
    std::string base_url;
    std::string model;
    std::string api_key;
};

// base_url/model 来自 options 与 env；api_key 只读 env DEEPSEEK_API_KEY。
DeepSeekConfig resolve_deepseek_config(const RecognizeOptions& options);
std::string resolve_api_key();

std::string chat_completions_url(const std::string& base_url);
std::string base64_encode(std::string_view bytes);

// 组装请求（缩略图 + prefix/suffix），执行重试，解析 choices[0].message.content。
// transport 为空时走真实 curl；测试必须注入 transport。
Result<ParsedResponse> request_classification(const common::Image& image,
                                              const RecognizeOptions& options,
                                              const PromptAssets& assets,
                                              const HttpTransport& transport);

Result<ParsedResponse> request_classification_with_config(const common::Image& image,
                                                          const RecognizeOptions& options,
                                                          const PromptAssets& assets,
                                                          const DeepSeekConfig& config,
                                                          const HttpTransport& transport);

// stub provider：文件=直接解析；目录=sha256(原图像素+dims)[:16].json，缺失回 default.json。
Result<ParsedResponse> load_stub_response(const common::Image& image,
                                          const std::filesystem::path& stub_path);
std::string stub_response_name(const common::Image& image);

}  // namespace aiaomr::recognition::internal
