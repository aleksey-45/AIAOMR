#pragma once

// recognition 内部编排入口：测试可注入 HTTP transport，public recognize 用空 transport
// 走真实 libcurl。warnings 用于报告；public API 只写 stderr，不新增 profile 字段。

#include <string>
#include <vector>

#include "aiaomr/recognition/api.hpp"
#include "classify/client.hpp"

namespace aiaomr::recognition::internal {

Result<ImageProfile> recognize_with_transport(const common::Image& image,
                                              const RecognizeOptions& options,
                                              const HttpTransport& transport,
                                              std::vector<std::string>* warnings);

}  // namespace aiaomr::recognition::internal
