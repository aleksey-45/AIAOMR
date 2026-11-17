#include "client_parts.hpp"

#include <algorithm>
#include <memory>
#include <mutex>
#include <string>

#include <curl/curl.h>

#include "aiaomr/common/api.hpp"
#include "../log.hpp"

namespace aiaomr::recognition::internal {
namespace {

using common::ErrorCode;
using common::make_error;

std::size_t write_response_callback(char* data, std::size_t size, std::size_t count,
                                    void* user_data) {
    auto* body = static_cast<std::string*>(user_data);
    body->append(data, size * count);
    return size * count;
}

}  // namespace

Result<HttpResponse> perform_curl_request(const HttpRequest& request) {
    if (environment_value("AIAOMR_RECOGNITION_OFFLINE") == "1") {
        return make_error(ErrorCode::kVlmUnavailable,
                          "network disabled by AIAOMR_RECOGNITION_OFFLINE=1");
    }
    if (request.url.empty()) {
        return make_error(ErrorCode::kInputError, "vlm request url is empty");
    }

    static std::once_flag curl_init_once;
    std::call_once(curl_init_once, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });

    CURL* handle = curl_easy_init();
    if (handle == nullptr) {
        return make_error(ErrorCode::kToolError, "curl_easy_init failed");
    }
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle_guard(handle, &curl_easy_cleanup);

    std::string response_body;
    curl_slist* raw_headers = nullptr;
    raw_headers = curl_slist_append(raw_headers, "Content-Type: application/json");
    raw_headers = curl_slist_append(raw_headers, "Accept: application/json");
    const std::string authorization = "Authorization: Bearer " + request.api_key;
    raw_headers = curl_slist_append(raw_headers, authorization.c_str());
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> header_guard(raw_headers,
                                                                           &curl_slist_free_all);

    const long timeout_ms = static_cast<long>(std::max(1, request.timeout_ms));
    curl_easy_setopt(handle, CURLOPT_URL, request.url.c_str());
    curl_easy_setopt(handle, CURLOPT_POST, 1L);
    curl_easy_setopt(handle, CURLOPT_POSTFIELDS, request.body.data());
    curl_easy_setopt(handle, CURLOPT_POSTFIELDSIZE, static_cast<long>(request.body.size()));
    curl_easy_setopt(handle, CURLOPT_HTTPHEADER, raw_headers);
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, write_response_callback);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &response_body);
    curl_easy_setopt(handle, CURLOPT_TIMEOUT_MS, timeout_ms);
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT_MS, std::min(10000L, timeout_ms));
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 0L);

    const CURLcode code = curl_easy_perform(handle);
    if (code != CURLE_OK) {
        return make_error(ErrorCode::kVlmUnavailable,
                          std::string("vlm network error: ") + curl_easy_strerror(code));
    }
    long status_code = 0;
    curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status_code);
    return HttpResponse{status_code, std::move(response_body)};
}

}  // namespace aiaomr::recognition::internal
