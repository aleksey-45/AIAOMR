#pragma once

// common 层公共 API：值类型、错误、图像 IO、配置读取、审核图写出。
// 只放跨层共享的基础类型与工具，不放任何业务判断。

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace aiaomr::common {

using Json = nlohmann::json;

enum class ErrorCode {
    kNone = 0,
    kInputError,
    kProcessingError,
    kToolError,
    kNotImplemented,
    kImageInvalid,
    kVlmUnavailable,
    kVlmSchema,
    kLowConfidence,
    kPurifyFailed,
    kSkeletonFailed,
    kMeasureFailed,
    kConfigError,
};

std::string_view error_code_name(ErrorCode code);

struct Error {
    ErrorCode code{ErrorCode::kNone};
    std::string message;
};

Error make_error(ErrorCode code, std::string message);

template <typename T>
class Result {
public:
    Result(T value) : value_(std::move(value)) {}
    Result(Error error) : error_(std::move(error)), ok_(false) {}

    bool ok() const { return ok_; }
    explicit operator bool() const { return ok_; }

    const T& value() const { return value_; }
    T& value() { return value_; }
    T take() { return std::move(value_); }

    const Error& error() const { return error_; }

    template <typename U>
    U value_or(U fallback) const {
        if (!ok_) {
            return fallback;
        }
        return static_cast<U>(value_);
    }

private:
    T value_{};
    Error error_{};
    bool ok_{true};
};

template <>
class Result<void> {
public:
    Result() = default;
    Result(Error error) : error_(std::move(error)), ok_(false) {}

    bool ok() const { return ok_; }
    explicit operator bool() const { return ok_; }
    const Error& error() const { return error_; }

private:
    Error error_{};
    bool ok_{true};
};

struct Rect {
    int x{0};
    int y{0};
    int width{0};
    int height{0};

    int x1() const { return x + width; }
    int y1() const { return y + height; }
    bool empty() const { return width <= 0 || height <= 0; }
    int area() const { return empty() ? 0 : width * height; }
    bool contains(int px, int py) const {
        return px >= x && py >= y && px < x1() && py < y1();
    }
};

Rect intersect(const Rect& a, const Rect& b);
Rect unite(const Rect& a, const Rect& b);
Rect expand(const Rect& rect, int margin, int max_width, int max_height);
Rect clamp(const Rect& rect, int max_width, int max_height);

std::string rect_to_json_string(const Rect& rect);

struct Image {
    int width{0};
    int height{0};
    int channels{0};
    std::vector<uint8_t> pixels;

    bool empty() const { return width <= 0 || height <= 0 || channels <= 0 || pixels.empty(); }
    std::size_t stride() const {
        return static_cast<std::size_t>(width) * static_cast<std::size_t>(channels);
    }
    std::size_t byte_size() const {
        return static_cast<std::size_t>(height) * stride();
    }
    uint8_t* row(int y) { return pixels.data() + static_cast<std::size_t>(y) * stride(); }
    const uint8_t* row(int y) const {
        return pixels.data() + static_cast<std::size_t>(y) * stride();
    }
    uint8_t* pixel(int x, int y) { return row(y) + static_cast<std::size_t>(x) * channels; }
    const uint8_t* pixel(int x, int y) const {
        return row(y) + static_cast<std::size_t>(x) * channels;
    }
};

// 只接受 3 通道 RGB 或 1 通道灰度；失败返回 E_IMAGE_INVALID。
Result<void> validate_image(const Image& image);

Result<Image> decode_image(const std::filesystem::path& path);
Result<void> encode_png(const Image& image, const std::filesystem::path& path);
Result<void> encode_jpeg(const Image& image, const std::filesystem::path& path, int quality);

Result<Json> parse_json_file(const std::filesystem::path& path);
std::string write_json_string(const Json& json, bool pretty = true);

// 读取 TOML 并转成 JSON；未知键由调用方校验。缺文件返回 E_CONFIG_ERROR。
Result<Json> load_config(const std::filesystem::path& path);

std::string sha256_hex(std::span<const uint8_t> bytes);
std::string sha256_hex(std::string_view bytes);
Result<std::string> sha256_hex_file(const std::filesystem::path& path);

struct DumpOptions {
    std::filesystem::path dir;
    bool images{true};
    bool json{true};
};

// 人工审核图。只给读者看，不参与评分；颜色与画法见 docs/spec/manual_review_spec.md。
struct ReviewItem {
    std::string kind;
    Rect bbox;
    std::string color;
    std::string label;
    std::optional<double> confidence;
    std::optional<std::string> reason;
};

struct ReviewPage {
    std::string file;
    Image image;
    std::vector<ReviewItem> items;
    bool draw_legend{true};
    std::string footer;
};

struct ReviewDoc {
    std::string layer;
    std::vector<ReviewPage> pages;
};

Result<void> write_review(const ReviewDoc& doc, const std::filesystem::path& stage_dir);

}  // namespace aiaomr::common
