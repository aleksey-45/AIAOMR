#include "aiaomr/common/api.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <thread>

#include <opencv2/core.hpp>
#include <opencv2/core/utility.hpp>
#include <opencv2/core/version.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

namespace aiaomr::common {
namespace {

bool try_decode_rgb_single_buffer(const std::filesystem::path& path, Image* out);

// OpenCV 内部 parallel_for_ 线程池的进程级预算。OpenCV 默认按硬件线程数建池；评估/批处理并发
// 多个进程时（harness jobs>1 会用 AIAOMR_THREADS 收紧 staff/measure 的单元格并行）它会放大成
// 每进程 20+ 线程，CPU 翻倍而 wall 无收益。这里把 OpenCV 池与同一预算对齐：默认
// min(hw, 8)（与单元格并行上限一致）；显式 AIAOMR_THREADS=n 时 n<=1 取 1（严格串行/复现），
// 否则 min(hw, 8, 2n)（jobs=4 → n=2 → 4 线程）。首次解码/编码前设置一次。
void configure_opencv_threads() {
    static const bool done = [] {
        const unsigned hardware = std::max(1u, std::thread::hardware_concurrency());
        unsigned budget = std::min(hardware, 8u);
        if (const char* env = std::getenv("AIAOMR_THREADS")) {
            char* end = nullptr;
            const long value = std::strtol(env, &end, 10);
            if (end != env && *end == '\0' && value > 0) {
                const unsigned requested = static_cast<unsigned>(value);
                budget = requested <= 1 ? 1u : std::min(hardware, std::min(8u, 2u * requested));
            }
        }
        cv::setNumThreads(static_cast<int>(budget));
        return true;
    }();
    (void)done;
}

Error image_error(std::string message) {
    return make_error(ErrorCode::kImageInvalid, std::move(message));
}

} // namespace

Rect intersect(const Rect& a, const Rect& b) {
    const int x0 = std::max(a.x, b.x);
    const int y0 = std::max(a.y, b.y);
    const int x1 = std::min(a.x1(), b.x1());
    const int y1 = std::min(a.y1(), b.y1());
    if (x0 >= x1 || y0 >= y1) {
        return Rect{};
    }
    return Rect{x0, y0, x1 - x0, y1 - y0};
}

Rect unite(const Rect& a, const Rect& b) {
    if (a.empty()) {
        return b;
    }
    if (b.empty()) {
        return a;
    }
    const int x0 = std::min(a.x, b.x);
    const int y0 = std::min(a.y, b.y);
    const int x1 = std::max(a.x1(), b.x1());
    const int y1 = std::max(a.y1(), b.y1());
    return Rect{x0, y0, x1 - x0, y1 - y0};
}

Rect expand(const Rect& rect, int margin, int max_width, int max_height) {
    if (rect.empty()) {
        return rect;
    }
    const int x0 = std::max(0, rect.x - margin);
    const int y0 = std::max(0, rect.y - margin);
    const int x1 = std::min(max_width, rect.x1() + margin);
    const int y1 = std::min(max_height, rect.y1() + margin);
    return Rect{x0, y0, x1 - x0, y1 - y0};
}

Rect clamp(const Rect& rect, int max_width, int max_height) {
    const int x0 = std::clamp(rect.x, 0, max_width);
    const int y0 = std::clamp(rect.y, 0, max_height);
    const int x1 = std::clamp(rect.x1(), 0, max_width);
    const int y1 = std::clamp(rect.y1(), 0, max_height);
    if (x0 >= x1 || y0 >= y1) {
        return Rect{};
    }
    return Rect{x0, y0, x1 - x0, y1 - y0};
}

Json rect_to_json(const Rect& rect) {
    return Json::array({rect.x, rect.y, rect.x1(), rect.y1()});
}

Json rect_size_to_json(const Rect& rect) {
    return Json::array({rect.x, rect.y, rect.width, rect.height});
}

Result<void> validate_image(const Image& image) {
    if (image.width <= 0 || image.height <= 0) {
        return image_error("empty image");
    }
    if (image.channels != 1 && image.channels != 3) {
        return image_error("unsupported channel count: " + std::to_string(image.channels));
    }
    if (image.pixels.size() != image.byte_size()) {
        return image_error("pixel buffer size mismatch");
    }
    return Result<void>{};
}

Image crop_region(const Image& image, const Rect& rect) {
    Image out;
    if (image.empty()) {
        return out;
    }
    const int x0 = std::clamp(rect.x, 0, image.width);
    const int y0 = std::clamp(rect.y, 0, image.height);
    const int x1 = std::clamp(rect.x1(), 0, image.width);
    const int y1 = std::clamp(rect.y1(), 0, image.height);
    if (x1 <= x0 || y1 <= y0) {
        return out;
    }
    out.width = x1 - x0;
    out.height = y1 - y0;
    out.channels = image.channels;
    // 直接拷入未初始化的缓冲：resize 会先把整块清零再覆盖（条带裁切可达整页 RGB）。
    if (x0 == 0 && out.width == image.width) {
        out.pixels.assign(image.row(y0), image.row(y0) + out.byte_size());
        return out;
    }
    out.pixels.reserve(out.byte_size());
    for (int y = 0; y < out.height; ++y) {
        const uint8_t* source = image.row(y0 + y) + static_cast<std::size_t>(x0) * image.channels;
        out.pixels.insert(out.pixels.end(), source, source + out.stride());
    }
    return out;
}

// 4.14 的 imread/imdecode 支持 IMREAD_COLOR_RGB；快路径把 PNG/JPEG 直接解码进
// Image::pixels（单缓冲），避免 imread 的整帧 Mat 与随后的 assign。EXIF 方向由
// imread 处理：带 EXIF 的文件与其他格式都走下面的 fallback，输出与原路径逐字节一致。
// 快路径只接受头部声明不超过 256MP 的 PNG/JPEG，解析失败/解码失败一律回退。
// 本文件为 S 档（<=300 行）：探测/解码辅助实现放在文件末尾，避免挤占解码主路径。
// 快路径只换像素搬运方式：解码像素与原 imread(IMREAD_COLOR_RGB)+assign 逐字节一致
// （72 页 microbench 逐字节 memcmp 0 diff；staff 138/measure 223 dump 等价）。
Result<Image> decode_image(const std::filesystem::path& path) {
    configure_opencv_threads();
    if (!std::filesystem::is_regular_file(path)) {
        return make_error(ErrorCode::kInputError, "image not found: " + path.string());
    }
    Image direct;
    if (try_decode_rgb_single_buffer(path, &direct)) {
        return Result<Image>{std::move(direct)};
    }
    // Fallback（EXIF-bearing files / 非 PNG/JPEG）：imread 直接读 RGB 再拷入 pixels。
    cv::Mat decoded = cv::imread(path.string(), cv::IMREAD_COLOR_RGB);
    if (decoded.empty()) {
        return image_error("cannot decode image: " + path.string());
    }
    Image image;
    image.width = decoded.cols;
    image.height = decoded.rows;
    image.channels = decoded.channels();
    image.pixels.assign(decoded.data, decoded.data + decoded.total() * decoded.elemSize());
    return image;
}

Result<void> encode_png(const Image& image, const std::filesystem::path& path) {
    configure_opencv_threads();
    if (auto valid = validate_image(image); !valid) {
        return valid;
    }
    cv::Mat bgr;
    if (image.channels == 3) {
        cv::Mat rgb(image.height, image.width, CV_8UC3, const_cast<uint8_t*>(image.pixels.data()));
        cv::cvtColor(rgb, bgr, cv::COLOR_RGB2BGR);
    } else {
        bgr =
            cv::Mat(image.height, image.width, CV_8UC1, const_cast<uint8_t*>(image.pixels.data()));
    }
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    // 压缩级别 3：审核图/裁片是给人看的产物，编码时间比体积更重要
    // （实测 4677x3307 单页 339 ms -> 223 ms，体积约 +50%）。
    const std::vector<int> params{cv::IMWRITE_PNG_COMPRESSION, 3};
    if (!cv::imwrite(path.string(), bgr, params)) {
        return make_error(ErrorCode::kToolError, "cannot write png: " + path.string());
    }
    return Result<void>{};
}

void gray_pixels(const Image& image, uint8_t* out) {
    if (out == nullptr || image.width <= 0 || image.height <= 0 || image.channels <= 0) {
        return;
    }
    const std::size_t pixel_count =
        static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height);
    const int channels = image.channels;
    if (channels == 1) {
        std::memcpy(out, image.pixels.data(), pixel_count);
        return;
    }
    if (channels == 3) {
        cv::Mat rgb(image.height, image.width, CV_8UC3, const_cast<uint8_t*>(image.pixels.data()));
        cv::Mat gray(image.height, image.width, CV_8UC1, out);
        cv::cvtColor(rgb, gray, cv::COLOR_RGB2GRAY);
        return;
    }
    // 非 1/3 通道的罕见输入：按前三个通道的亮度公式逐像素转换。
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* source = image.row(y);
        uint8_t* target = out + static_cast<std::size_t>(y) * image.width;
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = source + static_cast<std::size_t>(x) * channels;
            target[x] = static_cast<uint8_t>(luma_rgb(pixel, 3));
        }
    }
}

