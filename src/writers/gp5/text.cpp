#include "text.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace aiaomr::writers::detail {
namespace {

common::Error encoding_error(std::string_view field, std::string_view reason) {
    return common::make_error(common::ErrorCode::kWriteFailed,
                              std::string(field) + ": " + std::string(reason));
}

}  // namespace

Result<std::string> utf8_to_cp936(std::string_view text, std::string_view field) {
    if (text.empty()) {
        return std::string{};
    }
    bool ascii = true;
    for (const char ch : text) {
        if (static_cast<unsigned char>(ch) >= 0x80) {
            ascii = false;
            break;
        }
    }
    if (ascii) {
        return std::string{text};
    }
#ifdef _WIN32
    const int wide_size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                              static_cast<int>(text.size()), nullptr, 0);
    if (wide_size <= 0) {
        return encoding_error(field, "不是合法 UTF-8");
    }
    std::wstring wide(static_cast<std::size_t>(wide_size), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                        wide.data(), wide_size);

    BOOL used_default = FALSE;
    const int byte_size = WideCharToMultiByte(936, WC_NO_BEST_FIT_CHARS, wide.data(), wide_size,
                                              nullptr, 0, nullptr, &used_default);
    if (byte_size <= 0 || used_default) {
        return encoding_error(field, "无法用 cp936 编码（GBK 不支持的字符）");
    }
    std::string encoded(static_cast<std::size_t>(byte_size), '\0');
    WideCharToMultiByte(936, WC_NO_BEST_FIT_CHARS, wide.data(), wide_size, encoded.data(),
                        byte_size, nullptr, &used_default);
    if (used_default) {
        return encoding_error(field, "无法用 cp936 编码（GBK 不支持的字符）");
    }
    return encoded;
#else
    return encoding_error(field, "非 Windows 构建暂不支持非 ASCII 文本（缺少 cp936 转换）");
#endif
}

}  // namespace aiaomr::writers::detail
