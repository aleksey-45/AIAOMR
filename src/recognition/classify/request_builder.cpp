#include "client_parts.hpp"

#include <string>

#include "aiaomr/common/api.hpp"

namespace aiaomr::recognition::internal {
namespace {

constexpr int kMaxTokens = 300;

}  // namespace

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
        "data:image/jpeg;base64," + base64_encode(
                                       std::string_view(
                                           reinterpret_cast<const char*>(thumbnail.jpeg.data()),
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

}  // namespace aiaomr::recognition::internal
