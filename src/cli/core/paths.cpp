#include "paths.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>

namespace aiaomr::cli {
namespace fs = std::filesystem;

std::string timestamp_now() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char buffer[16] = {};
    std::strftime(buffer, sizeof(buffer), "%Y%m%d%H%M", &local);
    return buffer;
}

bool natural_less(const std::string& left, const std::string& right) {
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < left.size() && j < right.size()) {
        if (std::isdigit(static_cast<unsigned char>(left[i])) &&
            std::isdigit(static_cast<unsigned char>(right[j]))) {
            std::size_t i_end = i;
            while (i_end < left.size() && std::isdigit(static_cast<unsigned char>(left[i_end]))) {
                ++i_end;
            }
            std::size_t j_end = j;
            while (j_end < right.size() &&
                   std::isdigit(static_cast<unsigned char>(right[j_end]))) {
                ++j_end;
            }
            const long long left_number = std::stoll(left.substr(i, i_end - i));
            const long long right_number = std::stoll(right.substr(j, j_end - j));
            if (left_number != right_number) {
                return left_number < right_number;
            }
            i = i_end;
            j = j_end;
            continue;
        }
        if (left[i] != right[j]) {
            return static_cast<unsigned char>(left[i]) < static_cast<unsigned char>(right[j]);
        }
        ++i;
        ++j;
    }
    return left.size() < right.size();
}

bool has_image_extension(const fs::path& path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" ||
           ext == ".tif" || ext == ".tiff" || ext == ".webp";
}

std::vector<fs::path> collect_images(const std::vector<std::string>& inputs) {
    std::vector<fs::path> images;
    if (inputs.size() == 1) {
        const fs::path input(inputs.front());
        if (fs::is_directory(input)) {
            for (const auto& entry : fs::directory_iterator(input)) {
                if (entry.is_regular_file() && has_image_extension(entry.path())) {
                    images.push_back(entry.path());
                }
            }
            std::sort(images.begin(), images.end(), [](const fs::path& a, const fs::path& b) {
                return natural_less(a.filename().string(), b.filename().string());
            });
            return images;
        }
        if (fs::is_regular_file(input) && has_image_extension(input)) {
            images.push_back(input);
        }
        return images;
    }
    // 多文件：顺序即内容顺序（V 的帧序由调用方给定），这里只过滤、不排序、不去重。
    images.reserve(inputs.size());
    for (const std::string& raw : inputs) {
        const fs::path path(raw);
        if (fs::is_regular_file(path) && has_image_extension(path)) {
            images.push_back(path);
        }
    }
    return images;
}

std::string ascii_song_name(const std::string& raw) {
    std::string out;
    for (const unsigned char ch : raw) {
        if (ch >= 0x20 && ch < 0x7F && ch != '/' && ch != '\\' && ch != ':' && ch != ' ') {
            out.push_back(static_cast<char>(ch));
        } else {
            out.push_back('_');
        }
    }
    if (out.empty()) {
        out = "song";
    }
    return out;
}

}  // namespace aiaomr::cli
