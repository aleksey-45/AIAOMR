#include "paths.hpp"

#include <algorithm>
#include <cctype>
#include <string_view>

namespace aiaomr::cli {
namespace fs = std::filesystem;

namespace {

// 纯数字段比较：去掉前导零后先比长度、再逐字符。不转整数，超长文件名不会溢出/抛异常。
int compare_digit_runs(std::string_view left, std::string_view right) {
    while (left.size() > 1 && left.front() == '0') {
        left.remove_prefix(1);
    }
    while (right.size() > 1 && right.front() == '0') {
        right.remove_prefix(1);
    }
    if (left.size() != right.size()) {
        return left.size() < right.size() ? -1 : 1;
    }
    if (left == right) {
        return 0;
    }
    return left < right ? -1 : 1;
}

} // namespace

std::string sanitize_run_name(const std::string& name) {
    std::string filtered;
    filtered.reserve(name.size());
    for (const unsigned char ch : name) {
        const bool unsafe = ch < 0x20 || ch == '<' || ch == '>' || ch == ':' || ch == '"' ||
                            ch == '/' || ch == '\\' || ch == '|' || ch == '?' || ch == '*';
        filtered.push_back(unsafe || std::isspace(ch) ? '_' : static_cast<char>(ch));
    }
    std::string collapsed;
    collapsed.reserve(filtered.size());
    for (const char ch : filtered) {
        if (ch == '_' && !collapsed.empty() && collapsed.back() == '_') {
            continue;
        }
        collapsed.push_back(ch);
    }
    std::size_t begin = 0;
    while (begin < collapsed.size() && (collapsed[begin] == '_' || collapsed[begin] == '.')) {
        ++begin;
    }
    std::size_t end = collapsed.size();
    while (end > begin && (collapsed[end - 1] == '_' || collapsed[end - 1] == '.')) {
        --end;
    }
    const std::string trimmed = collapsed.substr(begin, end - begin);
    return trimmed.empty() ? "run" : trimmed;
}

std::filesystem::path default_review_root() {
    return std::filesystem::path("assessment") / "review";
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
            while (j_end < right.size() && std::isdigit(static_cast<unsigned char>(right[j_end]))) {
                ++j_end;
            }
            const int order = compare_digit_runs(std::string_view(left).substr(i, i_end - i),
                                                 std::string_view(right).substr(j, j_end - j));
            if (order != 0) {
                return order < 0;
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
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".tif" ||
           ext == ".tiff" || ext == ".webp";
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

} // namespace aiaomr::cli
