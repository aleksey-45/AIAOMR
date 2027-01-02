#pragma once

// common 层公共 API：值类型、错误、图像 IO、配置读取、审核图写出。
// 只放跨层共享的基础类型与工具，不放任何业务判断。

#include <cstddef>
#include <cstdint>
#include <array>
#include <cmath>
#include <filesystem>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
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
    kImageInvalid,
    kVlmUnavailable,
    kVlmSchema,
    kLowConfidence,
    kPurifyFailed,
    kSkeletonFailed,
    kMeasureFailed,
    kWriteFailed,
    kConfigError,
};

std::string_view error_code_name(ErrorCode code);

// 小节内的垂直行类型：recognition 声明（profile.rows），purify 按它定位线块，
// skeleton/measure 按它消费；顺序即语义（自上而下）。
enum class RowKind { kStaff, kTab, kNumber };

std::string_view row_kind_name(RowKind kind);

struct Error {
    ErrorCode code{ErrorCode::kNone};
    std::string message;
};

Error make_error(ErrorCode code, std::string message);

// 结果契约：丢弃 Result 即告警（[[nodiscard]]）；失败时 value()/take() 抛 std::logic_error。
template <typename T> class [[nodiscard]] Result {
  public:
    Result(T value) : value_(std::move(value)) {}
    Result(Error error) : error_(std::move(error)), ok_(false) {}

    bool ok() const { return ok_; }
    explicit operator bool() const { return ok_; }

    const T& value() const {
        return ok_ ? value_ : throw std::logic_error("Result: value() on error");
    }
    T& value() {
        return ok_ ? value_ : throw std::logic_error("Result: value() on error");
    }
    T take() {
        return ok_ ? std::move(value_) : throw std::logic_error("Result: value() on error");
    }

    const Error& error() const { return error_; }

    T value_or(T fallback) const {
        return ok_ ? value_ : std::move(fallback);
    }

  private:
    T value_{};
    Error error_{};
    bool ok_{true};
};

