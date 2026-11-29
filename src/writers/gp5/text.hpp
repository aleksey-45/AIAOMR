#pragma once

// writers 内部：UTF-8 文本转 GP5 的 cp936 字节串。
// GP5 的字符串是 8 位编码；中文必须按 cp936 写出，编不进去就报错，绝不替换成 '?'。

#include <string>
#include <string_view>

#include "aiaomr/common/api.hpp"

namespace aiaomr::writers::detail {

using common::Result;

// field 只用于错误信息（如 "title"/"beat text"），不参与编码。
Result<std::string> utf8_to_cp936(std::string_view text, std::string_view field);

}  // namespace aiaomr::writers::detail
