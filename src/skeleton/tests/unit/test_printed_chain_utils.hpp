#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"

#include "../../internal.hpp"
#include "../../system/printed_chain.hpp"

namespace common = aiaomr::common;
namespace detail = aiaomr::skeleton::detail;
namespace purify = aiaomr::purify;
namespace recognition = aiaomr::recognition;
namespace skeleton = aiaomr::skeleton;

namespace {

constexpr int kDeg = 24;        // 合成页谱线间距 px
constexpr int kStaffTop = 160;  // 合成页五线最上线 y
constexpr int kPageWidth = 420;
constexpr int kPageHeight = 300;
constexpr int kStaffX0 = 20;
constexpr int kCellWidth = 120;

detail::Gray make_page(int width = kPageWidth, int height = kPageHeight) {
    detail::Gray gray;
    gray.width = width;
    gray.height = height;
    gray.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 255);
    return gray;
}

void fill_ink(detail::Gray& gray, int x0, int y0, int x1, int y1) {
    for (int y = std::max(0, y0); y < std::min(gray.height, y1); ++y) {
        for (int x = std::max(0, x0); x < std::min(gray.width, x1); ++x) {
            gray.pixels[static_cast<std::size_t>(y) * gray.width + x] = 0;
        }
    }
}

// 合成系统：5 条等距谱线；TAB 线不参与印刷号判定，留空即可。
detail::SystemCore make_system(detail::Gray& gray, int staff_top = kStaffTop, int deg = kDeg) {
    detail::SystemCore system;
    system.page = 0;
    system.deg = static_cast<float>(deg);
    for (int line = 0; line < 5; ++line) {
        const int y = staff_top + line * deg;
        system.staff_lines.push_back(static_cast<float>(y));
        fill_ink(gray, kStaffX0, y, gray.width - kStaffX0, y + 1);
    }
    system.top = staff_top - deg;
    system.bottom = staff_top + 6 * deg;
    return system;
}

std::vector<common::Rect> make_boxes(int cells, int y = kStaffTop - 2 * kDeg,
                                     int height = 8 * kDeg) {
    std::vector<common::Rect> boxes;
    for (int index = 0; index < cells; ++index) {
        boxes.push_back(common::Rect{kStaffX0 + index * kCellWidth, y, kCellWidth, height});
    }
    return boxes;
}

// 按旧模板位图放大绘制数字（最近邻，保留孔洞）；返回字形宽度。
int draw_digit(detail::Gray& gray, int digit, int left, int top, int target_height) {
    const std::array<uint8_t, 16 * 24> bits = detail::text_digit_bitmap(digit);
    const int target_width = std::max(1, (16 * target_height + 12) / 24);
    for (int y = 0; y < target_height; ++y) {
        const int sy = y * 24 / target_height;
        for (int x = 0; x < target_width; ++x) {
            const int sx = x * 16 / target_width;
            if (bits[static_cast<std::size_t>(sy) * 16 + sx] != 0) {
                fill_ink(gray, left + x, top + y, left + x + 1, top + y + 1);
            }
        }
    }
    return target_width;
}

// 印刷号：底边在谱线上线以上 gap_deg，字高 h_deg；center_x 为字形中心。
void draw_number(detail::Gray& gray, int value, double center_x, double gap_deg = 0.45,
                 double h_deg = 0.85, int staff_top = kStaffTop, int deg = kDeg) {
    const int height = std::max(4, static_cast<int>(std::lround(h_deg * deg)));
    const int bottom = staff_top - static_cast<int>(std::lround(gap_deg * deg));
    const std::string text = std::to_string(value);
    std::vector<int> widths;
    int total = 0;
    for (const char ch : text) {
        widths.push_back(std::max(1, (16 * height + 12) / 24));
        total += widths.back();
    }
    int left = static_cast<int>(std::lround(center_x - total / 2.0));
    for (std::size_t index = 0; index < text.size(); ++index) {
        draw_digit(gray, text[index] - '0', left, bottom - height, height);
        left += widths[index] + 2;  // 多位数间隙 2px（< 0.6deg 合并闸）
    }
}

// 多小节休止格：五线带内画厚横条 + 格上方大字（count>9 时画两位）。
void draw_multirest(detail::Gray& gray, int count, const common::Rect& box,
                    int staff_top = kStaffTop, int deg = kDeg, int bar_center_y = -1) {
    const int bar_top = bar_center_y >= 0 ? bar_center_y - 2 : staff_top + deg / 2 - 3;
    fill_ink(gray, box.x + 4, bar_top, box.x1() - 4, bar_top + 5);
    const int height = static_cast<int>(std::lround(2.4 * deg));
    const std::string text = std::to_string(count);
    std::vector<int> widths;
    int total = 0;
    for (std::size_t index = 0; index < text.size(); ++index) {
        widths.push_back(std::max(1, (16 * height + 12) / 24));
        total += widths.back();
    }
    const int bottom = staff_top - static_cast<int>(std::lround(0.7 * deg));
    int left = box.x + box.width / 2 - total / 2;
    for (std::size_t index = 0; index < text.size(); ++index) {
        draw_digit(gray, text[index] - '0', left, bottom - height, height);
        left += widths[index] + 1;  // 两位计数间隙 1px（V 合并闸 0.8deg≈13px）
    }
}

bool has_warning(const detail::PrintedChain& chain, const std::string& code) {
    for (const auto& warning : chain.warnings) {
        if (warning.code == code) {
            return true;
        }
    }
    return false;
}

std::optional<std::filesystem::path> env_path(const char* name) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') {
        return std::nullopt;
    }
    return std::filesystem::path(value);
}

// 与 CLI pipeline 的 P 类一致：8192 长边、关 median denoise、deskew 只处理 >2°。
purify::PurifyOptions p_options() {
    purify::PurifyOptions options;
    options.max_side_px = 8192;
    options.enable_denoise = false;
    options.min_deskew_deg = 2.0;
    return options;
}

std::vector<std::filesystem::path> list_images(const std::filesystem::path& dir) {
    std::vector<std::filesystem::path> files;
    if (!std::filesystem::is_directory(dir)) {
        return files;
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.is_regular_file()) {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

common::Json rect_json(const common::Rect& rect) {
    return common::Json::array({rect.x, rect.y, rect.x1(), rect.y1()});
}

}  // namespace