template <> class [[nodiscard]] Result<void> {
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

struct PointF {
    float x{0.0f};
    float y{0.0f};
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

// JSON 矩形：bbox 语义 [x, y, x1, y1]（绝大多数 dump）；staff.json 的 box 历史上是
// [x, y, width, height]，用 rect_size_to_json 保持逐字节不变。
Json rect_to_json(const Rect& rect);
Json rect_size_to_json(const Rect& rect);

// 整数 JSON 值按 64 位安全读取（nlohmann 的 get<T>() 对越界值直接 static_cast，会静默截断）：
// 非整数或越界返回 nullopt。
std::optional<std::int64_t> json_integer(const Json& value, std::int64_t min, std::int64_t max);
std::optional<std::uint64_t> json_unsigned(const Json& value, std::uint64_t max);

// JSON 值类型名（配置错误文案共用）：boolean/integer/number/string/array/table/null。
std::string_view json_type_name(const Json& value);

// 配置键读取：严格类型（bool/int/double/string 之间不隐式转换），缺键/类型不符/异常
// 一律返回 fallback。所有层 config.cpp 共用这一份，避免副本语义漂移。
template <typename T>
T json_value(const Json& table, const char* key, T fallback) {
    if (!table.is_object() || !table.contains(key)) {
        return fallback;
    }
    const Json& value = table.at(key);
    if constexpr (std::is_same_v<T, bool>) {
        if (!value.is_boolean()) {
            return fallback;
        }
    } else if constexpr (std::is_same_v<T, std::string>) {
        if (!value.is_string()) {
            return fallback;
        }
    } else if constexpr (std::is_integral_v<T>) {
        if constexpr (std::is_signed_v<T>) {
            const auto raw =
                json_integer(value, std::numeric_limits<T>::min(), std::numeric_limits<T>::max());
            return raw.has_value() ? static_cast<T>(*raw) : fallback;
        } else {
            const auto raw = json_unsigned(value, std::numeric_limits<T>::max());
            return raw.has_value() ? static_cast<T>(*raw) : fallback;
        }
    } else {
        if (!value.is_number()) {
            return fallback;
        }
    }
    try {
        return value.get<T>();
    } catch (const Json::exception&) {
        return fallback;
    }
}

// 三层 warning 的统一值类型（code/message/where）；字段顺序与既有聚合初始化一致。
struct Warning {
    std::string code;
    std::string message;
    std::optional<Rect> where;
};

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

// 从图像裁出 rect 区域（越界按图像边界裁剪）。值语义，返回新图；rect 完全出界时返回空图。
Image crop_region(const Image& image, const Rect& rect);

Result<Image> decode_image(const std::filesystem::path& path);
Result<void> encode_png(const Image& image, const std::filesystem::path& path);

// 全链路唯一灰度口径：谱面灰度 = BT.601 亮度 Y=0.299R+0.587G+0.114B（OpenCV
// COLOR_RGB2GRAY）。净化层完成 UI/彩色清理后，skeleton/measure 都消费这一份灰度；
// 1 通道输入直接复制，3 通道走 RGB2GRAY。out 需有 width*height 字节。
void gray_pixels(const Image& image, uint8_t* out);

// 灰度亮度整数口径：3 通道及以上按 BT.601 权重 (299R+587G+114B)/1000，单通道取原值；与
// gray_pixels 同为 BT.601 口径（取整可差 1），判定阈值/直方图复用这一份，保证逐像素确定性。
inline int luma_rgb(const uint8_t* pixel, int channels) {
    if (channels < 3) {
        return pixel[0];
    }
    return (pixel[0] * 299 + pixel[1] * 587 + pixel[2] * 114) / 1000;
}

Result<Json> parse_json_file(const std::filesystem::path& path);
std::string write_json_string(const Json& json, bool pretty = true);

// dump/导出共用的落盘：自动建父目录；失败返回 kToolError（调用方决定是否中止）。
Result<void> write_text_file(const std::filesystem::path& path, std::string_view text);
Result<void> write_json_file(const std::filesystem::path& path, const Json& json,
                             bool pretty = true);

// 读取 TOML 并转成 JSON；未知键由调用方校验。缺文件返回 E_CONFIG_ERROR。
Result<Json> load_config(const std::filesystem::path& path);

std::string sha256_hex(std::span<const uint8_t> bytes);
std::string sha256_hex(std::string_view bytes);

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
    double angle_deg{0.0};  // staff_ellipse 的旋转角
    // beam：四角多边形（裁片/页面坐标，按左上/右上/右下/左下）；空则退 bbox。
    std::optional<std::array<PointF, 4>> quad;
    // flag：中心线折线（裁片/页面坐标）。
    std::optional<std::vector<PointF>> polyline;
    // flag：实际符尾墨迹像素（裁片/页面坐标）。
    std::optional<std::vector<PointF>> points;
    // staff_ellipse：完整轴长（不是外接框）；空则用 bbox 的一半作轴。
    std::optional<PointF> ellipse_axes;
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
    // 图按 page.image 原生像素写出，不再二次缩放：分辨率已由识别/purify 层的页面口径
    // （input/page max side）决定，review 只是画标注。bbox 与图同坐标，annotations.scale 恒 1.0。
};

// review 写出选项：images/annotations 默认全开（与旧行为逐字节一致）；append_annotations=true 且
// stage_dir/annotations.json 已存在时保留 header 并追加本窗口 items（坏文件报 kToolError；
// 缺文件同覆盖写）。images=false 只写 JSON，annotations=false 只写 PNG。
struct ReviewWriteOptions {
    bool images{true};
    bool annotations{true};
    bool append_annotations{false};
};

// review 画布渲染统计：只覆盖 render 绘制本身，不含 PNG 编码/落盘。
// 由 write_review 返回给调用方（review.render 事件计时）；common 不持有任何进程级全局计数。
struct ReviewRenderStats {
    double total_ms{0.0};
    long long pages{0};
};

// 写 review 产物（PNG/annotations）；未知 item.kind 或写盘失败报 kToolError；返回渲染统计。
Result<ReviewRenderStats> write_review(const ReviewDoc& doc, const std::filesystem::path& stage_dir,
                                       const ReviewWriteOptions& options = {});

// 同 write_review；images=true 时消费 doc 页图（原地转 BGR、释放像素）降整页峰值。
Result<ReviewRenderStats> write_review_moving(ReviewDoc& doc,
                                              const std::filesystem::path& stage_dir,
                                              const ReviewWriteOptions& options = {});

// dump 数值精度契约（见 docs/spec/measure_spec.md §5.1）：几何/分数/比率在序列化边界统一
// 保留 4 位小数。float 直接赋给 Json 会带出 0.100000001 这类尾巴且随编译器/FMA 漂移；
// 这里只改写出值，不改计算精度；非有限值写 0，避免 Json 出现 null 或抛异常。
inline double json_number(double value) {
    if (!std::isfinite(value)) {
        return 0.0;
    }
    return static_cast<double>(std::llround(value * 10000.0)) / 10000.0;
}

}  // namespace aiaomr::common
