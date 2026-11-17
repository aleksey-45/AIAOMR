#pragma once

// client 内部跨文件声明：transport/request/provider 拆分后共用，不是公共 API。
#include <filesystem>
#include <string>
#include <string_view>

#include "client.hpp"
#include "thumbnail.hpp"

namespace aiaomr::recognition::internal {

std::string environment_value(const char* name);

Result<ParsedResponse> parse_chat_completion(std::string_view body);

std::string build_request_body(const PromptAssets& assets, const std::string& model,
                               const std::string& suffix, const Thumbnail& thumbnail);

}  // namespace aiaomr::recognition::internal
