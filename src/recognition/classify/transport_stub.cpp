#include "client_parts.hpp"

#include <fstream>
#include <sstream>
#include <string>

#include "cache.hpp"

namespace aiaomr::recognition::internal {
namespace {

using common::ErrorCode;
using common::make_error;

std::string read_text_file(const std::filesystem::path& path, bool& found) {
    found = false;
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return {};
    }
    found = true;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

Result<ParsedResponse> read_stub_file(const std::filesystem::path& path) {
    bool found = false;
    const std::string text = read_text_file(path, found);
    if (!found) {
        return make_error(ErrorCode::kVlmUnavailable,
                          "cannot read stub response: " + path.filename().string());
    }
    auto parsed = parse_response(text);
    if (!parsed) {
        return make_error(ErrorCode::kVlmSchema,
                          "invalid stub response " + path.filename().string() + ": " +
                              parsed.error().message);
    }
    return parsed;
}

}  // namespace

std::string stub_response_name(const common::Image& image) {
    return image_fingerprint(image).substr(0, 16);
}

Result<ParsedResponse> load_stub_response(const common::Image& image,
                                          const std::filesystem::path& stub_path) {
    // stub 必须显式配置 fixture 文件/目录，避免把仓库内默认 fixture 当成真实结果。
    if (stub_path.empty()) {
        return make_error(ErrorCode::kVlmUnavailable,
                          "stub response path is not configured (set stub_path)");
    }
    std::error_code fs_error;
    if (std::filesystem::is_regular_file(stub_path, fs_error)) {
        return read_stub_file(stub_path);
    }
    if (!std::filesystem::is_directory(stub_path, fs_error)) {
        return make_error(ErrorCode::kVlmUnavailable,
                          "stub path not found: " + stub_path.string());
    }
    const std::filesystem::path hashed = stub_path / (stub_response_name(image) + ".json");
    if (std::filesystem::is_regular_file(hashed, fs_error)) {
        return read_stub_file(hashed);
    }
    const std::filesystem::path fallback = stub_path / "default.json";
    if (std::filesystem::is_regular_file(fallback, fs_error)) {
        return read_stub_file(fallback);
    }
    return make_error(ErrorCode::kVlmUnavailable,
                      "stub response missing for image fingerprint in " + stub_path.string());
}

}  // namespace aiaomr::recognition::internal