namespace {
bool probe_plain_dimensions(const std::vector<uint8_t>& b, int* width, int* height) {
    auto be = [](const uint8_t* p, int n) {
        uint32_t v = 0;
        for (int j = 0; j < n; ++j) {
            v = (v << 8) | p[j];
        }
        return v;
    };
    const bool png = b.size() >= 24 && b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G' &&
                     b[4] == 0x0D && b[5] == 0x0A && b[6] == 0x1A && b[7] == 0x0A;
    if (png) {
        for (std::size_t pos = 8; pos + 12 <= b.size();) {
            const uint32_t len = be(b.data() + pos, 4);
            if (len > b.size() - pos - 12) {
                return false;
            }
            const uint8_t* type = b.data() + pos + 4;
            if (std::memcmp(type, "eXIf", 4) == 0 || std::memcmp(type, "tEXt", 4) == 0 ||
                std::memcmp(type, "zTXt", 4) == 0 || std::memcmp(type, "iTXt", 4) == 0) {
                return false;
            }
            if (std::memcmp(type, "IEND", 4) == 0) {
                *width = static_cast<int>(be(b.data() + 16, 4));
                *height = static_cast<int>(be(b.data() + 20, 4));
                return true;
            }
            pos += 12 + len;
        }
        return false;
    }
    if (b.size() < 4 || b[0] != 0xFF || b[1] != 0xD8) {
        return false;
    }
    for (std::size_t i = 2; i + 4 <= b.size();) {
        if (b[i] != 0xFF) {
            ++i;
            continue;
        }
        while (i < b.size() && b[i] == 0xFF) {
            ++i;
        }
        if (i >= b.size()) {
            return false;
        }
        const uint8_t m = b[i++];
        if (m == 0xD8 || m == 0xD9 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) {
            continue;
        }
        if (i + 2 > b.size()) {
            return false;
        }
        const std::size_t len = be(b.data() + i, 2);
        if (m == 0xE1 && len >= 8 && i + len <= b.size() &&
            std::memcmp(b.data() + i + 2, "Exif\0\0", 6) == 0) {
            return false;
        }
        const bool sof = m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC;
        if (sof && i + 7 <= b.size()) {
            *width = static_cast<int>(be(b.data() + i + 5, 2));
            *height = static_cast<int>(be(b.data() + i + 3, 2));
            return true;
        }
        if (m == 0xDA || len < 2 || i + len > b.size()) {
            return false;
        }
        i += len;
    }
    return false;
}
bool try_decode_rgb_single_buffer(const std::filesystem::path& path, Image* out) {
    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(path, ec);
    if (ec || size == 0 || size > 0x7fffffffu) {
        return false;
    }
    std::vector<uint8_t> bytes(static_cast<std::size_t>(size));
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size));
    int width = 0, height = 0;
    if (!probe_plain_dimensions(bytes, &width, &height)) {
        return false;
    }
    if (width <= 0 || height <= 0 ||
        static_cast<uint64_t>(width) * static_cast<uint64_t>(height) > 134217728ull) {
        return false;
    }
    Image image{width, height, 3, {}};
    image.pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3);
    cv::Mat buffer(1, static_cast<int>(bytes.size()), CV_8UC1, bytes.data());
    cv::Mat dst(height, width, CV_8UC3, image.pixels.data());
    cv::Mat decoded = cv::imdecode(buffer, cv::IMREAD_COLOR_RGB, &dst);
    if (decoded.empty() || dst.data != image.pixels.data() || dst.cols != width ||
        dst.rows != height) {
        return false;
    }
    *out = std::move(image);
    return true;
}
} // namespace

} // namespace aiaomr::common
